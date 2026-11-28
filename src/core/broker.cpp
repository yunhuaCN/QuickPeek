#include "broker.h"

#include <shlwapi.h>

#include <vector>

#include "qpk/common/log.h"
#include "qpk/common/strings.h"

namespace qpk::core {
namespace {

constexpr uint32_t kConnectTimeoutMs = 2000;
constexpr uint32_t kHelloTimeoutMs = 2000;
constexpr uint32_t kPipeBufferBytes = 8192;
constexpr uint64_t kJobMemoryLimit = 1536ull * 1024 * 1024;  // 1.5 GB per host process
// The token attribute number (1) is not exposed in this SDK's attribute enum.
constexpr DWORD kProcThreadAttributeToken =
    ProcThreadAttributeValue(1, FALSE, TRUE, FALSE);

uint64_t NowMs() { return GetTickCount64(); }

std::wstring ModuleDirectory() {
  wchar_t path[MAX_PATH]{};
  GetModuleFileNameW(nullptr, path, static_cast<DWORD>(std::size(path)));
  std::wstring full(path);
  const size_t slash = full.find_last_of(L'\\');
  return slash == std::wstring::npos ? L"." : full.substr(0, slash);
}

// Strip the Core's own privileges from the child token. If the call fails the
// child keeps the standard token; isolation still holds through the job object.
HANDLE CreateRestrictedForChild() {
  HANDLE token = nullptr;
  if (!OpenProcessToken(GetCurrentProcess(), TOKEN_DUPLICATE, &token)) return nullptr;
  HANDLE restricted = nullptr;
  if (!CreateRestrictedToken(token, DISABLE_MAX_PRIVILEGE, 0, nullptr, 0, nullptr, 0, nullptr,
                             &restricted)) {
    CloseHandle(token);
    return nullptr;
  }
  CloseHandle(token);
  return restricted;
}

}  // namespace

struct Broker::HostInstance {
  UniqueHandle pipe;
  UniqueHandle process;
  std::wstring pipe_name;
  uint32_t pid = 0;
  uint32_t capabilities = 0;
  bool ready = false;
  bool prewarm = false;
  bool alive = false;
  bool first_frame = false;
  ErrorCode last_error = ErrorCode::Ok;
  uint32_t last_error_seq = 0;
  uint32_t active_seq = 0;
  uint64_t started_at_ms = 0;

