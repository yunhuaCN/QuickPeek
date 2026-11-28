#include "qpk/common/log.h"

#include <windows.h>
#include <shlobj.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <io.h>
#include <mutex>

#include "qpk/common/strings.h"

namespace qpk {
namespace {

constexpr uint64_t kMaxLogBytes = 2u * 1024u * 1024u;  // 2 MB per active file
constexpr int kMaxBackups = 5;
constexpr size_t kHashBytes = 64u * 1024u;

const char* LevelName(LogLevel level) {
  switch (level) {
    case LogLevel::Error:
      return "ERROR";
    case LogLevel::Warning:
      return "WARN";
    case LogLevel::Info:
      return "INFO";
    case LogLevel::Debug:
      return "DEBUG";
    default:
      return "INFO";
  }
}

uint64_t Fnv1a(const void* data, size_t size) {
  constexpr uint64_t kOffset = 0xcbf29ce484222325ull;
  constexpr uint64_t kPrime = 0x100000001b3ull;
  const auto* bytes = static_cast<const std::byte*>(data);
  uint64_t hash = kOffset;
  for (size_t i = 0; i < size; ++i) {
    hash ^= static_cast<uint64_t>(bytes[i]);
    hash *= kPrime;
  }
  return hash;
}

std::wstring LocalAppDataRoot() {
  wchar_t base[MAX_PATH]{};
  if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, base))) {
    return std::wstring(base);
  }
  return L".";
}

void EnsureDirectories(const std::wstring& parent, const std::wstring& child) {
  CreateDirectoryW(parent.c_str(), nullptr);
  CreateDirectoryW(child.c_str(), nullptr);
}

// Shift backups down: current -> .1, .1 -> .2, ..., .4 -> .5, .5 deleted.
void RotateLogs(const std::wstring& current) {
  std::wstring oldest = current + L".5";
  DeleteFileW(oldest.c_str());
  for (int index = kMaxBackups - 1; index >= 2; --index) {
    std::wstring src = current + L"." + std::to_wstring(index - 1);
    std::wstring dst = current + L"." + std::to_wstring(index);
    MoveFileExW(src.c_str(), dst.c_str(), 0);
  }
  std::wstring first_backup = current + L".1";
  MoveFileExW(current.c_str(), first_backup.c_str(), 0);
}

}  // namespace

struct Log::Impl {
  std::mutex mutex;
  FILE* file = nullptr;
  std::wstring path;
  uint64_t bytes_written = 0;
};

Log& Log::Instance() {
  static Log instance;
  return instance;
}

void Log::Initialize(const wchar_t* /*app_name*/, LogLevel min_level) {
  if (impl_ != nullptr) return;
  min_level_ = min_level;
  auto* impl = new Impl();

  const std::wstring root = LocalAppDataRoot();
  const std::wstring app_dir = root + L"\\QuickPeek";
  const std::wstring log_dir = app_dir + L"\\logs";
  EnsureDirectories(app_dir, log_dir);

  SYSTEMTIME now{};
  GetLocalTime(&now);
  wchar_t stamp[32]{};
  swprintf_s(stamp, std::size(stamp), L"%04u%02u%02u", now.wYear, now.wMonth, now.wDay);
  impl->path = log_dir + L"\\qpk-" + stamp + L".log";

  impl->file = _wfopen(impl->path.c_str(), L"ab");
  if (impl->file != nullptr) {
    HANDLE raw = reinterpret_cast<HANDLE>(_get_osfhandle(_fileno(impl->file)));
    LARGE_INTEGER size{};
    if (raw != INVALID_HANDLE_VALUE && GetFileSizeEx(raw, &size)) {
      impl->bytes_written = static_cast<uint64_t>(size.QuadPart);
    }
  }
  impl_ = impl;
  Write(LogLevel::Info, "core", "log initialized");
}

void Log::SetMinLevel(LogLevel level) { min_level_ = level; }

