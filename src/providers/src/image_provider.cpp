#include "image_provider.h"

#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

#include "qpk/common/error_code.h"
#include "qpk/common/strings.h"
#include "detail/file_handle_stream.h"

using Microsoft::WRL::ComPtr;

namespace qpk::providers {
namespace {

constexpr const wchar_t* kExtensions[] = {
    L"png", L"jpg", L"jpeg", L"gif", L"bmp", L"ico",  L"tif",
    L"tiff", L"webp", L"heic", L"heif", L"avif",
};

bool IsImageExtension(const std::wstring& extension) {
  for (const wchar_t* candidate : kExtensions) {
    if (IEquals(extension, candidate)) return true;
  }
  return false;
}

std::wstring FormatSize(uint64_t bytes) {
  wchar_t buffer[64]{};
  if (bytes < 1024) {
    swprintf_s(buffer, L"%llu B", static_cast<unsigned long long>(bytes));
  } else if (bytes < 1024ull * 1024) {
    swprintf_s(buffer, L"%.1f KB", static_cast<double>(bytes) / 1024.0);
  } else if (bytes < 1024ull * 1024 * 1024) {
    swprintf_s(buffer, L"%.1f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
  } else {
    swprintf_s(buffer, L"%.2f GB", static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0));
  }
  return buffer;
}

WICBitmapTransformOptions OrientationTransform(int orientation) {
  switch (orientation) {
    case 3:
      return WICBitmapTransformRotate180;
    case 6:
      return WICBitmapTransformRotate90;
    case 8:
      return WICBitmapTransformRotate270;
    default:
      return WICBitmapTransformRotate0;
  }
}

int ReadOrientation(const ComPtr<IWICBitmapFrameDecode>& frame) {
  ComPtr<IWICMetadataQueryReader> reader;
  if (FAILED(frame->GetMetadataQueryReader(&reader))) return 1;

  PROPVARIANT var{};
  if (FAILED(reader->GetMetadataByName(L"/app1/ifd/{ushort=274}", &var))) return 1;
  int orientation = 1;
  if (var.vt == VT_UI2) orientation = var.uiVal;
  PropVariantClear(&var);
  return orientation;
}

UINT ReadDelayCentiseconds(const ComPtr<IWICBitmapFrameDecode>& frame) {
  ComPtr<IWICMetadataQueryReader> reader;
  if (FAILED(frame->GetMetadataQueryReader(&reader))) return 0;
  PROPVARIANT var{};
  if (FAILED(reader->GetMetadataByName(L"/grctlext/Delay", &var))) return 0;
  UINT delay = 0;
  if (var.vt == VT_UI2) delay = var.uiVal;
  PropVariantClear(&var);
  return delay;
}

// Decodes one frame to BGRA. Orientation and ICC correction are applied when
// available; either failure leaves the raw frame in place instead of aborting.
bool DecodeFrame(const ComPtr<IWICImagingFactory>& factory,
                 const ComPtr<IWICBitmapDecoder>& decoder, UINT index,
                 ImageFrame& out) {
  ComPtr<IWICBitmapFrameDecode> frame;
  if (FAILED(decoder->GetFrame(index, &frame))) return false;

  ComPtr<IWICBitmapSource> source = frame;

  const int orientation = ReadOrientation(frame);
  if (orientation != 1) {
    ComPtr<IWICBitmapFlipRotator> rotator;
    if (SUCCEEDED(factory->CreateBitmapFlipRotator(&rotator)) &&
        SUCCEEDED(rotator->Initialize(frame.Get(), OrientationTransform(orientation)))) {
      source = rotator;
    }
  }

  // ICC profile correction is intentionally left out: the available factory
  // surface does not expose a color-transform entry point in this SDK, and a
  // missing profile must never abort the decode.

  UINT width = 0;
  UINT height = 0;
  if (FAILED(source->GetSize(&width, &height)) || width == 0 || height == 0) {
    return false;
  }

  constexpr uint64_t kMaxPixels = 32ull * 1024 * 1024;
  constexpr UINT kMaxDimension = 4096;
  const uint64_t pixels = static_cast<uint64_t>(width) * height;
  double scale = 1.0;
  if (pixels > kMaxPixels) scale = std::sqrt(static_cast<double>(kMaxPixels) / pixels);
  if (width > kMaxDimension || height > kMaxDimension) {
    scale = std::min(scale, static_cast<double>(kMaxDimension) / std::max(width, height));
  }

  if (scale < 1.0) {
    ComPtr<IWICBitmapScaler> scaler;
    const UINT scaled_w = std::max<UINT>(1, static_cast<UINT>(width * scale));
    const UINT scaled_h = std::max<UINT>(1, static_cast<UINT>(height * scale));
    if (SUCCEEDED(factory->CreateBitmapScaler(&scaler)) &&
        SUCCEEDED(scaler->Initialize(source.Get(), scaled_w, scaled_h,
                                     WICBitmapInterpolationModeFant))) {
      source = scaler;
      if (FAILED(source->GetSize(&width, &height))) return false;
    }
  }

  ComPtr<IWICFormatConverter> converter;
  if (FAILED(factory->CreateFormatConverter(&converter))) return false;
  if (FAILED(converter->Initialize(source.Get(), GUID_WICPixelFormat32bppBGRA,
                                   WICBitmapDitherTypeNone, nullptr, 0.0,
                                   WICBitmapPaletteTypeCustom))) {
    return false;
  }

  if (FAILED(converter->GetSize(&width, &height)) || width == 0 || height == 0) {
    return false;
  }
  if (static_cast<uint64_t>(width) * height > kMaxDimension * kMaxDimension) {
    return false;
  }

  const size_t stride = static_cast<size_t>(width) * 4;
  out.pixels.resize(stride * height);
  if (FAILED(converter->CopyPixels(nullptr, static_cast<UINT>(stride),
                                   static_cast<UINT>(out.pixels.size()),
                                   out.pixels.data()))) {
    out.pixels.clear();
    return false;
  }
  out.width = static_cast<int>(width);
  out.height = static_cast<int>(height);

  const UINT delay_cs = ReadDelayCentiseconds(frame);
  out.delay_ms = delay_cs == 0 ? 100u : std::clamp(delay_cs * 10u, 33u, 1000u);
  return true;
}

}  // namespace

ImageProvider::~ImageProvider() = default;

bool ImageProvider::CanHandle(const preview::PreviewRequest& request) {
  return request.size > 0 && IsImageExtension(request.extension);
}

void ImageProvider::Open(const preview::PreviewRequest& request,
                         preview::IPreviewHost& host) {
  Close();
  host_ = &host;
  seq_ = request.seq;
  size_ = request.size;
  zoom_ = 1.0f;
  pan_x_ = pan_y_ = 0.0f;

  if (request.file == nullptr) {
    host.ReportError(qpk::ErrorCode::CorruptFile, L"缺少文件句柄");
    return;
  }

  const HRESULT com_init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);