  ~HostInstance() {
    // Handshake failures or broker teardown must not leave an orphan child.
    if (process.Valid()) TerminateProcess(process.Get(), 1);
  }
};

Broker::Broker() {
  nonce_ = static_cast<uint32_t>(GetTickCount64() & 0xffffffffull);
  HANDLE job = CreateJobObjectW(nullptr, nullptr);
  if (job != nullptr) {
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION info{};
    info.BasicLimitInformation.LimitFlags =
        JOB_OBJECT_LIMIT_PROCESS_MEMORY | JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE |
        JOB_OBJECT_LIMIT_DIE_ON_UNHANDLED_EXCEPTION;
    info.ProcessMemoryLimit = kJobMemoryLimit;
    SetInformationJobObject(job, JobObjectExtendedLimitInformation, &info, sizeof(info));
    job_ = UniqueHandle(job);
  }
}

Broker::~Broker() { Shutdown(); }

std::wstring Broker::ResolveHostExe() const {
  const std::wstring dir = ModuleDirectory();
  const std::vector<std::wstring> candidates = {
      dir + L"\\QuickPeek.Host.exe",
      dir + L"\\..\\..\\host\\src\\QuickPeek.Host.exe",
      dir + L"\\..\\host\\QuickPeek.Host.exe",
  };
  for (const std::wstring& candidate : candidates) {
    if (GetFileAttributesW(candidate.c_str()) != INVALID_FILE_ATTRIBUTES) return candidate;
  }
  return candidates.front();
}

bool Broker::CreatePipe(HostInstance& host, ErrorCode& code_out) {
  host.pipe_name = ipc::MakePipeName(GetCurrentProcessId(), nonce_);
  HANDLE pipe = CreateNamedPipeW(
      host.pipe_name.c_str(), PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE,
      PIPE_TYPE_MESSAGE | PIPE_READMODE_MESSAGE | PIPE_WAIT, 1, kPipeBufferBytes,
      kPipeBufferBytes, 0, nullptr);
  if (pipe == INVALID_HANDLE_VALUE) {
    code_out = MapWin32Error(GetLastError());
    return false;
  }
  host.pipe = UniqueHandle(pipe);
  return true;
}

bool Broker::LaunchProcess(HostInstance& host, bool prewarm, ErrorCode& code_out) {
  const std::wstring exe = ResolveHostExe();
  std::wstring command = L"\"" + exe + L"\" --pipe \"" + host.pipe_name + L"\" --parent-pid " +
                         std::to_wstring(GetCurrentProcessId());
  if (prewarm) command += L" --prewarm";

  HANDLE restricted = CreateRestrictedForChild();

  SIZE_T attr_size = 0;
  InitializeProcThreadAttributeList(nullptr, 1, 0, &attr_size);
  std::vector<BYTE> attrs(attr_size);
  STARTUPINFOEXW siex{};
  siex.StartupInfo.cb = sizeof(siex);
  siex.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attrs.data());
  InitializeProcThreadAttributeList(siex.lpAttributeList, 1, 0, &attr_size);
  if (restricted != nullptr) {
    UpdateProcThreadAttribute(siex.lpAttributeList, 0, kProcThreadAttributeToken, &restricted,
                              sizeof(restricted), nullptr, nullptr);
  }

  const size_t slash = exe.find_last_of(L'\\');
  const std::wstring work_dir = slash == std::wstring::npos ? L"." : exe.substr(0, slash);

  PROCESS_INFORMATION pi{};
  const BOOL created = CreateProcessW(
      exe.c_str(), command.data(), nullptr, nullptr, FALSE,
      EXTENDED_STARTUPINFO_PRESENT | CREATE_UNICODE_ENVIRONMENT, nullptr, work_dir.c_str(),
      &siex.StartupInfo, &pi);
  if (restricted != nullptr) CloseHandle(restricted);
  if (!created) {
    code_out = MapWin32Error(GetLastError());
    return false;
  }

  CloseHandle(pi.hThread);
  host.process = UniqueHandle(pi.hProcess);
  host.pid = pi.dwProcessId;
  host.alive = true;
  if (job_.Valid()) AssignProcessToJobObject(job_.Get(), pi.hProcess);
  return true;
}

bool Broker::AwaitConnection(HostInstance& host, uint32_t timeout_ms) {
  OVERLAPPED ov{};
  ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  UniqueHandle event(ov.hEvent);

  const BOOL ok = ConnectNamedPipe(host.pipe.Get(), &ov);
  const DWORD err = GetLastError();
  if (!ok && err == ERROR_IO_PENDING) {
    if (WaitForSingleObject(event.Get(), timeout_ms) != WAIT_OBJECT_0) {
      CancelIo(host.pipe.Get());
      return false;
    }
    DWORD transferred = 0;
    return GetOverlappedResult(host.pipe.Get(), &ov, &transferred, FALSE) != FALSE;
  }
  return ok != FALSE || err == ERROR_PIPE_CONNECTED;
}

