// QuickPeek.Core: tray resident process. Owns the global space hook, resolves
// the Explorer selection and schedules the sandboxed preview Host through the
// Broker. The Core holds no decoder and caches no file content.

#include <windows.h>
#include <objbase.h>
#include <shellapi.h>

#include <cstdint>
#include <cstdio>
#include <cwchar>
#include <optional>
#include <string>

#include "broker.h"
#include "config.h"
#include "qpk/common/error_code.h"
#include "qpk/common/log.h"
#include "qpk/common/strings.h"
#include "selection.h"
#include "selection_hooks.h"
#include "tray.h"

namespace {

constexpr UINT kMsgEscape = WM_APP + 1;
constexpr UINT kMsgTray = WM_APP + 2;
constexpr UINT kMsgArrow = WM_APP + 3;
constexpr UINT kPollTimer = 1;
constexpr UINT kSelectionTimer = 2;
constexpr UINT kSpaceTimer = 3;
constexpr UINT kPollIntervalMs = 120;
constexpr UINT kSelectionDebounceMs = 100;
constexpr UINT kSpaceDebounceMs = 80;

qpk::core::Broker g_broker;
qpk::core::Settings g_settings;
qpk::core::Tray g_tray;

HWND g_window = nullptr;
HHOOK g_keyboard_hook = nullptr;
bool g_paused = false;
bool g_preview_open = false;
bool g_space_held = false;
HWND g_foreground_at_open = nullptr;
std::optional<qpk::core::SelectionResult> g_current_selection;
std::optional<qpk::core::SelectionResult> g_pending_selection;
int g_poll_ticks = 0;

void OpenDirectory(const std::wstring& directory) {
  ShellExecuteW(nullptr, L"open", directory.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void ClosePreview(qpk::ipc::CloseReason reason) {
  g_broker.ClosePreview(reason);
  g_preview_open = false;
  g_current_selection.reset();
  g_pending_selection.reset();
  KillTimer(g_window, kSelectionTimer);
}

void OpenCurrentSelection() {
  const HWND foreground = GetForegroundWindow();
  auto selection = qpk::core::ReadExplorerSelection(foreground);
  if (!selection || selection->items.empty()) {
    g_tray.ShowBalloon(L"先选中一个文件");
    return;
  }
  const std::wstring& path =
      selection->items[static_cast<size_t>(selection->marked_index)];

  uint32_t seq = 0;
  qpk::ErrorCode code = qpk::ErrorCode::Ok;
  if (!g_broker.OpenPreview(path, seq, code)) {
    const auto presentation =
        qpk::GetErrorPresentation(code, g_settings.language == L"zh");
    g_tray.ShowBalloon(presentation.primary);
    return;
  }
  g_current_selection = std::move(selection);
  g_foreground_at_open = foreground;
  g_preview_open = true;
}

void CheckSelectionChange(HWND foreground) {
  auto fresh = qpk::core::ReadExplorerSelection(foreground);
  if (!fresh) return;
  const bool changed = !g_current_selection ||
                       fresh->items != g_current_selection->items ||
                       fresh->marked_index != g_current_selection->marked_index;
  if (changed) {
    g_pending_selection = std::move(fresh);
    KillTimer(g_window, kSelectionTimer);
    SetTimer(g_window, kSelectionTimer, kSelectionDebounceMs, nullptr);
  }
}

void ReopenPendingSelection() {
  if (!g_pending_selection || !g_preview_open) return;
  g_current_selection = g_pending_selection;
  g_pending_selection.reset();
  const std::wstring& path =
      g_current_selection->items[static_cast<size_t>(g_current_selection->marked_index)];
  uint32_t seq = 0;
  qpk::ErrorCode code = qpk::ErrorCode::Ok;
  g_broker.OpenPreview(path, seq, code);
}

LRESULT CALLBACK LowLevelKeyboard(int code, WPARAM wparam, LPARAM lparam) {
  if (code != HC_ACTION || g_window == nullptr) {
    return CallNextHookEx(g_keyboard_hook, code, wparam, lparam);
  }
  const auto* info = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lparam);
  const bool down = (wparam == WM_KEYDOWN || wparam == WM_SYSKEYDOWN);
  const bool up = (wparam == WM_KEYUP || wparam == WM_SYSKEYUP);

  if (info->vkCode == VK_ESCAPE) {
    if (g_preview_open) {
      PostMessageW(g_window, kMsgEscape, 0, 0);
      return 1;
    }
    return CallNextHookEx(g_keyboard_hook, code, wparam, lparam);
  }

  if ((info->vkCode == VK_LEFT || info->vkCode == VK_RIGHT) && g_preview_open) {
    PostMessageW(g_window, kMsgArrow, info->vkCode, 0);
    return 1;
  }

  if (info->vkCode != VK_SPACE) {
    return CallNextHookEx(g_keyboard_hook, code, wparam, lparam);
  }
  if (!down && !up) return CallNextHookEx(g_keyboard_hook, code, wparam, lparam);

  const HWND foreground = GetForegroundWindow();
  if (g_paused || !qpk::core::IsSupportedHostWindow(foreground) ||
      qpk::core::ShouldPassThroughKeyboard(foreground)) {
    return CallNextHookEx(g_keyboard_hook, code, wparam, lparam);
  }

  if (down && !g_space_held) {
    g_space_held = true;
    KillTimer(g_window, kSpaceTimer);
    SetTimer(g_window, kSpaceTimer, kSpaceDebounceMs, nullptr);
    return 1;
  }
  if (up && g_space_held) {
    g_space_held = false;
    KillTimer(g_window, kSpaceTimer);
    if (g_settings.mode == L"hold" && g_preview_open) {
      ClosePreview(qpk::ipc::CloseReason::UserRequest);
    }
    return 1;
  }
  return CallNextHookEx(g_keyboard_hook, code, wparam, lparam);
}

LRESULT CALLBACK MessageProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
  switch (message) {
    case kMsgArrow: {
      if (!g_current_selection || g_current_selection->items.size() < 2) break;
      const int count = static_cast<int>(g_current_selection->items.size());
      int index = g_current_selection->marked_index;
      index = (wparam == VK_LEFT) ? (index - 1 + count) % count : (index + 1) % count;
      g_current_selection->marked_index = index;
      const std::wstring& path = g_current_selection->items[static_cast<size_t>(index)];
      uint32_t seq = 0;
      qpk::ErrorCode code = qpk::ErrorCode::Ok;
      g_broker.OpenPreview(path, seq, code);
      break;
    }
    case kMsgEscape:
      ClosePreview(qpk::ipc::CloseReason::UserRequest);
      break;
    case kMsgTray:
      if (LOWORD(lparam) == WM_RBUTTONUP || LOWORD(lparam) == WM_CONTEXTMENU) {
        g_tray.ShowContextMenu(hwnd, g_paused);
      } else if (LOWORD(lparam) == WM_LBUTTONDBLCLK) {
        OpenDirectory(qpk::core::SettingsDirectory());
      }
      break;
    case WM_COMMAND:
      switch (LOWORD(wparam)) {
        case qpk::core::kTrayCmdPause:
          g_paused = !g_paused;
          QPK_LOG_INFO("core", g_paused ? "preview paused" : "preview resumed");
          break;
        case qpk::core::kTrayCmdSettings:
          OpenDirectory(qpk::core::SettingsDirectory());
          break;
        case qpk::core::kTrayCmdLogs:
          OpenDirectory(qpk::core::LogDirectory());
          break;
        case qpk::core::kTrayCmdExit:
          PostMessageW(hwnd, WM_CLOSE, 0, 0);
          break;
        default:
          break;
      }
      break;
    case WM_TIMER:
      if (wparam == kPollTimer) {
        g_broker.Pump();
        if (++g_poll_ticks % 5 == 0) g_broker.EnsurePrewarm();
        if (g_preview_open) {
          const HWND foreground = GetForegroundWindow();
          if (foreground != g_foreground_at_open) {
            ClosePreview(qpk::ipc::CloseReason::FocusLost);
          } else {
            CheckSelectionChange(foreground);
          }
        }
      } else if (wparam == kSelectionTimer) {
        KillTimer(hwnd, kSelectionTimer);
        ReopenPendingSelection();
      } else if (wparam == kSpaceTimer) {
        KillTimer(hwnd, kSpaceTimer);
        if (g_settings.mode == L"toggle" && g_preview_open) {
          ClosePreview(qpk::ipc::CloseReason::UserRequest);
        } else {
          OpenCurrentSelection();
        }
      }
      break;
    case WM_ENDSESSION:
      ClosePreview(qpk::ipc::CloseReason::CoreShutdown);
      g_broker.Shutdown();
      PostQuitMessage(0);
      break;
    case WM_DESTROY:
      PostQuitMessage(0);
      break;
    default:
      return DefWindowProcW(hwnd, message, wparam, lparam);
  }
  return 0;
}

int RunDiag(const std::wstring& target) {
  qpk::core::Broker broker;
  uint32_t seq = 0;
  qpk::ErrorCode code = qpk::ErrorCode::Ok;
  if (!broker.OpenPreview(target, seq, code)) {
    std::printf("diag: error %d\n", static_cast<int>(code));
    broker.Shutdown();
    return 100 + static_cast<int>(code);
  }
  uint32_t elapsed_ms = 0;
  const bool ready = broker.WaitForOutcome(5000, elapsed_ms, code);
  if (ready) {
    std::printf("diag: ready %ums\n", elapsed_ms);
  } else {
    std::printf("diag: error %d\n", static_cast<int>(code));
  }
  broker.Shutdown();
  return ready ? 0 : 100 + static_cast<int>(code);
}

int RunDiagSelection(HWND target) {
  if (target == nullptr) target = GetForegroundWindow();
  wchar_t class_name[256]{};
  GetClassNameW(target, class_name, static_cast<int>(std::size(class_name)));
  std::printf("selection: hwnd=%p class=%ls\n", target, class_name);
  std::printf("selection: supported=%d passthrough=%d\n",
              qpk::core::IsSupportedHostWindow(target) ? 1 : 0,
              qpk::core::ShouldPassThroughKeyboard(target) ? 1 : 0);

  const auto selection = qpk::core::ReadExplorerSelection(target);
  if (!selection || selection->items.empty()) {
    std::printf("selection: none\n");
    return 1;
  }
  std::printf("selection: items=%zu marked=%d\n", selection->items.size(),
              selection->marked_index);
  std::printf("selection: current=%ls\n",
              selection->items[static_cast<size_t>(selection->marked_index)].c_str());
  return 0;
}

int RunDiagBroker() {
  qpk::core::Broker broker;
  const uint64_t first_start = GetTickCount64();
  const bool first = broker.WaitForHello(3000);
  const uint32_t first_ms = static_cast<uint32_t>(GetTickCount64() - first_start);
  if (!first) {
    std::printf("diag: error %d\n", static_cast<int>(broker.LastError()));
    broker.Shutdown();
    return 1;
  }
  std::printf("diag: broker hello %ums\n", first_ms);

  broker.KillHostsForDiagnostics();
  const uint64_t restart_start = GetTickCount64();
  broker.EnsurePrewarm();
  const bool restarted = broker.WaitForHello(3000);
  const uint32_t restart_ms = static_cast<uint32_t>(GetTickCount64() - restart_start);
  if (restarted) {
    std::printf("diag: broker restart %ums\n", restart_ms);
  } else {
    std::printf("diag: error restart %d\n", static_cast<int>(broker.LastError()));
  }
  broker.Shutdown();
  return restarted ? 0 : 1;
}

}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, LPWSTR, int) {
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

  int argc = 0;
  LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
  const std::wstring arg1 = argc > 1 ? argv[1] : L"";
  const std::wstring arg2 = argc > 2 ? argv[2] : L"";

  g_settings = qpk::core::LoadSettings();
  const auto log_level = static_cast<qpk::LogLevel>(g_settings.log_level);
  qpk::Log::Instance().Initialize(L"qpk", log_level);

  if (arg1 == L"--diag") {
    const int result = arg2.empty() ? 1 : RunDiag(arg2);
    qpk::Log::Instance().Shutdown();
    return result;
  }
  if (arg1 == L"--diag-broker") {
    const int result = RunDiagBroker();
    qpk::Log::Instance().Shutdown();
    return result;
  }
  if (arg1 == L"--diag-selection") {
    HWND target = nullptr;
    if (!arg2.empty()) {
      target = reinterpret_cast<HWND>(
          static_cast<uintptr_t>(std::wcstoull(arg2.c_str(), nullptr, 0)));
    }
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const int result = RunDiagSelection(target);
    CoUninitialize();
    qpk::Log::Instance().Shutdown();
    return result;
  }

  HANDLE single_instance = CreateMutexW(nullptr, TRUE, L"Global\\QuickPeek.Core.SingleInstance");
  if (single_instance == nullptr || GetLastError() == ERROR_ALREADY_EXISTS) {
    qpk::Log::Instance().Shutdown();
    return 0;
  }

  QPK_LOG_INFO("core", "starting");
  CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

  WNDCLASSEXW window_class{};
  window_class.cbSize = sizeof(window_class);
  window_class.lpfnWndProc = MessageProc;
  window_class.hInstance = instance;
  window_class.lpszClassName = L"QuickPeek.MessageWindow";
  RegisterClassExW(&window_class);

  g_window = CreateWindowExW(0, L"QuickPeek.MessageWindow", L"QuickPeek", 0, 0, 0, 0, 0,
                             HWND_MESSAGE, nullptr, instance, nullptr);
  if (g_window == nullptr) {
    QPK_LOG_ERROR("core", "message window creation failed");
    return 1;
  }

  g_tray.Create(g_window, kMsgTray, instance);
  SetTimer(g_window, kPollTimer, kPollIntervalMs, nullptr);
  g_broker.EnsurePrewarm();

  g_keyboard_hook = SetWindowsHookExW(WH_KEYBOARD_LL, LowLevelKeyboard, instance, 0);
  if (g_keyboard_hook == nullptr) {
    QPK_LOG_ERROR("core", "low level keyboard hook failed");
    g_tray.ShowBalloon(L"全局空格钩子安装失败");
  }

  MSG message{};
  while (GetMessageW(&message, nullptr, 0, 0) > 0) {
    TranslateMessage(&message);
    DispatchMessageW(&message);
  }

  if (g_keyboard_hook != nullptr) UnhookWindowsHookEx(g_keyboard_hook);
  ClosePreview(qpk::ipc::CloseReason::CoreShutdown);
  g_broker.Shutdown();
  g_tray.Destroy();
  qpk::Log::Instance().Shutdown();
  if (single_instance != nullptr) CloseHandle(single_instance);
  CoUninitialize();
  return 0;
}
