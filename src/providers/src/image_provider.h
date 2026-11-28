#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "qpk/preview/ipreview_provider.h"

namespace qpk::providers {

// WIC-backed image preview: JPEG, PNG, GIF, BMP, WebP, TIFF, ICO.
// Skeleton scope: static first frame, fit-to-window, wheel zoom, drag pan.
// TODO(provider-image): EXIF orientation, animated GIF/WebP, 1/8 downscale for
// images above 32MP, tiled 100%+ decoding, ICC profile transform.
class ImageProvider final : public preview::IPreviewProvider {
 public:
  ImageProvider() = default;
  ~ImageProvider() override;

  bool CanHandle(const preview::PreviewRequest& request) override;
  void Open(const preview::PreviewRequest& request, preview::IPreviewHost& host) override;
  void Render(ImDrawList* draw_list, const preview::Rect& content) override;
  bool OnInput(const preview::InputEvent& event) override;
  void Suspend() override;
  void Close() override;
  preview::ContentKind Kind() const override { return preview::ContentKind::Image; }

 private:
  void ReleaseTexture();

  preview::IPreviewHost* host_ = nullptr;
  std::vector<uint8_t> pixels_;
  int width_ = 0;
  int height_ = 0;
  ImTextureID texture_ = nullptr;
  uint32_t seq_ = 0;
  float zoom_ = 1.0f;
  float pan_x_ = 0.0f;
  float pan_y_ = 0.0f;
  bool dragging_ = false;
};

}  // namespace qpk::providers
