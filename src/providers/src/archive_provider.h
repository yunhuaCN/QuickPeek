#pragma once

#include <string>
#include <vector>

#include "qpk/preview/ipreview_provider.h"

namespace qpk::providers {

// Archive preview (zip / rar / 7z / tar / common compressed tarballs / cab).
// libarchive is optional: without QPK_HAVE_LIBARCHIVE the provider still claims
// the archive extension and shows a metadata card instead of failing.
class ArchiveProvider final : public preview::IPreviewProvider {
 public:
  ArchiveProvider();
  ~ArchiveProvider() override;

  bool CanHandle(const preview::PreviewRequest& request) override;
  void Open(const preview::PreviewRequest& request, preview::IPreviewHost& host) override;
  void Render(ImDrawList* draw_list, const preview::Rect& content) override;
  bool OnInput(const preview::InputEvent& event) override;
  void Suspend() override {}
  void Close() override;
  preview::ContentKind Kind() const override { return preview::ContentKind::Archive; }

 private:
  struct Entry {
    std::string name;
    uint64_t uncompressed_size = 0;
    bool is_directory = false;
    int depth = 0;
  };

  void OpenArchive(HANDLE file);
  void CloseArchive();

  preview::IPreviewHost* host_ = nullptr;
  uint32_t seq_ = 0;
  std::wstring name_;
  std::wstring extension_;
  uint64_t size_ = 0;
  uint64_t mtime_ = 0;
  bool degraded_ = false;

  std::vector<Entry> entries_;
  uint64_t accepted_entries_ = 0;
  uint64_t accepted_bytes_ = 0;

#if defined(QPK_HAVE_LIBARCHIVE)
  void* archive_ = nullptr;        // struct archive*
  void* read_context_ = nullptr;  // ArchiveReadContext*
#endif
};

}  // namespace qpk::providers