bool Broker::AwaitHello(HostInstance& host, uint32_t timeout_ms, ErrorCode& code_out) {
  const uint64_t deadline = NowMs() + timeout_ms;
  while (NowMs() < deadline) {
    if (WaitForSingleObject(host.process.Get(), 0) == WAIT_OBJECT_0) {
      host.alive = false;
      code_out = ErrorCode::DecoderCrash;
      return false;
    }
    if (WaitForSingleObject(host.pipe.Get(), 100) == WAIT_OBJECT_0) {
      ipc::Message message;
      if (!ipc::ReadMessage(host.pipe.Get(), message)) {
        code_out = ErrorCode::Unknown;
        return false;
      }
      if (message.type == ipc::MessageType::Hello) {
        const auto* hello = message.As<ipc::HelloPayload>();
        if (hello == nullptr) {
          code_out = ErrorCode::Unknown;
          return false;
        }
        host.pid = hello->pid != 0 ? hello->pid : host.pid;
        host.capabilities = hello->capabilities;
        host.ready = true;
        return true;
      }
    }
  }
  code_out = ErrorCode::Timeout;
  return false;
}

std::unique_ptr<Broker::HostInstance> Broker::Spawn(bool prewarm, ErrorCode& code_out) {
  auto host = std::make_unique<HostInstance>();
  host->prewarm = prewarm;
  host->started_at_ms = NowMs();
  if (!CreatePipe(*host, code_out)) {
    last_error_ = code_out;
    return nullptr;
  }
  if (!LaunchProcess(*host, prewarm, code_out)) {
    last_error_ = code_out;
    return nullptr;
  }
  if (!AwaitConnection(*host, kConnectTimeoutMs)) {
    code_out = ErrorCode::Timeout;
    last_error_ = code_out;
    return nullptr;
  }
  if (!AwaitHello(*host, kHelloTimeoutMs, code_out)) {
    last_error_ = code_out;
    return nullptr;
  }
  return host;
}

void Broker::EnsurePrewarm() {
  if (prewarm_ && prewarm_->ready && prewarm_->alive) return;
  ErrorCode code = ErrorCode::Ok;
  prewarm_ = Spawn(true, code);
  if (prewarm_ == nullptr) {
    qpk::Log::Instance().Write(qpk::LogLevel::Warning, "broker", "prewarm host unavailable",
                               code);
  }
}

