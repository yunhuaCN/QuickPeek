#pragma once

#include <windows.h>
#include <imgui.h>

struct ID3D11Device;
struct ID3D11DeviceContext;

namespace qpk::host {

// Dear ImGui context plus the Win32 / DX11 backends and system font loading.
// Lives entirely on the UI thread.
class ImGuiLayer {
 public:
  ImGuiLayer() = default;
  ~ImGuiLayer();

  bool Init(HWND hwnd, ID3D11Device* device, ID3D11DeviceContext* context);
  void Shutdown();

  void NewFrame();
  void Render();

  // Rebuilds fonts and style scale for a new DPI (WM_DPICHANGED / cross-monitor
  // drag).
  void ApplyDpi(UINT dpi);

  // Device-loss hooks: drop GPU atlas objects, then recreate against the new
  // device.
  void InvalidateDeviceObjects();
  void RecreateDeviceObjects();

  UINT Dpi() const { return dpi_; }

 private:
  void LoadFonts(float scale);

  HWND hwnd_ = nullptr;
  UINT dpi_ = 96;
  bool initialized_ = false;
};

}  // namespace qpk::host
