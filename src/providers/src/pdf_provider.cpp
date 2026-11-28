#include "pdf_provider.h"

#include <windows.h>

#include <algorithm>
#include <cstring>

#include "provider_shared.h"
#include "qpk/common/strings.h"
#include "qpk/providers/factories.h"

#if defined(QPK_HAVE_PDFIUM)
#include "fpdf_doc.h"
#include "fpdf_text.h"
#include "fpdfview.h"
#endif

namespace qpk::providers {
namespace {

constexpr uint64_t kLargeFileThreshold = 300ull * 1024 * 1024;

#if defined(QPK_HAVE_PDFIUM)
// Read callback for FPDF_FILEACCESS. The Host owns the duplicated read-only
// handle; we seek and read through it only, never resolve a path.
int PdfReadBlock(void* file, unsigned long pos, unsigned char* buffer, unsigned long size) {
  HANDLE handle = static_cast<HANDLE>(file);
  LARGE_INTEGER offset{};
  offset.QuadPart = static_cast<LONGLONG>(pos);
  if (SetFilePointer(handle, offset.LowPart, &offset.HighPart, FILE_BEGIN) == INVALID_SET_FILE_POINTER) {
    return 0;
  }
  DWORD read = 0;
  if (!ReadFile(handle, buffer, size, &read, nullptr)) return 0;
  return read == size ? 1 : 0;
}
#endif

}  // namespace

PdfProvider::PdfProvider() = default;
PdfProvider::~PdfProvider() { Close(); }

bool PdfProvider::CanHandle(const preview::PreviewRequest& request) {
  return IEquals(request.extension, L"pdf");
}

void PdfProvider::ResetState() {
  host_ = nullptr;
  seq_ = 0;
  name_.clear();
  extension_.clear();
  size_ = 0;
  mtime_ = 0;
  degraded_ = false;
#if defined(QPK_HAVE_PDFIUM)
  doc_ = nullptr;
  page_ = nullptr;
  pixels_.clear();
  width_ = height_ = 0;
  texture_ = 0;
  page_count_ = 0;
  current_page_ = 0;
  open_failed_ = false;
#endif
}

void PdfProvider::Open(const preview::PreviewRequest& request, preview::IPreviewHost& host) {
  Close();
  host_ = &host;
  seq_ = request.seq;
  name_ = request.display_name;
  extension_ = request.extension;
  size_ = request.size;
  mtime_ = request.mtime;

#if defined(QPK_HAVE_PDFIUM)
  if (size_ > kLargeFileThreshold) {
    host.SetStatus(L"文件较大，仅预览首页", 0.0f);
  }
  OpenPdf(request.file, request.size);
#else
  // Compile-time degradation: the extension is still claimed, but the card
  // makes the missing optional component visible instead of failing silently.
  degraded_ = true;
  host.SetContentSize(640.0f, 480.0f);
  host.SetStatus(L"未启用 PDF 组件", 0.0f);
#endif
}

#if defined(QPK_HAVE_PDFIUM)

void PdfProvider::OpenPdf(HANDLE file, uint64_t file_size) {
  FPDF_InitLibrary();

  FPDF_FILEACCESS access{};
  access.m_FileLen = static_cast<unsigned long>(file_size);
  access.m_GetBlock = &PdfReadBlock;
  access.m_Param = file;

  doc_ = FPDF_LoadCustomDocument(&access, nullptr);
  if (doc_ == nullptr) {
    const unsigned long error = FPDF_GetLastError();
    if (error == FPDF_ERR_PASSWORD) {
      host_->ReportError(ErrorCode::PasswordProtected, L"文档已加密");
    } else {
      host_->ReportError(ErrorCode::CorruptFile, L"PDF 解析失败");
    }
    open_failed_ = true;
    return;
  }

  page_count_ = FPDF_GetPageCount(static_cast<FPDF_DOCUMENT>(doc_));
  if (page_count_ <= 0) {
    host_->ReportError(ErrorCode::CorruptFile, L"PDF 没有可渲染的页面");
    open_failed_ = true;
    return;
  }

  current_page_ = 0;
  RenderCurrentPage();
  host_->SetStatus(std::to_wstring(current_page_ + 1) + L" / " + std::to_wstring(page_count_),
                   1.0f);
  host_->RequestRepaint();
}

void PdfProvider::RenderCurrentPage() {
  if (page_ != nullptr) {
    FPDF_ClosePage(static_cast<FPDF_PAGE>(page_));
    page_ = nullptr;
  }
  ReleaseTexture();

  FPDF_PAGE page = FPDF_LoadPage(static_cast<FPDF_DOCUMENT>(doc_), current_page_);
  if (page == nullptr) {
    open_failed_ = true;
    return;
  }
  page_ = page;

  const float page_width = FPDF_GetPageWidthF(page);
  const float page_height = FPDF_GetPageHeightF(page);
  // Render at 1.5x the 96 DPI baseline; the fit step in Render scales down.
  const double scale = 96.0 * 1.5 / 72.0;
  int width = std::max(1, static_cast<int>(page_width * scale));
  int height = std::max(1, static_cast<int>(page_height * scale));
  width = std::min(width, 4096);
  height = std::min(height, 4096);

  const int stride = width * 4;
  pixels_.resize(static_cast<size_t>(stride) * height);

  FPDF_BITMAP bitmap = FPDFBitmap_CreateEx(width, height, FPDFBitmap_BGRA, pixels_.data(), stride);
  if (bitmap == nullptr) {
    open_failed_ = true;
    return;
  }
  FPDF_RenderPageBitmap(bitmap, page, 0, 0, width, height, 0, FPDF_ANNOT);
  FPDFBitmap_Destroy(bitmap);

  width_ = width;
  height_ = height;
}

std::wstring PdfProvider::ExtractPageText() {
  if (page_ == nullptr) return {};
  FPDF_TEXTPAGE text_page = FPDFText_LoadPage(static_cast<FPDF_PAGE>(page_));
  if (text_page == nullptr) return {};

  const int count = FPDFText_CountChars(text_page);
  if (count <= 0) {
    FPDFText_ClosePage(text_page);
    return {};
  }
  std::wstring out(static_cast<size_t>(count), L'\0');
  const int got = FPDFText_GetBoundedText(text_page, 0, 0, 100000.0f, 100000.0f,
                                           reinterpret_cast<unsigned short*>(out.data()), count);
  FPDFText_ClosePage(text_page);
  if (got > 0) {
    out.resize(static_cast<size_t>(got));
  } else {
    out.clear();
  }
  return out;
}

void PdfProvider::CopyPageTextToClipboard() {
  const std::wstring text = ExtractPageText();
  if (text.empty()) return;
  if (!OpenClipboard(nullptr)) return;
  EmptyClipboard();

  const size_t bytes = (text.size() + 1) * sizeof(wchar_t);
  HGLOBAL global = GlobalAlloc(GMEM_MOVEABLE, bytes);
  if (global != nullptr) {
    void* locked = GlobalLock(global);
    if (locked != nullptr) {
      std::memcpy(locked, text.c_str(), bytes);
      GlobalUnlock(global);
    }
    SetClipboardData(CF_UNICODETEXT, global);
  }
  CloseClipboard();
}

void PdfProvider::ClosePdf() {
  if (page_ != nullptr) {
    FPDF_ClosePage(static_cast<FPDF_PAGE>(page_));
    page_ = nullptr;
  }
  if (doc_ != nullptr) {
    FPDF_CloseDocument(static_cast<FPDF_DOCUMENT>(doc_));
    doc_ = nullptr;
  }
  ReleaseTexture();
  pixels_.clear();
  width_ = height_ = 0;
  page_count_ = 0;
  current_page_ = 0;
  open_failed_ = false;
}

#endif  // QPK_HAVE_PDFIUM

void PdfProvider::ReleaseTexture() {
#if defined(QPK_HAVE_PDFIUM)
  if (texture_ != 0 && host_ != nullptr) host_->DestroyTexture(texture_);
  texture_ = 0;
#endif
}

void PdfProvider::Render(ImDrawList* draw_list, const preview::Rect& content) {
#if defined(QPK_HAVE_PDFIUM)
  if (degraded_ || open_failed_) {
#else
  if (true) {
#endif
    shared::InfoCard card;
    card.name = name_;
    card.extension = extension_;
    card.size = size_;
    card.mtime = mtime_;
#if defined(QPK_HAVE_PDFIUM)
    card.status_line = open_failed_ ? "文件可能已损坏，只能显示基础信息" : "";
#else
    card.status_line = "PDF 预览需要可选组件";
#endif
    card.hint = "暂不支持预览该格式 · 可用默认应用打开";
    shared::DrawInfoCard(draw_list, content, card);
    return;
  }

#if defined(QPK_HAVE_PDFIUM)
  if (pixels_.empty() || width_ <= 0 || height_ <= 0) return;
  if (texture_ == 0) {
    texture_ = host_->CreateTextureFromBgra(pixels_.data(), width_, height_);
    if (texture_ != 0) {
      pixels_.clear();
      pixels_.shrink_to_fit();
    }
  }
  if (texture_ == 0) return;

  const float fit = std::min(content.w / width_, content.h / height_);
  const float draw_w = width_ * fit;
  const float draw_h = height_ * fit;
  const float x = content.x + (content.w - draw_w) * 0.5f;
  const float y = content.y + (content.h - draw_h) * 0.5f;

  draw_list->PushClipRect(ImVec2(content.x, content.y),
                          ImVec2(content.x + content.w, content.y + content.h), true);
  draw_list->AddImage(texture_, ImVec2(x, y), ImVec2(x + draw_w, y + draw_h));
  draw_list->PopClipRect();
#endif
}

bool PdfProvider::OnInput(const preview::InputEvent& event) {
#if defined(QPK_HAVE_PDFIUM)
  if (degraded_ || open_failed_ || page_count_ <= 0) return false;

  int next = current_page_;
  switch (event.key) {
    case ImGuiKey_RightArrow:
    case ImGuiKey_PageDown:
      next = current_page_ + 1;
      break;
    case ImGuiKey_LeftArrow:
    case ImGuiKey_PageUp:
      next = current_page_ - 1;
      break;
    case ImGuiKey_Home:
      next = 0;
      break;
    case ImGuiKey_End:
      next = page_count_ - 1;
      break;
    case ImGuiKey_C:
      CopyPageTextToClipboard();
      return true;
    default:
      return false;
  }

  next = std::clamp(next, 0, page_count_ - 1);
  if (next == current_page_) return true;
  current_page_ = next;
  RenderCurrentPage();
  if (host_ != nullptr) {
    host_->SetStatus(std::to_wstring(current_page_ + 1) + L" / " + std::to_wstring(page_count_),
                     1.0f);
    host_->RequestRepaint();
  }
  return true;
#else
  (void)event;
  return false;
#endif
}

void PdfProvider::Suspend() { ReleaseTexture(); }

void PdfProvider::Close() {
#if defined(QPK_HAVE_PDFIUM)
  ClosePdf();
#endif
  host_ = nullptr;
}

preview::ProviderPtr CreatePdfProvider() { return std::make_unique<PdfProvider>(); }

}  // namespace qpk::providers