bool Broker::OpenPreview(const std::wstring& path, uint32_t& seq_out, ErrorCode& code_out) {
  code_out = ErrorCode::Ok;
  seq_out = 0;
  const std::string ext = qpk::WideToUtf8(ExtensionOf(path));

  HANDLE file = CreateFileW(path.c_str(), GENERIC_READ,
                            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                            OPEN_EXISTING,
                            FILE_ATTRIBUTE_NORMAL | FILE_FLAG_BACKUP_SEMANTICS, nullptr);
  if (file == INVALID_HANDLE_VALUE) {
    code_out = MapWin32Error(GetLastError());
    last_error_ = code_out;
    qpk::Log::Instance().Write(qpk::LogLevel::Warning, "broker", "open file failed", code_out,
                               ext);
    return false;
  }

  FILE_BASIC_INFO basic{};
  GetFileInformationByHandleEx(file, FileBasicInfo, &basic, sizeof(basic));
  LARGE_INTEGER size{};
  GetFileSizeEx(file, &size);

  uint32_t flags = 0;
  if ((basic.FileAttributes & (FILE_ATTRIBUTE_RECALL_ON_DATA_ACCESS | FILE_ATTRIBUTE_OFFLINE)) !=
      0) {
    flags |= ipc::kFlagCloudPlaceholder;
  }
  if (IsNetworkPath(path)) flags |= ipc::kFlagNetworkPath;

  if ((flags & ipc::kFlagCloudPlaceholder) != 0) {
    CloseHandle(file);
    code_out = ErrorCode::CloudNotLocal;
    last_error_ = code_out;
    qpk::Log::Instance().Write(qpk::LogLevel::Warning, "broker", "cloud placeholder refused",
                               code_out, ext);
    return false;
  }

  HostInstance* host = nullptr;
  if (active_ && active_->alive && active_->ready) {
    host = active_.get();
  } else if (prewarm_ && prewarm_->alive && prewarm_->ready) {
    active_ = std::move(prewarm_);
    active_->prewarm = false;
    host = active_.get();
  } else {
    ErrorCode spawn_code = ErrorCode::Ok;
    auto fresh = Spawn(false, spawn_code);
    if (fresh == nullptr) fresh = Spawn(false, spawn_code);  // one handshake retry
    if (fresh == nullptr) {
      CloseHandle(file);
      code_out = spawn_code;
      last_error_ = spawn_code;
      qpk::Log::Instance().Write(qpk::LogLevel::Warning, "broker", "host launch failed",
                                 spawn_code, ext);
      return false;
    }
    active_ = std::move(fresh);
    host = active_.get();
  }

  HANDLE duplicated = nullptr;
  if (!DuplicateHandle(GetCurrentProcess(), file, host->process.Get(), &duplicated, 0, FALSE,
                       DUPLICATE_SAME_ACCESS)) {
    code_out = MapWin32Error(GetLastError());
    CloseHandle(file);
    last_error_ = code_out;
    qpk::Log::Instance().Write(qpk::LogLevel::Warning, "broker", "duplicate handle failed",
                               code_out, ext);
    return false;
  }
  CloseHandle(file);

  const uint32_t seq = ++next_seq_;
  host->active_seq = seq;
  host->first_frame = false;
  host->last_error = ErrorCode::Ok;

  ipc::OpenFilePayload payload{};
  payload.handle = reinterpret_cast<uint64_t>(duplicated);
  payload.size = static_cast<uint64_t>(size.QuadPart);
  payload.mtime = static_cast<uint64_t>(basic.LastWriteTime.QuadPart);
  payload.seq = seq;
  payload.flags = flags;

  const std::wstring display_name = PathFindFileNameW(path.c_str());
  ipc::Message message;
  if (!ipc::BuildOpenFileMessage(payload, display_name, message)) {
    CloseHandle(duplicated);
    code_out = ErrorCode::Unknown;
    last_error_ = code_out;
    return false;
  }
  const auto* body = message.As<ipc::OpenFilePayload>();
  if (!ipc::WriteMessage(host->pipe.Get(), ipc::MessageType::OpenFile, seq, body,
                         sizeof(ipc::OpenFilePayload), message.text)) {
    CloseHandle(duplicated);
    code_out = ErrorCode::Unknown;
    last_error_ = code_out;
    qpk::Log::Instance().Write(qpk::LogLevel::Warning, "broker", "pipe write failed", code_out,
                               ext);
    return false;
  }

  seq_out = seq;
  qpk::Log::Instance().Write(qpk::LogLevel::Info, "broker", "open preview", ErrorCode::Ok,
                             qpk::WideToUtf8(ExtensionOf(path)), {}, 0, "OpenFile");
  return true;
}

void Broker::ClosePreview(ipc::CloseReason reason) {
  if (active_ == nullptr || !active_->alive) return;
  ipc::ClosePayload payload{};
  payload.reason = static_cast<uint32_t>(reason);
  ipc::WriteMessage(active_->pipe.Get(), ipc::MessageType::Close, 0, &payload,
                    sizeof(payload), {});
  active_->active_seq = 0;
  active_->first_frame = false;
  // Keep the process warm as the next standby instead of killing it.
  active_->prewarm = true;
  prewarm_ = std::move(active_);
}

void Broker::ReapIfDead(HostInstance& host) {
  if (!host.alive) return;
  if (WaitForSingleObject(host.process.Get(), 0) == WAIT_OBJECT_0) {
    host.alive = false;
    host.ready = false;
    qpk::Log::Instance().Write(qpk::LogLevel::Warning, "broker", "host exited unexpectedly",
                               ErrorCode::DecoderCrash);
  }
}

