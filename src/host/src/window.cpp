#include "window.h"
#include "host_common.h"
#include "app.h"

#include <dwmapi.h>

#ifndef DWMWA_WINDOW_CORNER_PREFERENCE
#define DWMWA_WINDOW_CORNER_PREFERENCE 33
#endif
#ifndef DWMWCP_ROUND
#define DWMWCP_ROUND 2
#endif
#ifndef DWMWA_SYSTEMBACKDROP_TYPE
#define DWMWA_SYSTEMBACKDROP_TYPE 38
#endif
#ifndef DWMSBT_TRANSIENTWINDOW
#define DWMSBT_TRANSIENTWINDOW 3
#endif

namespace qpk::host {
namespace {

// Undocumented composition attribute used for the Acrylic / blur-behind
// fallback. The declaration mirrors the ABI exported by user32.dll.
enum AccentState {
  kAccentDisabled = 0,
  kAccentEnableGradient = 1,
  kAccentEnableTransparentGradient = 2,
  kAccentEnableBlurBehind = 3,
  kAccentEnableAcrylicBlurBehind = 4,
};

struct AccentPolicy {
  AccentState accent_state;
  DWORD accent_flags;
  DWORD gradient_color;
  DWORD animation_id;
};

enum WindowCompositionAttrib {
  kWcaAccentPolicy = 19,
};

struct WindowCompositionAttributeData {
  WindowCompositionAttrib attrib;
  PVOID data;
  SIZE_T data_size;
};

using SetWindowCompositionAttributeFn =
    BOOL(WINAPI*)(HWND, WindowCompositionAttributeData*);

constexpr int Clamp(int value, int lo, int hi) { return value < lo ? lo : (value > hi ? hi : value); }

DWORD ThemeGradientColor(bool dark) {
  // 0xAABBGGRR. Alpha is high enough to keep text readable over the blur.
  return dark ? 0xB0202026u : 0xB0F5F5F8u;
}

}  // namespace

PreviewWindow::~PreviewWindow() { Destroy(); }

bool PreviewWindow::Create(HINSTANCE instance, LONG_PTR user_data) {
  WNDCLASSEXW wc{};
  wc.cbSize = sizeof(wc);
  wc.lpfnWndProc = StaticProc;
  wc.hInstance = instance;
  wc.lpszClassName = kWindowClass;
  wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
  wc.hbrBackground = nullptr;  // painted entirely through DComp + ImGui
  if (!RegisterClassExW(&wc)) {
    // ERROR_CLASS_ALREADY_EXISTS is fine when a previous Host instance
    // registered the class in this process; treat other errors as fatal.
    if (GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
  }

  const DWORD ex_style = WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_NOREDIRECTIONBITMAP;
  hwnd_ = CreateWindowExW(ex_style, kWindowClass, L"", WS_POPUP, CW_USEDEFAULT,
                           CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, nullptr, nullptr,
                           instance, nullptr);
  if (hwnd_ == nullptr) return false;

  SetWindowLongPtrW(hwnd_, GWLP_USERDATA, user_data);
  dpi_ = GetDpiForWindow(hwnd_);
  if (dpi_ == 0) dpi_ = 96;
  return true;
}

void PreviewWindow::Destroy() {
  if (hwnd_ != nullptr) {
    DestroyWindow(hwnd_);
    hwnd_ = nullptr;
  }
}

void PreviewWindow::ShowNoActivate() {
  if (hwnd_ != nullptr) ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
}

void PreviewWindow::Hide() {
  if (hwnd_ != nullptr) ShowWindow(hwnd_, SW_HIDE);
}

int PreviewWindow::ClientWidth() const {
  RECT rc = ClientRect();
  return rc.right - rc.left;
}

int PreviewWindow::ClientHeight() const {
  RECT rc = ClientRect();
  return rc.bottom - rc.top;
}

RECT PreviewWindow::ClientRect() const {
  RECT rc{};
  if (hwnd_ != nullptr) GetClientRect(hwnd_, &rc);
  return rc;
}

void PreviewWindow::ApplyMonitorGeometry() {
  if (hwnd_ == nullptr) return;

  POINT cursor{};
  GetCursorPos(&cursor);
  const HMONITOR monitor = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
  MONITORINFO mi{};
  mi.cbSize = sizeof(mi);
  if (!GetMonitorInfoW(monitor, &mi)) return;

  const int area_w = mi.rcWork.right - mi.rcWork.left;
  const int area_h = mi.rcWork.bottom - mi.rcWork.top;
  const int w = Clamp(static_cast<int>(area_w * kWorkAreaRatio), kMinWindowW, kMaxWindowW);
  const int h = Clamp(static_cast<int>(area_h * kWorkAreaRatio), kMinWindowH, kMaxWindowH);
  const int x = mi.rcWork.left + (area_w - w) / 2;
  const int y = mi.rcWork.top + (area_h - h) / 2;

  SetWindowPos(hwnd_, nullptr, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
}

void PreviewWindow::HandleDpiChanged(UINT new_dpi, const RECT& suggested) {
  dpi_ = new_dpi;
  if (hwnd_ == nullptr) return;
  SetWindowPos(hwnd_, nullptr, suggested.left, suggested.top, suggested.right - suggested.left,
               suggested.bottom - suggested.top, SWP_NOZORDER | SWP_NOACTIVATE);
}

void PreviewWindow::ApplyBackdropAndCorners(bool dark) {
  dark_ = dark;
  if (hwnd_ == nullptr) return;
  const uint32_t build = OsBuildNumber();

  // Rounded corners on Win11 22000+; older systems keep square corners rather
  // than painting a self-drawn mask.
  if (build >= 22000) {
    const int preference = DWMWCP_ROUND;
    DwmSetWindowAttribute(hwnd_, DWMWA_WINDOW_CORNER_PREFERENCE, &preference,
                          sizeof(preference));
  }

  // Step 1: Mica on Win11 22621+.
  if (build >= 22621) {
    const int backdrop = DWMSBT_TRANSIENTWINDOW;
    if (SUCCEEDED(DwmSetWindowAttribute(hwnd_, DWMWA_SYSTEMBACKDROP_TYPE, &backdrop,
                                       sizeof(backdrop)))) {
      return;
    }
  }

  // Step 2/3: Acrylic on Win11, blur-behind on Win10, through the undocumented
  // composition attribute.
  // Undocumented export: resolve it at runtime so no import library is needed.
  HMODULE user32 = GetModuleHandleW(L"user32.dll");
  auto set_accent = reinterpret_cast<SetWindowCompositionAttributeFn>(
      user32 != nullptr ? GetProcAddress(user32, "SetWindowCompositionAttribute") : nullptr);
  if (set_accent == nullptr) return;

  AccentPolicy policy{};
  policy.accent_state = build >= 22000 ? kAccentEnableAcrylicBlurBehind : kAccentEnableBlurBehind;
  policy.accent_flags = 2;
  policy.gradient_color = ThemeGradientColor(dark_);
  WindowCompositionAttributeData data{kWcaAccentPolicy, &policy, sizeof(policy)};
  if (set_accent(hwnd_, &data)) return;

  // Step 4: solid fallback. The renderer clears to a theme-tinted transparent
  // color; nothing else is required here.
}

LRESULT CALLBACK PreviewWindow::StaticProc(HWND hwnd, UINT message, WPARAM wparam,
                                            LPARAM lparam) {
  const LONG_PTR user = GetWindowLongPtrW(hwnd, GWLP_USERDATA);
  if (user != 0) {
    return reinterpret_cast<App*>(user)->HandleMessage(hwnd, message, wparam, lparam);
  }
  return DefWindowProcW(hwnd, message, wparam, lparam);
}

}  // namespace qpk::host
