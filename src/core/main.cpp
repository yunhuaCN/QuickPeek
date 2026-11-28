// QuickPeek.Core: tray resident process. Owns the global space hook, resolves
// the Explorer selection and launches the sandboxed preview Host.
//
// Skeleton scope: hook -> selection -> host process. The handle-passing IPC
// broker lands with the core integration milestone (docs/adr/0003-ipc.md).

#include <windows.h>
#include <shellapi.h>

#include "host_launcher.h"
#include "qpk/common/log.h"
#include "qpk/common/strings.h"
#include "selection.h"

namespace {

constexpr UINT kMsgSpaceDown = WM_APP + 1;
constexpr UINT kMsgSpaceUp = WM_APP + 2;
constexpr UINT kMsgTray = WM_APP + 3;
constexpr UINT kTimerFocus = 1;
constexpr UINT kTrayId = 1;

HWND g_message_window = nullptr;
HHOOK g_keyboard_hook = nullptr;
NOTIFYICONDATAW g_tray{};
bool g_space_down = false;
bool g_paused = false;

void ShowBalloon(const wchar_t* text) {
  g_tray.uFlags = NIF_INFO;
  wcscpy_s(g_tray.szInfoTitle, L"QuickPeek");
  wcscpy_s(g_tray.szInfo, text);
  g_tray.dwInfoFlags = NIIF_INFO;
  Shell_NotifyIconW(NIM_MODIFY, &g_tray);
}

void BuildTrayMenu(HMENU menu) {
  AppendMenuW(menu, MF_STRING | (g_paused ? MF_CHECKED : 0), 1, L"暂停预览");
  AppendMenuW(menu, MF_STRING, 2, L"打开设置");
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(menu, MF_STRING, 3, L"退出");
}

LRESULT CALLBACK LowLevelKeyboard(int code, WPARAM wparam, LPARAM lparam) {
  if (code != HC_ACTION || g_paused || g_message_window == nullptr) {
    return CallNextHookEx(g_keyboard_hook, code, wparam, lparam);
  }

  const KBDLLHOOKSTRUCT* info = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lparam);
  if (info->vkCode != VK_SPACE) return CallNextHookEx(g_keyboard_hook, code, wparam, lparam);

  const bool down = (wparam == WM_KEYDOWN || wparam == WM_SYSKEYDOWN);
  const bool up = (wparam == WM_KEYUP || wparam == WM_SYSKEYUP);
  if (!down && !up) return CallNextHookEx(g_keyboard_hook, code, wparam, lparam);

  const HWND foreground = GetForegroundWindow();
  if (!qpk::core::IsSupportedHostWindow(foreground)) {
    return CallNextHookEx(g_keyboard_hook, code, wparam, lparam);
  }
  if (qpk::core::ShouldPassThroughKeyboard(foreground)) {
    return CallNextHookEx(g_keyboard_hook, code, wparam, lparam);
  }

  if (down && !g_space_down) {
    g_space_down = true;
    PostMessageW(g_message_window, kMsgSpaceDown, 0, 0);
    return 1;  // swallow so the shell does not see the space
  }
  if (up && g_space_down) {
    g_space_down = false;
    PostMessageW(g_message_window, kMsgSpaceUp, 0, 0);
    return 1;
  }
  return CallNextHookEx(g_keyboard_hook, code, wparam, lparam);
}