void Broker::PumpInstance(HostInstance& host) {
  if (!host.alive || !host.pipe.Valid()) return;
  for (int i = 0; i < 8; ++i) {
    DWORD available = 0;
    if (!PeekNamedPipe(host.pipe.Get(), nullptr, 0, nullptr, &available, nullptr)) break;
    if (available == 0) break;

    ipc::Message message;
    if (!ipc::ReadMessage(host.pipe.Get(), message)) {
      host.alive = false;
      break;
    }
    switch (message.type) {
      case ipc::MessageType::FirstFrame:
        host.first_frame = true;
        break;
      case ipc::MessageType::Error: {
        ipc::ErrorPayload error{};
        std::wstring detail;
        if (ipc::ParseErrorMessage(message, error, detail)) {
          host.last_error = static_cast<ErrorCode>(error.code);
          host.last_error_seq = error.seq;
          last_error_ = host.last_error;
        }
        break;
      }
      case ipc::MessageType::Close:
        host.active_seq = 0;
        break;
      case ipc::MessageType::Ready:
      case ipc::MessageType::Heartbeat:
        break;
      default:
        break;
    }
  }
}

void Broker::Pump() {
  if (active_) ReapIfDead(*active_);
  if (prewarm_) ReapIfDead(*prewarm_);
  if (active_ && !active_->alive) active_.reset();
  if (prewarm_ && !prewarm_->alive) prewarm_.reset();
  if (active_) PumpInstance(*active_);
  if (prewarm_) PumpInstance(*prewarm_);
}

bool Broker::HasActivePreview() const {
  return active_ != nullptr && active_->alive && active_->active_seq != 0;
}

bool Broker::IsHostAlive() const { return active_ != nullptr && active_->alive; }

bool Broker::WaitForHello(uint32_t timeout_ms) {
  ErrorCode code = ErrorCode::Ok;
  if (prewarm_ == nullptr) prewarm_ = Spawn(true, code);
  const uint64_t deadline = NowMs() + timeout_ms;
  while (NowMs() < deadline) {
    Pump();
    if (prewarm_ && prewarm_->ready) return true;
    Sleep(20);
  }
  return prewarm_ && prewarm_->ready;
}

bool Broker::WaitForOutcome(uint32_t timeout_ms, uint32_t& elapsed_ms, ErrorCode& code_out) {
  const uint64_t start = NowMs();
  const uint64_t deadline = start + timeout_ms;
  while (NowMs() < deadline) {
    Pump();
    if (active_ && active_->first_frame) {
      elapsed_ms = static_cast<uint32_t>(NowMs() - start);
      code_out = ErrorCode::Ok;
      return true;
    }
    if (active_ && active_->last_error != ErrorCode::Ok &&
        active_->last_error_seq == active_->active_seq) {
      elapsed_ms = static_cast<uint32_t>(NowMs() - start);
      code_out = active_->last_error;
      return true;
    }
    if (active_ == nullptr || !active_->alive) {
      elapsed_ms = static_cast<uint32_t>(NowMs() - start);
      code_out = ErrorCode::DecoderCrash;
      return false;
    }
    Sleep(20);
  }
  elapsed_ms = timeout_ms;
  code_out = ErrorCode::Timeout;
  return false;
}

void Broker::KillHostsForDiagnostics() {
  auto terminate = [](HostInstance* host) {
    if (host != nullptr && host->process.Valid()) {
      TerminateProcess(host->process.Get(), 1);
      WaitForSingleObject(host->process.Get(), 500);
    }
  };
  terminate(active_.get());
  terminate(prewarm_.get());
  active_.reset();
  prewarm_.reset();
}

void Broker::Shutdown() {
  auto notify = [](HostInstance* host) {
    if (host != nullptr && host->alive) {
      ipc::WriteMessage(host->pipe.Get(), ipc::MessageType::Shutdown, 0, nullptr, 0, {});
    }
  };
  notify(active_.get());
  notify(prewarm_.get());

  if (active_) WaitForSingleObject(active_->process.Get(), 500);
  if (prewarm_) WaitForSingleObject(prewarm_->process.Get(), 500);
  if (job_.Valid()) TerminateJobObject(job_.Get(), 1);
  active_.reset();
  prewarm_.reset();
  job_.Close();
}

}  // namespace qpk::core
