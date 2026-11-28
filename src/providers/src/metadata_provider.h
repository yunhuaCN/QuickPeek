#pragma once

#include "qpk/preview/ipreview_provider.h"

namespace qpk::providers {

// Always-last fallback: icon plate, file name, size, modified time and the
// "open with default app" hint. Guarantees no blank window ever appears.
class MetadataProvider final : public preview::IPreviewProvider {
 public:
  MetadataProvider() = default;
  ~MetadataProvider() override = default;

  bool CanHandle(const preview::PreviewRequest& request) override;
  void Open(const preview::PreviewRequest& request, preview::IPreviewHost& host) override;
  void Render(ImDrawList* draw_list, const preview::Rect& content) override;
  bool OnInput(const preview::InputEvent& event) override { return false; }
  void Suspend() override {}
  void Close() override;
  preview::ContentKind Kind() const override { return preview::ContentKind::MetadataOnly; }

 private:
  preview::IPreviewHost* host_ = nullptr;
  std::wstring name_;
  std::wstring extension_;
  uint64_t size_ = 0;
  uint64_t mtime_ = 0;
};

}  // namespace qpk::providers
