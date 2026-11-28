#include "app.h"

#include <psapi.h>
#include <shellapi.h>
#include <shlwapi.h>

#include <cstdio>
#include <cstring>

#include <imgui_internal.h>
#include <imgui_impl_win32.h>
#include <imgui_impl_dx11.h>

// The backend header keeps this handler behind #if 0; forward-declare it here.
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg,
                                                              WPARAM wParam, LPARAM lParam);

#include "host_common.h"
#include "qpk/common/ipc.h"
#include "qpk/common/log.h"
#include "qpk/common/strings.h"

namespace qpk::host {
namespace {

constexpr uint32_t kProbeTimeoutMs = 3000;

const char* MessageTypeName(ipc::MessageType type) {
  switch (type) {
    case ipc::MessageType::Hello: return "Hello";
    case ipc::MessageType::OpenFile: return "OpenFile";
    case ipc::MessageType::Cancel: return "Cancel";
    case ipc::MessageType::Resize: return "Resize";
    case ipc::MessageType::Input: return "Input";
    case ipc::MessageType::Ready: return "Ready";
    case ipc::MessageType::FirstFrame: return "FirstFrame";
    case ipc::MessageType::Error: return "Error";
    case ipc::MessageType::Close: return "Close";
    case ipc::MessageType::Heartbeat: return "Heartbeat";
    case ipc::MessageType::Shutdown: return "Shutdown";
    default: return "?";
  }
}

preview::InputEvent::Type MapInputKind(uint32_t kind) {
  switch (static_cast<ipc::InputKind>(kind)) {
    case ipc::InputKind::KeyDown: return preview::InputEvent::Type::KeyDown;
    case ipc::InputKind::KeyUp: return preview::InputEvent::Type::KeyUp;
    case ipc::InputKind::Char: return preview::InputEvent::Type::Char;
    case ipc::InputKind::MouseMove: return preview::InputEvent::Type::MouseMove;
    case ipc::InputKind::MouseWheel: return preview::InputEvent::Type::MouseWheel;
    case ipc::InputKind::MouseButton: return preview::InputEvent::Type::MouseButton;
    default: return preview::InputEvent::Type::KeyDown;
  }
}

uint32_t WorkingSetMb() {
  PROCESS_MEMORY_COUNTERS counters{};
  if (!GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters))) return 0;
  return static_cast<uint32_t>(counters.WorkingSetSize / (1024u * 1024u));
}

}  // namespace

App::App(const HostArgs& args)
    : args_(args), session_(*this), dark_(SystemThemeDark()) {
  openfile_event_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
}

App::~App() {
  if (openfile_event_ != nullptr) CloseHandle(openfile_event_);
  pipe_.Disconnect();
  session_.CloseProvider();
  session_.ShutdownIo();
  imgui_.Shutdown();
  gfx_.Shutdown();
  window_.Destroy();
}

