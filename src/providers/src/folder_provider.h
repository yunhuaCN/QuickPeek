#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "qpk/preview/ipreview_provider.h"

namespace qpk::providers {

struct FolderEntry {
  std::wstring name;
  uint64_t size = 0;
  uint64_t mtime = 0;
  bool is_directory = false;
};

// Directory summary: first batch of entries plus running count and total size.
// Enumeration runs off the duplicated handle; no path is opened.
class FolderProvider final : public preview::IPreviewProvider {
 public:
  FolderProvider() = default;
  ~FolderProvider() override = default;

  bool CanHandle(const preview::PreviewRequest& request) override;
  void Open(const preview::PreviewRequest& request, preview::IPreviewHost& host) override;
  void Render(ImDrawList* draw_list, const preview::Rect& content) override;
  bool OnInput(const preview::InputEvent& event) override;
  void Suspend() override {}
  void Close() override;
  preview::ContentKind Kind() const override { return preview::ContentKind::Folder; }

 private:
  preview::IPreviewHost* host_ = nullptr;
  uint32_t seq_ = 0;
  std::vector<FolderEntry> entries_;
  uint64_t total_count_ = 0;
  uint64_t total_size_ = 0;
  bool truncated_ = false;
  double scroll_y_ = 0.0;
};

}  // namespace qpk::providers
