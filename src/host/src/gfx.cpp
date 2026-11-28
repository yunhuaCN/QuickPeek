#include "gfx.h"

#include <algorithm>

namespace qpk::host {
namespace {

using Microsoft::WRL::ComPtr;

constexpr D3D_FEATURE_LEVEL kFeatureLevels[] = {
    D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1,
};

}  // namespace

Gfx::~Gfx() { Shutdown(); }

bool Gfx::Init(HWND hwnd) {
  hwnd_ = hwnd;
  if (!CreateDevice(device_losses_ >= 2)) return false;

  RECT rc{};
  GetClientRect(hwnd_, &rc);
  const int w = std::max(1, static_cast<int>(rc.right - rc.left));
  const int h = std::max(1, static_cast<int>(rc.bottom - rc.top));
  return CreateCompositionChain(w, h);
}

void Gfx::Shutdown() {
  ReleaseTextures();
  ReleaseBackBufferTarget();
  swap_.Reset();
  visual_.Reset();
  dcomp_target_.Reset();
  dcomp_.Reset();
  context_.Reset();
  device_.Reset();
  hwnd_ = nullptr;
}

bool Gfx::CreateDevice(bool force_warp) {
  const UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT
#ifdef _DEBUG
                     | D3D11_CREATE_DEVICE_DEBUG
#endif
      ;

  const D3D_DRIVER_TYPE drivers[] = {
      force_warp ? D3D_DRIVER_TYPE_WARP : D3D_DRIVER_TYPE_HARDWARE,
      D3D_DRIVER_TYPE_WARP,
  };

  for (D3D_DRIVER_TYPE driver : drivers) {
    device_.Reset();
    context_.Reset();
    D3D_FEATURE_LEVEL obtained = D3D_FEATURE_LEVEL_11_0;
    const HRESULT hr = D3D11CreateDevice(
        nullptr, driver, 0, flags, kFeatureLevels, static_cast<UINT>(std::size(kFeatureLevels)),
        D3D11_SDK_VERSION, &device_, &obtained, &context_);
    if (SUCCEEDED(hr)) {
      warp_ = (driver == D3D_DRIVER_TYPE_WARP);
      return true;
    }
  }
  return false;
}

bool Gfx::CreateCompositionChain(int width, int height) {
  ComPtr<IDXGIDevice> dxgi_device;
  if (FAILED(device_.As(&dxgi_device))) return false;
  // Parent chain: device -> adapter -> factory; the adapter is the immediate
  // parent, so the factory cannot be requested directly from the device.
  ComPtr<IDXGIAdapter> adapter;
  if (FAILED(dxgi_device->GetParent(IID_PPV_ARGS(&adapter)))) return false;
  ComPtr<IDXGIFactory2> factory;
  if (FAILED(adapter->GetParent(IID_PPV_ARGS(&factory)))) return false;

  DXGI_SWAP_CHAIN_DESC1 desc{};
  desc.Width = static_cast<UINT>(width);
  desc.Height = static_cast<UINT>(height);
  desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
  desc.SampleDesc.Count = 1;
  desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
  desc.BufferCount = 2;
  desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
  desc.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
  desc.Scaling = DXGI_SCALING_STRETCH;

  if (FAILED(factory->CreateSwapChainForComposition(device_.Get(), &desc, nullptr, &swap_))) {
    return false;
  }

  if (FAILED(DCompositionCreateDevice(nullptr, IID_PPV_ARGS(&dcomp_)))) return false;
  if (FAILED(dcomp_->CreateTargetForHwnd(hwnd_, TRUE, &dcomp_target_))) return false;
  if (FAILED(dcomp_->CreateVisual(&visual_))) return false;
  if (FAILED(visual_->SetContent(swap_.Get()))) return false;
  if (FAILED(dcomp_target_->SetRoot(visual_.Get()))) return false;
  if (FAILED(dcomp_->Commit())) return false;

  ReleaseBackBufferTarget();
  ComPtr<ID3D11Texture2D> back_buffer;
  if (FAILED(swap_->GetBuffer(0, IID_PPV_ARGS(&back_buffer)))) return false;
  if (FAILED(device_->CreateRenderTargetView(back_buffer.Get(), nullptr, &rtv_))) return false;
  return true;
}

void Gfx::ReleaseBackBufferTarget() { rtv_.Reset(); }

void Gfx::ReleaseTextures() { textures_.clear(); }

void Gfx::Resize(int width, int height) {
  if (hwnd_ == nullptr || swap_ == nullptr || width <= 0 || height <= 0) return;
  ReleaseBackBufferTarget();
  if (FAILED(swap_->ResizeBuffers(0, static_cast<UINT>(width), static_cast<UINT>(height),
                                   DXGI_FORMAT_UNKNOWN, 0))) {
    return;
  }
  ComPtr<ID3D11Texture2D> back_buffer;
  if (SUCCEEDED(swap_->GetBuffer(0, IID_PPV_ARGS(&back_buffer)))) {
    device_->CreateRenderTargetView(back_buffer.Get(), nullptr, &rtv_);
  }
  // Re-attach the swap chain after buffer recreation, per the composition
  // residency rules.
  visual_->SetContent(swap_.Get());
  dcomp_->Commit();
}

void Gfx::BeginFrame() {
  if (rtv_ == nullptr) return;
  ID3D11RenderTargetView* targets[] = {rtv_.Get()};
  context_->OMSetRenderTargets(1, targets, nullptr);
  const float transparent[4] = {0.0f, 0.0f, 0.0f, 0.0f};
  context_->ClearRenderTargetView(rtv_.Get(), transparent);
}

bool Gfx::Present() {
  if (swap_ == nullptr) return false;
  const HRESULT hr = swap_->Present(1, 0);
  if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) return false;
  return SUCCEEDED(hr);
}

bool Gfx::RecreateAfterDeviceLoss() {
  ++device_losses_;
  ReleaseTextures();
  ReleaseBackBufferTarget();
  swap_.Reset();
  visual_.Reset();
  dcomp_target_.Reset();
  dcomp_.Reset();
  context_.Reset();
  device_.Reset();
  return Init(hwnd_);
}

ImTextureID Gfx::CreateTextureFromBgra(const void* pixels, int width, int height) {
  if (pixels == nullptr || width <= 0 || height <= 0 || device_ == nullptr) return 0;

  D3D11_TEXTURE2D_DESC desc{};
  desc.Width = static_cast<UINT>(width);
  desc.Height = static_cast<UINT>(height);
  desc.MipLevels = 1;
  desc.ArraySize = 1;
  desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
  desc.SampleDesc.Count = 1;
  desc.Usage = D3D11_USAGE_DEFAULT;
  desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

  D3D11_SUBRESOURCE_DATA init{};
  init.pSysMem = pixels;
  init.SysMemPitch = static_cast<UINT>(width * 4);

  ComPtr<ID3D11Texture2D> texture;
  if (FAILED(device_->CreateTexture2D(&desc, &init, &texture))) return 0;
  ComPtr<ID3D11ShaderResourceView> srv;
  if (FAILED(device_->CreateShaderResourceView(texture.Get(), nullptr, &srv))) return 0;

  TextureEntry entry;
  entry.texture = std::move(texture);
  entry.srv = std::move(srv);
  const ImTextureID id = static_cast<ImTextureID>(
      reinterpret_cast<uintptr_t>(entry.srv.Get()));
  textures_[id] = std::move(entry);
  return id;
}

void Gfx::DestroyTexture(ImTextureID texture) {
  if (texture == 0) return;
  textures_.erase(texture);
}

}  // namespace qpk::host
