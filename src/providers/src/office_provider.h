#pragma once

#include <string>

#include "qpk/preview/ipreview_provider.h"

namespace qpk::providers {

// Office / ODF documents. This milestone renders a metadata card: name,
// extension, size, modified time and (when a title can be read without a zip
// parser) the document title. Author metadata is intentionally never shown.
//
// Shell IPreviewHandler integration is compiled out: that API requires a real
// host HWND and client rectangle, which the provider host service does not
// expose yet. See the note in office_provider.cpp for the future route.
class OfficeProvider final : public preview::IPreviewProvider {
 public:
  OfficeProvider() = default;
  ~OfficeProvider() override = default;

  bool CanHandle(const preview::PreviewRequest& request) override;
  void Open(const preview::PreviewRequest& request, preview::IPreviewHost& host) override;
  void Render(ImDrawList* draw_list, const preview::Rect& content) override;
  bool OnInput(const preview::InputEvent& event) override;
  void Suspend() override {}
  void Close() override;
  preview::ContentKind Kind() const override { return preview::ContentKind::Office; }

 private:
  preview::IPreviewHost* host_ = nullptr;
  std::wstring name_;
  std::wstring extension_;
  uint64_t size_ = 0;
  uint64_t mtime_ = 0;
  std::wstring title_;
};

}  // namespace qpk::providers