int App::Run() {
  HINSTANCE instance = GetModuleHandleW(nullptr);
  if (!window_.Create(instance, reinterpret_cast<LONG_PTR>(this))) return 3;
  if (!gfx_.Init(window_.Hwnd())) return 3;
  if (!imgui_.Init(window_.Hwnd(), gfx_.Device(), gfx_.Context())) return 3;
  session_.Bind(&gfx_, window_.Hwnd(), GetCurrentThreadId());

  // Dev-only: replay the WM_DPICHANGED rebuild (geometry -> swap chain ->
  // ImGui font/scale) so the DPI path can be exercised without a cross-monitor
  // drag in an unattended probe.
  if (args_.dpi_override != 0) {
    const RECT rc = window_.ClientRect();
    window_.HandleDpiChanged(args_.dpi_override, rc);
    gfx_.Resize(ClientWidth(), ClientHeight());
    imgui_.ApplyDpi(args_.dpi_override);
  }

  SetTimer(window_.Hwnd(), kHeartbeatTimerId, kHeartbeatMs, nullptr);
  SetTimer(window_.Hwnd(), kIdleTimerId, 1000, nullptr);

  if (!args_.pipe_name.empty()) {
    // Probe mode treats a missing Core as a wait-timeout rather than a hard
    // connect failure, so the acceptance entry can exercise the OpenFile wait.
    if (pipe_.Connect(args_.pipe_name, *this)) {
      pipe_.SendHello(GetCurrentProcessId(), kCapBgraTextures);
    } else if (!args_.probe) {
      return 2;
    }
  }
  if (!args_.file.empty()) OpenDevFile();

  last_open_time_ = std::chrono::steady_clock::now();

  // Pipe probe: wait for the Core OpenFile with a 5s bound, verify the
  // duplicated handle is readable, then report Ready + FirstFrame. The wait
  // pumps window messages because the OpenFile dispatch runs on this same UI
  // thread; blocking on the handle directly would deadlock the queue.
  if (args_.probe && !args_.pipe_name.empty()) {
    const DWORD deadline = GetTickCount() + 5000;
    bool got_open = false;
    while (GetTickCount() < deadline) {
      MSG message;
      while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
      }
      if (WaitForSingleObject(openfile_event_, 0) == WAIT_OBJECT_0) {
        got_open = true;
        break;
      }
      Sleep(10);
    }
    if (!got_open) {
      std::printf("probe: pipe timeout\n");
      return 1;
    }
    bool readable = false;
    if (probe_handle_ != nullptr && probe_handle_ != INVALID_HANDLE_VALUE) {
      LARGE_INTEGER size{};
      DWORD read = 0;
      char buffer[64]{};
      readable = GetFileSizeEx(probe_handle_, &size) &&
                 ReadFile(probe_handle_, buffer, static_cast<DWORD>(std::size(buffer)), &read,
                          nullptr);
    }
    if (!readable) {
      std::printf("probe: pipe handle unreadable\n");
      return 1;
    }
    pipe_.SendReady(session_.Seq(), session_.Kind());
    pipe_.SendFirstFrame(session_.Seq(), 0);
    std::printf("probe: pipe ok\n");
    return 0;
  }

  const auto probe_deadline = std::chrono::steady_clock::now() +
                              std::chrono::milliseconds(kProbeTimeoutMs);

  while (running_) {
    const bool dirty = session_.NeedsRepaint();
    MsgWaitForMultipleObjectsEx(0, nullptr, dirty ? 0u : INFINITE, QS_ALLINPUT,
                                MWMO_ALERTABLE);
    MSG message;
    while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
      TranslateMessage(&message);
      DispatchMessageW(&message);
    }
    if (!running_) break;

    if (visible_ && dirty) {
      RenderFrame();
    }

    if (args_.probe && !args_.file.empty()) {
      if (first_frame_reported_ || session_.HasError() ||
          std::chrono::steady_clock::now() > probe_deadline) {
        break;
      }
    }
  }

  if (args_.probe && !args_.file.empty()) {
    std::printf("probe: ok %dx%d dpi=%u\n", ClientWidth(), ClientHeight(), Dpi());
    std::printf("probe: kind=%d elapsed_ms=%u foreground_change=%d error=%d code=%d\n",
                static_cast<int>(Kind()), ElapsedMs(), ForegroundChanges(),
                session_.HasError() ? 1 : 0, static_cast<int>(session_.GetErrorCode()));
    if (session_.HasError()) {
      std::fwprintf(stderr, L"probe: detail=%ls\n", session_.ErrorDetail().c_str());
    }
  }

  HideAndRelease();
  return 0;
}

