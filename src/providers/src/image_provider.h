#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "qpk/preview/ipreview_provider.h"

namespace qpk::providers {

struct ImageFrame {
  std::vector<uint8_t> pixels;  // BGRA, top-down
  int width = 0;
  int height = 0;
  uint32_t delay_ms = 100;
};

// WIC-backed image preview. The source handle is wrapped in an in-memory
// IStream adapter; no path string is ever opened. Static first frame, EXIF
// orientation, downscale for very large images, animated GIF/WebP playback,
// wheel zoom and drag pan. ICC correction is skipped when the SDK surface
// does not expose a color-transform entry point.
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
  uint32_t seq_ = 0;
  uint64_t size_ = 0;

  std::vector<ImageFrame> frames_;
  std::size_t frame_index_ = 0;
  int texture_frame_ = -1;
  bool animated_ = false;
  uint64_t next_frame_tick_ = 0;

  ImTextureID texture_ = 0;
  float zoom_ = 1.0f;
  float pan_x_ = 0.0f;
  float pan_y_ = 0.0f;
  bool dragging_ = false;
  float last_mouse_x_ = 0.0f;
  float last_mouse_y_ = 0.0f;
};

}  // namespace qpk::providers