  ComPtr<IWICImagingFactory> factory;
  if (FAILED(CoCreateInstance(CLSID_WICImagingFactory2, nullptr, CLSCTX_INPROC_SERVER,
                             IID_PPV_ARGS(&factory)))) {
    if (SUCCEEDED(com_init)) CoUninitialize();
    host.ReportError(qpk::ErrorCode::Unknown, L"图像解码器不可用");
    return;
  }

  ComPtr<IStream> stream;
  stream.Attach(new FileHandleStream(request.file, false));

  ComPtr<IWICBitmapDecoder> decoder;
  if (FAILED(factory->CreateDecoderFromStream(stream.Get(), nullptr,
                                               WICDecodeMetadataCacheOnLoad, &decoder))) {
    if (SUCCEEDED(com_init)) CoUninitialize();
    host.ReportError(qpk::ErrorCode::CorruptFile, L"WIC 解码失败");
    return;
  }

  UINT frame_count = 0;
  decoder->GetFrameCount(&frame_count);
  animated_ = frame_count > 1;
  const UINT frame_limit = animated_ ? 32u : 1u;

  for (UINT i = 0; i < std::min(frame_count, frame_limit); ++i) {
    ImageFrame frame;
    if (DecodeFrame(factory, decoder, i, frame)) {
      frames_.push_back(std::move(frame));
    } else if (frames_.empty()) {
      break;
    }
  }

