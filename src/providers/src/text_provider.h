#pragma once

#include <string>
#include <vector>

#include "qpk/preview/ipreview_provider.h"

namespace qpk::providers {

// Text and source-code preview.
// Skeleton scope: BOM/UTF-8/GB18030 detection, line index over the first 8MB,
// visible-line-only rendering, wheel scrolling.
// TODO(provider-text): mmap for >8MB, background chunked line index, syntax
// highlighting, Ctrl+F find, jump-to-end for logs.
class TextProvider final : public preview::IPreviewProvider {
 public:
  TextProvider() = default;
  ~TextProvider() override = default;

  bool CanHandle(const preview::PreviewRequest& request) override;
  void Open(const preview::PreviewRequest& request, preview::IPreviewHost& host) override;
  void Render(ImDrawList* draw_list, const preview::Rect& content) override;
  bool OnInput(const preview::InputEvent& event) override;
  void Suspend() override {}
  void Close() override;
  preview::ContentKind Kind() const override { return preview::ContentKind::Text; }

 private:
  preview::IPreviewHost* host_ = nullptr;
  std::vector<std::string> lines_;
  std::string encoding_ = "UTF-8";
  double scroll_px_ = 0.0;
  bool truncated_ = false;
  uint64_t size_ = 0;
};

}  // namespace qpk::providers
