#pragma once

#include <windows.h>

namespace qpk::host {

// Borderless, non-activating popup window owned by the Host process.
//
// The window never activates: WS_EX_NOACTIVATE plus SW_SHOWNOACTIVATE, and the
// Host code path never calls SetForegroundWindow / SetActiveWindow /
// BringWindowToTop. Composition (DirectComposition) supplies per-pixel
// transparency, so no redirection bitmap is requested.
class PreviewWindow {
 public:
  PreviewWindow() = default;
  ~PreviewWindow();

  bool Create(HINSTANCE instance, LONG_PTR user_data);
  void Destroy();

  HWND Hwnd() const { return hwnd_; }
  UINT Dpi() const { return dpi_; }
  int ClientWidth() const;
  int ClientHeight() const;
  RECT ClientRect() const;

  void ShowNoActivate();
  void Hide();

  // Recomputes size and position from the monitor under the cursor and applies
  // the clamped 70% work-area geometry.
  void ApplyMonitorGeometry();

  // WM_DPICHANGED entry: moves/resizes to the suggested rectangle and records
  // the new DPI. Device/ImGui rebuild is driven by the caller.
  void HandleDpiChanged(UINT new_dpi, const RECT& suggested);

  // Class forwarder: routes to the App pointer stored in GWLP_USERDATA.
  static LRESULT CALLBACK StaticProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam);

  // Runs the backdrop fallback chain (Mica -> Acrylic -> blur behind -> solid)
  // and the Win11 rounded corner attribute. Every step is best-effort; a
  // failure must never abort window creation.
  void ApplyBackdropAndCorners(bool dark);

 private:
  HWND hwnd_ = nullptr;
  UINT dpi_ = 96;
  bool dark_ = true;
};

}  // namespace qpk::host