  if (SUCCEEDED(com_init)) CoUninitialize();

  if (frames_.empty()) {
    host.ReportError(qpk::ErrorCode::CorruptFile, L"图像无法解码");
    return;
  }
  if (request.seq != seq_) return;

  const ImageFrame& first = frames_.front();
  host.SetStatus(std::to_wstring(first.width) + L" × " + std::to_wstring(first.height) +
                     L" · " + FormatSize(size_),
                 1.0f);
  if (animated_) next_frame_tick_ = GetTickCount64() + frames_.front().delay_ms;
  host.RequestRepaint();
}

void ImageProvider::Render(ImDrawList* draw_list, const preview::Rect& content) {
  if (host_ == nullptr || frames_.empty()) return;

  if (animated_) {
    const uint64_t now = GetTickCount64();
    if (now >= next_frame_tick_ && frames_.size() > 1) {
      frame_index_ = (frame_index_ + 1) % frames_.size();
      next_frame_tick_ = now + frames_[frame_index_].delay_ms;
      host_->RequestRepaint();
    }
  }

  const ImageFrame& frame = frames_[frame_index_];
  if (texture_ == 0 || texture_frame_ != static_cast<int>(frame_index_)) {
    ReleaseTexture();
    texture_ = host_->CreateTextureFromBgra(frame.pixels.data(), frame.width, frame.height);
    texture_frame_ = static_cast<int>(frame_index_);
  }
  if (texture_ == 0 || frame.width <= 0 || frame.height <= 0) return;

  const float fit = std::min(content.w / static_cast<float>(frame.width),
                             content.h / static_cast<float>(frame.height));
  const float scale = fit * zoom_;
  const float draw_w = static_cast<float>(frame.width) * scale;
  const float draw_h = static_cast<float>(frame.height) * scale;
  const float x = content.x + (content.w - draw_w) * 0.5f + pan_x_;
  const float y = content.y + (content.h - draw_h) * 0.5f + pan_y_;

  draw_list->PushClipRect(ImVec2(content.x, content.y),
                          ImVec2(content.x + content.w, content.y + content.h), true);
  draw_list->AddImage(texture_, ImVec2(x, y), ImVec2(x + draw_w, y + draw_h));
  draw_list->PopClipRect();
}

bool ImageProvider::OnInput(const preview::InputEvent& event) {
  if (host_ == nullptr) return false;

  if (event.type == preview::InputEvent::Type::MouseWheel) {
    const float previous = zoom_;
    zoom_ = std::clamp(zoom_ * (event.wheel > 0 ? 1.1f : 0.9f), 0.1f, 8.0f);
    if (std::abs(zoom_ - previous) > 0.001f) host_->RequestRepaint();
    return true;
  }
  if (event.type == preview::InputEvent::Type::MouseButton) {
    dragging_ = event.down;
    last_mouse_x_ = event.x;
    last_mouse_y_ = event.y;
    return true;
  }
  if (event.type == preview::InputEvent::Type::MouseMove && dragging_) {
    pan_x_ += event.x - last_mouse_x_;
    pan_y_ += event.y - last_mouse_y_;
    last_mouse_x_ = event.x;
    last_mouse_y_ = event.y;
    host_->RequestRepaint();
    return true;
  }
  if (event.type == preview::InputEvent::Type::KeyDown && event.key == 48) {
    zoom_ = 1.0f;
    pan_x_ = pan_y_ = 0.0f;
    host_->RequestRepaint();
    return true;
  }
  return false;
}

void ImageProvider::ReleaseTexture() {
  if (texture_ != 0 && host_ != nullptr) host_->DestroyTexture(texture_);
  texture_ = 0;
  texture_frame_ = -1;
}

void ImageProvider::Suspend() { ReleaseTexture(); }

void ImageProvider::Close() {
  ReleaseTexture();
  host_ = nullptr;
  frames_.clear();
  frame_index_ = 0;
  animated_ = false;
  size_ = 0;
}

preview::ProviderPtr CreateImageProvider() {
  return std::make_unique<ImageProvider>();
}

}  // namespace qpk::providers
