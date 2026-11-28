#include "office_provider.h"

#include <windows.h>

#include "provider_shared.h"
#include "qpk/common/strings.h"
#include "qpk/providers/factories.h"

namespace qpk::providers {
namespace {

constexpr const wchar_t* kExtensions[] = {
    L"doc", L"docx", L"xls", L"xlsx", L"ppt", L"pptx", L"odt", L"ods", L"odp",
};

bool Matches(const std::wstring& extension) {
  for (const wchar_t* candidate : kExtensions) {
    if (IEquals(extension, candidate)) return true;
  }
  return false;
}

// ---------------------------------------------------------------------------
// IPreviewHandler integration note (kept compiled out, QPK_HAVE_PREVIEW_HANDLER
// is intentionally undefined):
//
// The shell preview handler model hands the document to a COM object that draws
// into a real window: IPreviewHandler::SetWindow(hwnd, rect, parent) needs an
// actual HWND and client rectangle, and the current IPreviewHost service exposes
// no window handle. Off-screen rendering through DoPreview is not supported by
// the contract, so wiring a handler now would either crash or leave a blank pane.
//
// Future route once the Host exposes an HWND service:
//   1. Implement an IStream over the duplicated handle (read/seek only), the
//      same way the media provider's IMFByteStream adapter wraps the handle.
//   2. CoCreateInstance the handler CLSID for the document type, call
//      IInitializeWithStream::Initialize(stream, STGM_READ).
//   3. IPreviewHandler::SetWindow(hwnd, client_rect, nullptr) then DoPreview();
//      keep the handler alive until Close, then Revoke()/Unload().
//
// External converter processes (e.g. office suite headless conversion) are also
// deferred: spawning a process per preview adds startup latency, a timeout and
// a cleanup path that this milestone does not own.
// ---------------------------------------------------------------------------

}  // namespace

bool OfficeProvider::CanHandle(const preview::PreviewRequest& request) {
  return Matches(request.extension);
}

void OfficeProvider::Open(const preview::PreviewRequest& request, preview::IPreviewHost& host) {
  host_ = &host;
  name_ = request.display_name;
  extension_ = request.extension;
  size_ = request.size;
  mtime_ = request.mtime;
  title_.clear();

  // OOXML title/page counts live inside a deflate-compressed zip member
  // (docProps/core.xml, docProps/app.xml); a zip parser is not part of this
  // milestone, so the card shows container metadata only. Author metadata is
  // deliberately excluded even once parsing lands.
  host.SetContentSize(640.0f, 480.0f);
  host.SetStatus(shared::FormatByteSize(size_), 1.0f);
}

void OfficeProvider::Render(ImDrawList* draw_list, const preview::Rect& content) {
  shared::InfoCard card;
  card.name = name_;
  card.extension = extension_;
  card.size = size_;
  card.mtime = mtime_;
  card.status_line = title_.empty() ? "" : WideToUtf8(title_);
  card.hint = "暂不支持预览该文档 · 可用默认应用打开";
  shared::DrawInfoCard(draw_list, content, card);
}

bool OfficeProvider::OnInput(const preview::InputEvent&) { return false; }

void OfficeProvider::Close() { host_ = nullptr; }

preview::ProviderPtr CreateOfficeProvider() { return std::make_unique<OfficeProvider>(); }

}  // namespace qpk::providers
