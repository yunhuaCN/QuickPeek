#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "qpk/preview/ipreview_provider.h"
#include "qpk/providers/text_encoding.h"

namespace qpk::providers {

// Plain text and source-code preview. Files below 8MB are read whole; the
// 8MB–512MB range is mapped and only the first chunk is decoded up front;
// larger files stay in lightweight head-only mode. Rendering only touches the
// visible lines through the draw list.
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

  // Host wiring for search and jump-to-line; kept on the provider so the input
  // pipeline can forward Ctrl+F / Ctrl+G without a provider-specific interface.
  void SetFindQuery(std::wstring query);
  void JumpToLine(int line);

  const std::vector<std::wstring>& Lines() const { return lines_; }

 private:
  preview::IPreviewHost* host_ = nullptr;
  uint32_t seq_ = 0;
  std::vector<std::wstring> lines_;
  TextEncoding encoding_ = TextEncoding::Utf8;
  std::wstring language_;
  double scroll_y_ = 0.0;
  double scroll_x_ = 0.0;
  bool lightweight_ = false;
  uint64_t size_ = 0;

  std::wstring find_query_;
  int match_line_ = -1;
};

}  // namespace qpk::providers
