#pragma once

#include <memory>
#include <string>
#include <vector>

#include "qpk/preview/ipreview_provider.h"

namespace qpk::providers {

class TextProvider;

// Inline style applied to one run. Mirrors the md4c span vocabulary; kept as
// plain integers so the tree stays independent of the parser headers.
enum class MdStyle : int { Normal = 0, Em = 1, Strong = 2, Code = 3, Link = 4, Del = 5 };

struct MdRun {
  std::string text;
  MdStyle style = MdStyle::Normal;
};

struct MdNode {
  enum class Kind { Heading, Paragraph, ListItem, CodeBlock, Quote, Hr, TableRow };
  Kind kind = Kind::Paragraph;
  int level = 0;
  bool task_done = false;
  std::vector<MdRun> runs;
  std::vector<std::string> code_lines;
};

// Markdown preview. When md4c is linked the source is parsed into a light block
// tree and laid out with the draw list; otherwise the provider degrades to the
// plain text viewer so the file is still readable.
class MarkdownProvider final : public preview::IPreviewProvider {
 public:
  MarkdownProvider() = default;
  ~MarkdownProvider() override = default;

  bool CanHandle(const preview::PreviewRequest& request) override;
  void Open(const preview::PreviewRequest& request, preview::IPreviewHost& host) override;
  void Render(ImDrawList* draw_list, const preview::Rect& content) override;
  bool OnInput(const preview::InputEvent& event) override;
  void Suspend() override {}
  void Close() override;
  preview::ContentKind Kind() const override { return preview::ContentKind::Text; }

 private:
  std::unique_ptr<TextProvider> fallback_;
  std::vector<MdNode> nodes_;
  preview::IPreviewHost* host_ = nullptr;
  uint32_t seq_ = 0;
  double scroll_y_ = 0.0;
  bool degraded_ = false;

  // Parser-side state, only touched while md4c callbacks run.
  size_t current_index_ = static_cast<size_t>(-1);
  int span_stack_[8] = {};
  int span_depth_ = 0;
  bool in_code_block_ = false;
};

}  // namespace qpk::providers