void App::OpenDevFile() {
  HANDLE handle = CreateFileW(args_.file.c_str(), GENERIC_READ,
                              FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
  preview::PreviewRequest request;
  request.display_name = PathFindFileNameW(args_.file.c_str());
  request.extension = qpk::ExtensionOf(request.display_name);
  request.seq = 1;
  if (handle != INVALID_HANDLE_VALUE) {
    LARGE_INTEGER size{};
    if (GetFileSizeEx(handle, &size)) request.size = static_cast<uint64_t>(size.QuadPart);
    FILETIME write_time{};
    if (GetFileTime(handle, nullptr, nullptr, &write_time)) {
      request.mtime = (static_cast<uint64_t>(write_time.dwHighDateTime) << 32) |
                      write_time.dwLowDateTime;
    }
  }
  request.file = handle;
  session_.StartRequest(request, handle != INVALID_HANDLE_VALUE);
}

void App::RenderFrame() {
  if (!first_render_logged_) {
    first_render_logged_ = true;
    QPK_LOG_INFO("host", "first render frame");
  }
  gfx_.BeginFrame();
  imgui_.NewFrame();

  ImDrawList* draw_list = ImGui::GetBackgroundDrawList();
  const ImRect content =
      chrome_.ContentRect(ImVec2(static_cast<float>(ClientWidth()),
                                 static_cast<float>(ClientHeight())));
  const preview::Rect rect{content.Min.x, content.Min.y, content.GetWidth(),
                           content.GetHeight()};
  session_.RenderFrame(draw_list, rect);

  ChromeState state;
  state.file_name = session_.FileName();
  state.status = session_.StatusText();
  state.loading = session_.Loading();
  state.has_error = session_.HasError();
  state.error_code = session_.GetErrorCode();
  state.error_detail = session_.ErrorDetail();
  state.kind = session_.Kind();
  state.dark = dark_;

  ChromeActions actions;
  actions.on_open_default = [this] { ActionOpenDefault(); };
  actions.on_copy_path = [this] { ActionCopyPath(); };
  actions.on_show_folder = [this] { ActionShowFolder(); };
  actions.on_close = [this] { CloseUserRequest(); };
  actions.on_retry = [this] { ActionRetry(); };
  chrome_.Draw(state, actions);

  imgui_.Render();
  if (!gfx_.Present()) OnDeviceLoss();
  session_.ClearDirty();
  ++frame_counter_;
}

void App::OnDeviceLoss() {
  if (!gfx_.RecreateAfterDeviceLoss()) return;
  imgui_.InvalidateDeviceObjects();
  imgui_.RecreateDeviceObjects();
  // Textures were released with the old device; suspend and re-open the provider
  // so pixels are re-uploaded.
  session_.Suspend();
  session_.Retry();
}

// ---- SessionDelegate ---------------------------------------------------------

void App::OnRepaintRequested() {}

void App::OnReady(uint32_t seq, preview::ContentKind kind) {
  QPK_LOG_INFO("host", "provider ready");
  pipe_.SendReady(seq, kind);
}

void App::OnFirstFrame(uint32_t seq, uint32_t elapsed_ms) {
  first_frame_reported_ = true;
  first_frame_shown_ = true;
  elapsed_ms_ = elapsed_ms;
  qpk::Log::Instance().Write(qpk::LogLevel::Info, "host", "first frame on screen",
                             qpk::ErrorCode::Ok, {}, {}, elapsed_ms);
  pipe_.SendFirstFrame(seq, elapsed_ms);
}

void App::OnError(uint32_t seq, ErrorCode code, std::wstring detail) {
  qpk::Log::Instance().Write(qpk::LogLevel::Warning, "host", "provider reported error", code);
  pipe_.SendError(seq, code, std::move(detail));
}

void App::EnsureWindowVisible() {
  if (!visible_) {
    recorded_foreground_ = GetForegroundWindow();
    window_.ApplyMonitorGeometry();
    gfx_.Resize(ClientWidth(), ClientHeight());
    window_.ApplyBackdropAndCorners(dark_);
    window_.ShowNoActivate();
    visible_ = true;
    SetTimer(window_.Hwnd(), kFocusTimerId, kFocusPollMs, nullptr);
  }
  last_open_time_ = std::chrono::steady_clock::now();
}

// ---- PipeClient::Sink --------------------------------------------------------

void App::OnMessage(const ipc::Message& message) {
  qpk::Log::Instance().Write(qpk::LogLevel::Info, "host", "posting message to ui thread",
                             qpk::ErrorCode::Ok, {}, {}, 0, MessageTypeName(message.type));
  auto* heap_message = new ipc::Message(message);
  PostMessageW(window_.Hwnd(), kWmAppIpcMessage, 0,
               reinterpret_cast<LPARAM>(heap_message));
}

void App::OnPipeBroken() {
  // Core is gone: there is nobody to report back to, so exit the process.
  QPK_LOG_WARN("host", "pipe broken, exiting");
  running_ = false;
  PostQuitMessage(0);
}

// ---- IPC dispatch ------------------------------------------------------------

void App::DispatchIpc(const ipc::Message& message) {
  using namespace qpk::ipc;
  switch (message.type) {
    case MessageType::OpenFile: {
      OpenFilePayload payload{};
      std::wstring display_name;
      if (!ParseOpenFileMessage(message, payload, display_name)) {
        QPK_LOG_WARN("host", "openfile parse failed");
        return;
      }

      preview::PreviewRequest request;
      request.display_name = std::move(display_name);
      request.extension = qpk::ExtensionOf(request.display_name);
      request.size = payload.size;
      request.mtime = payload.mtime;
      request.file = reinterpret_cast<HANDLE>(static_cast<uintptr_t>(payload.handle));
      request.seq = payload.seq;
      request.cloud_placeholder = (payload.flags & kFlagCloudPlaceholder) != 0;
      request.network_path = (payload.flags & kFlagNetworkPath) != 0;
      probe_handle_ = request.file;

      qpk::Log::Instance().Write(qpk::LogLevel::Info, "host", "openfile dispatched",
                                 qpk::ErrorCode::Ok, qpk::WideToUtf8(request.extension),
                                 {}, 0, "OpenFile");
      SetEvent(openfile_event_);
      last_open_time_ = std::chrono::steady_clock::now();
      // The duplicated handle belongs to this process now; the session closes
      // it when the provider is replaced or released.
      session_.StartRequest(request, true);
      break;
    }
    case MessageType::Cancel:
      QPK_LOG_INFO("host", "cancel received");
      session_.CancelCurrent(static_cast<uint32_t>(message.seq));
      break;
    case MessageType::Resize:
      // Host geometry follows the monitor work area; Core-driven size hints are
      // ignored for now.
      break;
    case MessageType::Input: {
      const InputPayload* payload = message.As<InputPayload>();
      if (payload != nullptr) ApplyInput(*payload);
      break;
    }
    case MessageType::Close: {
      const ClosePayload* payload = message.As<ClosePayload>();
      const auto reason = payload != nullptr ? static_cast<CloseReason>(payload->reason)
                                             : CloseReason::UserRequest;
      QPK_LOG_INFO("host", "close received from core");
      CloseByCore(reason);
      break;
    }
    case MessageType::Shutdown:
      QPK_LOG_INFO("host", "shutdown received");
      running_ = false;
      // Drop the pipe so the blocked reader thread wakes and exits; the
      // destructor then joins it cleanly instead of waiting on a blocked read.
      pipe_.Disconnect();
      PostQuitMessage(0);
      break;
    default:
      // Ready / FirstFrame / Error / Heartbeat are Host -> Core only.
      break;
  }
}

void App::ApplyInput(const ipc::InputPayload& payload) {
  preview::InputEvent event;
  event.type = MapInputKind(payload.kind);
  event.key = payload.key;
  event.wheel = payload.wheel;
  event.x = payload.x;
  event.y = payload.y;
  event.down = payload.down != 0;
  session_.FeedInput(event);
}

// ---- Window lifecycle --------------------------------------------------------

void App::HideAndRelease() {
  visible_ = false;
  if (window_.Hwnd() != nullptr) KillTimer(window_.Hwnd(), kFocusTimerId);
  window_.Hide();
  session_.CloseProvider();
}

void App::CloseUserRequest() {
  if (pipe_.Connected()) pipe_.SendClose(ipc::CloseReason::UserRequest);
  HideAndRelease();
}

void App::CloseByCore(ipc::CloseReason reason) {
  HideAndRelease();
  if (reason == ipc::CloseReason::CoreShutdown) {
    running_ = false;
    PostQuitMessage(0);
  }
}

void App::OnTimer(UINT_PTR timer_id) {
  if (timer_id == kFocusTimerId) {
    // Focus-lost close only counts after the window has actually become active
    // at least once, or the first frame has already been shown. Before that,
    // an early foreground switch must not tear down a preview that has not
    // appeared yet; Esc and Core-driven Close remain allowed separately.
    const HWND foreground = GetForegroundWindow();
    if (visible_ && FocusEligible() && foreground != nullptr &&
        foreground != window_.Hwnd() && foreground != recorded_foreground_) {
      ++foreground_changes_;
      QPK_LOG_WARN("host", "foreground changed, closing focus-lost");
      CloseByCore(ipc::CloseReason::FocusLost);
    }
    return;
  }
  if (timer_id == kHeartbeatTimerId) {
    pipe_.SendHeartbeat(frame_counter_, WorkingSetMb());
    return;
  }
  if (timer_id == kIdleTimerId) {
    const auto idle = std::chrono::steady_clock::now() - last_open_time_;
    if (!visible_ && !session_.HasActiveSession() &&
        idle > std::chrono::seconds(kIdleExitSeconds)) {
      pipe_.SendClose(ipc::CloseReason::HostIdle);
      running_ = false;
      PostQuitMessage(0);
    }
  }
}

// ---- Shell actions -----------------------------------------------------------

void App::ActionOpenDefault() {
  const std::wstring target =
      args_.file.empty() ? session_.FileName() : args_.file;
  if (target.empty()) return;
  ShellExecuteW(nullptr, L"open", target.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void App::ActionCopyPath() {
  const std::wstring text = session_.FileName();
  if (text.empty() || !OpenClipboard(window_.Hwnd())) return;
  EmptyClipboard();
  const size_t bytes = (text.size() + 1) * sizeof(wchar_t);
  HGLOBAL global = GlobalAlloc(GMEM_MOVEABLE, bytes);
  if (global != nullptr) {
    void* locked = GlobalLock(global);
    if (locked != nullptr) {
      std::memcpy(locked, text.c_str(), bytes);
      GlobalUnlock(global);
      SetClipboardData(CF_UNICODETEXT, global);
    } else {
      GlobalFree(global);
    }
  }
  CloseClipboard();
}

void App::ActionShowFolder() {
  const std::wstring name = session_.FileName();
  if (name.empty()) return;
  const std::wstring params = L"/select,\"" + name + L"\"";
  ShellExecuteW(nullptr, L"open", L"explorer.exe", params.c_str(), nullptr,
                SW_SHOWNORMAL);
}

void App::ActionRetry() { session_.Retry(); }

// ---- Window proc -------------------------------------------------------------

LRESULT App::HandleMessage(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
  if (ImGui_ImplWin32_WndProcHandler(hwnd, message, wparam, lparam)) return 0;

  switch (message) {
    case kWmAppIpcMessage: {
      auto* heap_message = reinterpret_cast<ipc::Message*>(lparam);
      std::unique_ptr<ipc::Message> guard(heap_message);
      DispatchIpc(*heap_message);
      return 0;
    }
    case kWmAppPipeBroken:
      OnPipeBroken();
      return 0;
    case kWmAppHostCallback:
      session_.ApplyHostCallback(lparam);
      return 0;
    case kWmAppOpenDone:
      session_.OnOpenDone(static_cast<uint32_t>(wparam));
      return 0;
    case WM_TIMER:
      OnTimer(wparam);
      return 0;
    case WM_DPICHANGED: {
      const UINT dpi = static_cast<UINT>(HIWORD(wparam));
      const RECT* suggested = reinterpret_cast<const RECT*>(lparam);
      window_.HandleDpiChanged(dpi, *suggested);
      gfx_.Resize(ClientWidth(), ClientHeight());
      imgui_.ApplyDpi(dpi);
      QPK_LOG_DEBUG("host", "WM_DPICHANGED");
      return 0;
    }
    case WM_KEYDOWN:
      if (wparam == VK_ESCAPE) CloseUserRequest();
      return 0;
    case WM_ACTIVATE: {
      const auto state = static_cast<DWORD>(LOWORD(wparam));
      if (state == WA_ACTIVE || state == WA_CLICKACTIVE) activated_once_ = true;
      const HWND foreground = GetForegroundWindow();
      if (visible_ && FocusEligible() && foreground != nullptr && foreground != hwnd &&
          foreground != recorded_foreground_) {
        ++foreground_changes_;
        QPK_LOG_WARN("host", "activate focus-lost close");
        CloseByCore(ipc::CloseReason::FocusLost);
      }
      return 0;
    }
    case WM_KILLFOCUS: {
      const HWND foreground = GetForegroundWindow();
      if (visible_ && FocusEligible() && foreground != nullptr && foreground != hwnd &&
          foreground != recorded_foreground_) {
        ++foreground_changes_;
        QPK_LOG_WARN("host", "killfocus focus-lost close");
        CloseByCore(ipc::CloseReason::FocusLost);
      }
      return 0;
    }
    case WM_CLOSE:
      CloseUserRequest();
      return 0;
    case WM_DESTROY:
      running_ = false;
      return 0;
    default:
      return DefWindowProcW(hwnd, message, wparam, lparam);
  }
}

}  // namespace qpk::host