void Log::Write(LogLevel level, std::string_view module, std::string_view message,
                ErrorCode code, std::string_view ext, std::string_view file_hash,
                uint32_t elapsed_ms, std::string_view msg_type) {
  Impl* impl = impl_;
  if (impl == nullptr || level > min_level_ || impl->file == nullptr) return;

  SYSTEMTIME now{};
  GetLocalTime(&now);

  char line[1200];
  int cursor = snprintf(line, sizeof(line),
                        "%04u-%02u-%02u %02u:%02u:%02u.%03u %-5s [%.*s]",
                        now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute,
                        now.wSecond, now.wMilliseconds, LevelName(level),
                        static_cast<int>(module.size()), module.data());
  if (code != ErrorCode::Ok) {
    cursor += snprintf(line + cursor, sizeof(line) - static_cast<size_t>(cursor),
                       " code=%ls", ErrorCodeName(code));
  }
  if (!ext.empty()) {
    cursor += snprintf(line + cursor, sizeof(line) - static_cast<size_t>(cursor),
                       " ext=%.*s", static_cast<int>(ext.size()), ext.data());
  }
  if (!file_hash.empty()) {
    cursor += snprintf(line + cursor, sizeof(line) - static_cast<size_t>(cursor),
                       " hash=%.*s", static_cast<int>(file_hash.size()), file_hash.data());
  }
  if (elapsed_ms > 0) {
    cursor += snprintf(line + cursor, sizeof(line) - static_cast<size_t>(cursor),
                       " elapsed=%ums", elapsed_ms);
  }
  if (!msg_type.empty()) {
    cursor += snprintf(line + cursor, sizeof(line) - static_cast<size_t>(cursor),
                       " type=%.*s", static_cast<int>(msg_type.size()), msg_type.data());
  }
  if (cursor > 0) {
    snprintf(line + cursor, sizeof(line) - static_cast<size_t>(cursor), " %.*s\n",
             static_cast<int>(message.size()), message.data());
  }

  std::lock_guard<std::mutex> lock(impl->mutex);
  if (impl->bytes_written + std::strlen(line) >= kMaxLogBytes) {
    fclose(impl->file);
    impl->file = nullptr;
    RotateLogs(impl->path);
    impl->file = _wfopen(impl->path.c_str(), L"ab");
    impl->bytes_written = 0;
  }
  if (impl->file == nullptr) return;
  const size_t written = std::fwrite(line, 1, std::strlen(line), impl->file);
  impl->bytes_written += static_cast<uint64_t>(written);
  std::fflush(impl->file);
}

void Log::Flush() {
  Impl* impl = impl_;
  if (impl == nullptr) return;
  std::lock_guard<std::mutex> lock(impl->mutex);
  if (impl->file != nullptr) std::fflush(impl->file);
}

void Log::Shutdown() {
  Impl* impl = impl_;
  if (impl == nullptr) return;
  {
    std::lock_guard<std::mutex> lock(impl->mutex);
    if (impl->file != nullptr) {
      std::fclose(impl->file);
      impl->file = nullptr;
    }
  }
  delete impl;
  impl_ = nullptr;
}

std::string HashFileContent(const wchar_t* path) {
  if (path == nullptr || *path == L'\0') return {};
  HANDLE handle = CreateFileW(path, GENERIC_READ,
                               FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                               nullptr, OPEN_EXISTING,
                               FILE_ATTRIBUTE_NORMAL | FILE_FLAG_BACKUP_SEMANTICS,
                               nullptr);
  if (handle == INVALID_HANDLE_VALUE) return {};

  std::byte buffer[kHashBytes]{};
  size_t total = 0;
  while (total < kHashBytes) {
    DWORD read = 0;
    const DWORD want = static_cast<DWORD>(kHashBytes - total);
    if (!ReadFile(handle, buffer + total, want, &read, nullptr) || read == 0) break;
    total += read;
  }
  CloseHandle(handle);
  if (total == 0) return {};

  char out[32]{};
  snprintf(out, sizeof(out), "%016llx",
           static_cast<unsigned long long>(Fnv1a(buffer, total)));
  return out;
}

std::string RedactPath(const wchar_t* path) {
  if (path == nullptr || *path == L'\0') return "<file:unknown>";

  const wchar_t* last_sep = std::max(wcsrchr(path, L'\\'), wcsrchr(path, L'/'));
  const wchar_t* segment = last_sep != nullptr ? last_sep + 1 : path;
  const wchar_t* dot = wcsrchr(segment, L'.');
  std::wstring ext;
  if (dot != nullptr && dot != segment) ext = ToLower(dot + 1);
  if (ext.size() > 32) ext.resize(32);

  std::string hash = HashFileContent(path);
  if (hash.empty()) {
    // Unreadable: hash the path bytes instead. The tag stays non-reversible
    // and the path itself never reaches the log line.
    const std::wstring wide(path);
    uint64_t fallback = 0xcbf29ce484222325ull;
    for (wchar_t ch : wide) {
      fallback ^= static_cast<uint64_t>(static_cast<uint16_t>(ch));
      fallback *= 0x100000001b3ull;
    }
    char out[32]{};
    snprintf(out, sizeof(out), "%016llx", static_cast<unsigned long long>(fallback));
    hash = out;
  }

  const std::string ext_u8 = WideToUtf8(ext);
  return "<file:" + hash + (ext_u8.empty() ? std::string{} : "." + ext_u8) + ">";
}

void LogMessage(LogLevel level, std::string_view module, std::string_view message) {
  Log::Instance().Write(level, module, message);
}

}  // namespace qpk