LRESULT CALLBACK MessageProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
  switch (message) {
    case kMsgSpaceDown: {
      const HWND foreground = GetForegroundWindow();
      const auto selection = qpk::core::ReadExplorerSelection(foreground);
      if (!selection || selection->items.empty()) {
        ShowBalloon(L"先选中一个文件");
        g_space_down = false;
        break;
      }
      const std::wstring& path = selection->items[static_cast<size_t>(selection->marked_index)];
      if (!qpk::core::LaunchPreviewHost(path)) ShowBalloon(L"预览窗口启动失败");
      break;
    }
    case kMsgSpaceUp:
      qpk::core::ClosePreviewHost();
      break;
    case kMsgTray:
      if (LOWORD(lparam) == WM_RBUTTONUP || LOWORD(lparam) == WM_CONTEXTMENU) {
        HMENU menu = CreatePopupMenu();
        BuildTrayMenu(menu);
        POINT cursor{};
        GetCursorPos(&cursor);
        SetForegroundWindow(hwnd);
        TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, cursor.x, cursor.y, 0, hwnd,
                       nullptr);
        DestroyMenu(menu);
      }
      break;
    case WM_COMMAND:
      switch (LOWORD(wparam)) {
        case 1:
          g_paused = !g_paused;
          QPK_LOG_INFO("core", g_paused ? "preview paused" : "preview resumed");
          break;
        case 2:
          ShowBalloon(L"设置页将在 1.0 提供");
          break;
        case 3:
          PostMessageW(hwnd, WM_CLOSE, 0, 0);
          break;
        default:
          break;
      }
      break;
    case WM_TIMER:
      if (wparam == kTimerFocus && qpk::core::IsPreviewHostRunning()) {
        const HWND foreground = GetForegroundWindow();
        if (foreground != nullptr && !qpk::core::IsSupportedHostWindow(foreground)) {
          qpk::core::ClosePreviewHost();
        }
      }
      break;
    case WM_DESTROY:
      PostQuitMessage(0);
      break;
    default:
      return DefWindowProcW(hwnd, message, wparam, lparam);
  }
  return 0;
}

void AddTrayIcon(HWND hwnd) {
  g_tray = {};
  g_tray.cbSize = sizeof(g_tray);
  g_tray.hWnd = hwnd;
  g_tray.uID = kTrayId;
  g_tray.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
  g_tray.uCallbackMessage = kMsgTray;
  g_tray.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
  wcscpy_s(g_tray.szTip, L"QuickPeek — 空格预览");
  Shell_NotifyIconW(NIM_ADD, &g_tray);
}

void RemoveTrayIcon() {
  Shell_NotifyIconW(NIM_DELETE, &g_tray);
}

}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, LPWSTR, int) {
  SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

  HANDLE single_instance = CreateMutexW(nullptr, TRUE, L"Global\\QuickPeek.Core.SingleInstance");
  if (single_instance == nullptr || GetLastError() == ERROR_ALREADY_EXISTS) {
    return 0;
  }

  qpk::Log::Instance().Initialize(L"core", qpk::LogLevel::Info);
  QPK_LOG_INFO("core", "starting");

  CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

  WNDCLASSEXW window_class{};
  window_class.cbSize = sizeof(window_class);
  window_class.lpfnWndProc = MessageProc;
  window_class.hInstance = instance;
  window_class.lpszClassName = L"QuickPeek.MessageWindow";
  RegisterClassExW(&window_class);

  g_message_window = CreateWindowExW(0, L"QuickPeek.MessageWindow", L"QuickPeek", 0, 0, 0, 0, 0,
                                     HWND_MESSAGE, nullptr, instance, nullptr);
  if (g_message_window == nullptr) {
    QPK_LOG_ERROR("core", "message window creation failed");
    return 1;
  }

  AddTrayIcon(g_message_window);
  SetTimer(g_message_window, kTimerFocus, 200, nullptr);

  g_keyboard_hook = SetWindowsHookExW(WH_KEYBOARD_LL, LowLevelKeyboard, instance, 0);
  if (g_keyboard_hook == nullptr) {
    QPK_LOG_ERROR("core", "low level keyboard hook failed");
    ShowBalloon(L"全局空格钩子安装失败，可在设置中改用组合热键");
  }

  MSG message{};
  while (GetMessageW(&message, nullptr, 0, 0) > 0) {
    TranslateMessage(&message);
    DispatchMessageW(&message);
  }

  if (g_keyboard_hook != nullptr) UnhookWindowsHookEx(g_keyboard_hook);
  RemoveTrayIcon();
  qpk::Log::Instance().Shutdown();
  if (single_instance != nullptr) CloseHandle(single_instance);
  CoUninitialize();
  return 0;
}
