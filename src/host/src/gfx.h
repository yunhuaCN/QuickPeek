#pragma once

#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <dxgi1_2.h>
#include <dcomp.h>
#include <imgui.h>
#include <wrl/client.h>

#include <unordered_map>

namespace qpk::host {

// Owns the D3D11 device, composition swap chain, DirectComposition tree and the
// provider texture registry. All D3D access happens on the UI thread only.
class Gfx {
 public:
  Gfx() = default;
  ~Gfx();

  bool Init(HWND hwnd);
  void Shutdown();

  void Resize(int width, int height);
  void BeginFrame();
  // Returns false when the present reported device removal/reset; the caller
  // then runs the device-loss recovery path.
  bool Present();

  // Tears down and rebuilds device + swap chain + composition. Provider
  // textures are released; the session re-opens its provider to re-upload.
  bool RecreateAfterDeviceLoss();

  ID3D11Device* Device() const { return device_.Get(); }
  ID3D11DeviceContext* Context() const { return context_.Get(); }
  bool IsWarp() const { return warp_; }

  ImTextureID CreateTextureFromBgra(const void* pixels, int width, int height);
  void DestroyTexture(ImTextureID texture);

 private:
  bool CreateDevice(bool force_warp);
  bool CreateCompositionChain(int width, int height);
  void ReleaseBackBufferTarget();
  void ReleaseTextures();

  HWND hwnd_ = nullptr;
  Microsoft::WRL::ComPtr<ID3D11Device> device_;
  Microsoft::WRL::ComPtr<ID3D11DeviceContext> context_;
  Microsoft::WRL::ComPtr<IDXGISwapChain1> swap_;
  Microsoft::WRL::ComPtr<ID3D11RenderTargetView> rtv_;
  Microsoft::WRL::ComPtr<IDCompositionDevice> dcomp_;
  Microsoft::WRL::ComPtr<IDCompositionTarget> dcomp_target_;
  Microsoft::WRL::ComPtr<IDCompositionVisual> visual_;

  struct TextureEntry {
    Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
  };
  // ImTextureID is an opaque ImU64 in this ImGui build; the SRV pointer is
  // stored in the entry and only its address bits travel in the ID.
  std::unordered_map<ImTextureID, TextureEntry> textures_;
  bool warp_ = false;
  int device_losses_ = 0;
};

}  // namespace qpk::host
