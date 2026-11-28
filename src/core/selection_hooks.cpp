#include "selection_hooks.h"

#include <imm.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>

#include <array>

#include "qpk/common/strings.h"

namespace qpk::core {
namespace {

constexpr std::array<const wchar_t*, 6> kEditLikeClasses = {
    L"Edit", L"RichEdit20W", L"RichEdit50W", L"RICHEDIT60W", L"Scintilla", L"TEdit",
};

std::wstring ClassNameOf(HWND hwnd) {
  wchar_t buffer[256]{};
  GetClassNameW(hwnd, buffer, static_cast<int>(std::size(buffer)));
  return buffer;
}

bool IsEditLikeClass(const std::wstring& class_name) {
  for (const wchar_t* candidate : kEditLikeClasses) {
    if (_wcsicmp(class_name.c_str(), candidate) == 0) return true;
  }
  return false;
}

bool ModifierHeld() {
  const auto held = [](int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; };
  return held(VK_CONTROL) || held(VK_MENU) || held(VK_SHIFT) || held(VK_LWIN) ||
         held(VK_RWIN);
}

bool CompositionInProgress(HWND foreground) {
  HIMC context = ImmGetContext(foreground);
  if (context == nullptr) return false;
  const bool open = ImmGetOpenStatus(context) != FALSE;
  const LONG composition_bytes =
      ImmGetCompositionStringW(context, GCS_COMPSTR, nullptr, 0);
  ImmReleaseContext(foreground, context);
  return open || composition_bytes > 0;
}

bool FocusedControlCapturesKeys(HWND foreground) {
  const DWORD thread = GetWindowThreadProcessId(foreground, nullptr);
  GUITHREADINFO info{};
  info.cbSize = sizeof(info);
  if (!GetGUIThreadInfo(thread, &info) || info.hwndFocus == nullptr) return false;

  if (IsEditLikeClass(ClassNameOf(info.hwndFocus))) return true;

  LRESULT password_char = 0;
  DWORD_PTR result = 0;
  if (SendMessageTimeoutW(info.hwndFocus, EM_GETPASSWORDCHAR, 0, 0, SMTO_ABORTIFHUNG, 100,
                          &result) != 0) {
    password_char = static_cast<LRESULT>(result);
  }
  return password_char != 0;
}

bool PresentationOrFullscreenActive() {
  QUERY_USER_NOTIFICATION_STATE state = QUNS_ACCEPTS_NOTIFICATIONS;
  if (FAILED(SHQueryUserNotificationState(&state))) return false;
  return state == QUNS_RUNNING_D3D_FULL_SCREEN || state == QUNS_PRESENTATION_MODE ||
         state == QUNS_BUSY;
}

}  // namespace

bool IsPreviewWindow(HWND hwnd) {
  if (hwnd == nullptr) return false;
  return _wcsicmp(ClassNameOf(hwnd).c_str(), L"QuickPeek.HostWindow") == 0;
}

bool ShouldPassThroughKeyboard(HWND foreground) {
  if (foreground == nullptr) return true;
  if (IsPreviewWindow(foreground)) return true;
  if (ModifierHeld()) return true;
  if (CompositionInProgress(foreground)) return true;
  if (FocusedControlCapturesKeys(foreground)) return true;
  if (PresentationOrFullscreenActive()) return true;
  if (GetSystemMetrics(SM_REMOTESESSION) != 0) return true;
  return false;
}

}  // namespace qpk::core
