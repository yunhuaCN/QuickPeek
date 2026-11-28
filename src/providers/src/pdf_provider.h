#pragma once

#include <string>
#include <vector>

#include "qpk/preview/ipreview_provider.h"

namespace qpk::providers {

// PDF preview. PDFium is an optional dependency: when QPK_HAVE_PDFIUM is not
// defined the provider still claims `.pdf` and renders a visible metadata
// card instead of crashing or going blank.
class PdfProvider final : public preview::IPreviewProvider {
 public:
  PdfProvider();
  ~PdfProvider() override;

  bool CanHandle(const preview::PreviewRequest& request) override;
  void Open(const preview::PreviewRequest& request, preview::IPreviewHost& host) override;
  void Render(ImDrawList* draw_list, const preview::Rect& content) override;
  bool OnInput(const preview::InputEvent& event) override;
  void Suspend() override;
  void Close() override;
  preview::ContentKind Kind() const override { return preview::ContentKind::Pdf; }

 private:
  void ReleaseTexture();
  void ResetState();

  preview::IPreviewHost* host_ = nullptr;
  uint32_t seq_ = 0;
  std::wstring name_;
  std::wstring extension_;
  uint64_t size_ = 0;
  uint64_t mtime_ = 0;
  bool degraded_ = false;

#if defined(QPK_HAVE_PDFIUM)
  void OpenPdf(HANDLE file, uint64_t file_size);
  void RenderCurrentPage();
  void ClosePdf();
  std::wstring ExtractPageText();
  void CopyPageTextToClipboard();

  void* doc_ = nullptr;          // FPDF_DOCUMENT
  void* page_ = nullptr;       // FPDF_PAGE
  std::vector<uint8_t> pixels_;  // BGRA, top-down
  int width_ = 0;
  int height_ = 0;
  ImTextureID texture_ = 0;
  int page_count_ = 0;
  int current_page_ = 0;
  bool open_failed_ = false;
#endif
};

}  // namespace qpk::providers
