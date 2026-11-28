#include "image_provider.h"

#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <cmath>
#include <cstring>
#include <vector>

#include "qpk/common/log.h"
#include "qpk/common/strings.h"

using Microsoft::WRL::ComPtr;

namespace qpk::providers {
namespace {

constexpr const wchar_t* kExtensions[] = {L"jpg",  L"jpeg", L"png",  L"gif", L"bmp",
                                          L"webp", L"tiff", L"tif",  L"ico"};

bool IsImageExtension(const std::wstring& extension) {
  for (const wchar_t* candidate : kExtensions) {
    if (IEquals(extension, candidate)) return true;
  }
  return false;
}

// Reads the whole stream into memory. The handle is positioned by the Host and
// owned by it; we only read.
std::vector<uint8_t> ReadAll(HANDLE file) {
  LARGE_INTEGER size{};
  if (!GetFileSizeEx(file, &size) || size.QuadPart <= 0) return {};
  if (size.QuadPart > 512ll * 1024 * 1024) return {};

  SetFilePointer(file, 0, nullptr, FILE_BEGIN);
  std::vector<uint8_t> data(static_cast<size_t>(size.QuadPart));
  size_t offset = 0;
  while (offset < data.size()) {
    DWORD read = 0;
    const DWORD chunk = static_cast<DWORD>(std::min<size_t>(data.size() - offset, 4u << 20));
    if (!ReadFile(file, data.data() + offset, chunk, &read, nullptr) || read == 0) return {};
    offset += read;
  }
  return data;
}

struct DecodedImage {
  std::vector<uint8_t> pixels;  // BGRA, top-down
  int width = 0;
  int height = 0;
};

bool DecodeWithWic(HANDLE file, DecodedImage& out) {
  std::vector<uint8_t> bytes = ReadAll(file);
  if (bytes.empty()) return false;

  // WIC needs COM on the calling thread; ignore RPC_E_CHANGED_MODE when the
  // thread is already STA.
  CoInitializeEx(nullptr, COINIT_MULTITHREADED);

  ComPtr<IWICImagingFactory> factory;
  if (FAILED(CoCreateInstance(CLSID_WICImagingFactory2, nullptr, CLSCTX_INPROC_SERVER,
                              IID_PPV_ARGS(&factory)))) {
    return false;
  }

  ComPtr<IStream> stream;
  if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &stream))) return false;
  if (FAILED(stream->Write(bytes.data(), static_cast<ULONG>(bytes.size()), nullptr))) return false;
  LARGE_INTEGER zero{};
  stream->Seek(zero, STREAM_SEEK_SET, nullptr);

  ComPtr<IWICBitmapDecoder> decoder;
  if (FAILED(factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnLoad,
                                              &decoder))) {
    return false;
  }

  ComPtr<IWICBitmapFrameDecode> frame;
  if (FAILED(decoder->GetFrame(0, &frame))) return false;

  ComPtr<IWICFormatConverter> converter;
  if (FAILED(factory->CreateFormatConverter(&converter))) return false;
  if (FAILED(converter->Initialize(frame.Get(), GUID_WICPixelFormat32bppBGRA,
                                   WICBitmapDitherTypeNone, nullptr, 0.0,
                                   WICBitmapPaletteTypeCustom))) {
    return false;
  }

  UINT width = 0, height = 0;
  if (FAILED(converter->GetSize(&width, &height)) || width == 0 || height == 0) return false;
  if (static_cast<uint64_t>(width) * height > 268'435'456ull) return false;

  const size_t stride = static_cast<size_t>(width) * 4;
  out.pixels.resize(stride * height);
  if (FAILED(converter->CopyPixels(nullptr, static_cast<UINT>(stride),
                                   static_cast<UINT>(out.pixels.size()), out.pixels.data()))) {
    return false;
  }
  out.width = static_cast<int>(width);
  out.height = static_cast<int>(height);
  return true;
}

}  // namespace

ImageProvider::~ImageProvider() = default;

bool ImageProvider::CanHandle(const preview::PreviewRequest& request) {
  return IsImageExtension(request.extension);
}

void ImageProvider::Open(const preview::PreviewRequest& request, preview::IPreviewHost& host) {
  Close();
  host_ = &host;
  seq_ = request.seq;
  zoom_ = 1.0f;
  pan_x_ = pan_y_ = 0.0f;

  DecodedImage decoded;
  // NOTE(skeleton): decoding currently happens on the caller thread. The async
  // pipeline (IO thread + cancellation + sequence checks) lands with the host
  // integration milestone; see docs/adr/0002-provider-roadmap.md.
  if (!DecodeWithWic(request.file, decoded)) {
    host.ReportError(ErrorCode::CorruptFile, L"WIC 解码失败");
    return;
  }
  if (request.seq != seq_) return;  // stale

  pixels_ = std::move(decoded.pixels);
  width_ = decoded.width;
  height_ = decoded.height;
  host.SetStatus(std::to_wstring(width_) + L" × " + std::to_wstring(height_), 1.0f);
  host.RequestRepaint();
}

void ImageProvider::Render(ImDrawList* draw_list, const preview::Rect& content) {
  if (host_ == nullptr) return;
  if (!pixels_.empty() && texture_ == nullptr) {
    texture_ = host_->CreateTextureFromBgra(pixels_.data(), width_, height_);
    // Pixels can be released once the texture owns GPU memory.
    if (texture_ != nullptr) pixels_.clear(), pixels_.shrink_to_fit();
  }
  if (texture_ == nullptr || width_ <= 0 || height_ <= 0) return;

  const float fit = std::min(content.w / width_, content.h / height_);
  const float scale = fit * zoom_;
  const float draw_w = width_ * scale;
  const float draw_h = height_ * scale;
  const float x = content.x + (content.w - draw_w) * 0.5f + pan_x_;
  const float y = content.y + (content.h - draw_h) * 0.5f + pan_y_;

  draw_list->PushClipRect(ImVec2(content.x, content.y),
                          ImVec2(content.x + content.w, content.y + content.h), true);
  draw_list->AddImage(texture_, ImVec2(x, y), ImVec2(x + draw_w, y + draw_h));
  draw_list->PopClipRect();
}

bool ImageProvider::OnInput(const preview::InputEvent& event) {
  if (event.type == preview::InputEvent::Type::MouseWheel) {
    const float previous = zoom_;
    zoom_ = std::clamp(zoom_ * (event.wheel > 0 ? 1.1f : 0.9f), 0.1f, 8.0f);
    if (std::abs(zoom_ - previous) > 0.001f && host_ != nullptr) host_->RequestRepaint();
    return true;
  }
  if (event.type == preview::InputEvent::Type::MouseButton) {
    dragging_ = event.down;
    return true;
  }
  if (event.type == preview::InputEvent::Type::MouseMove && dragging_) {
    pan_x_ += event.x;
    pan_y_ += event.y;
    if (host_ != nullptr) host_->RequestRepaint();
    return true;
  }
  return false;
}

void ImageProvider::ReleaseTexture() {
  if (texture_ != nullptr && host_ != nullptr) host_->DestroyTexture(texture_);
  texture_ = nullptr;
}

void ImageProvider::Suspend() { ReleaseTexture(); }

void ImageProvider::Close() {
  ReleaseTexture();
  host_ = nullptr;
  pixels_.clear();
  width_ = height_ = 0;
}

}  // namespace qpk::providers
