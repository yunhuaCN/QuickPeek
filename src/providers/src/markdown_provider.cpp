#include "markdown_provider.h"

#include <windows.h>

#include <algorithm>
#include <functional>

#include "qpk/common/error_code.h"
#include "qpk/common/strings.h"
#include "text_provider.h"
#include "qpk/providers/text_encoding.h"

#if defined(QPK_HAVE_MD4C)
#include <md4c.h>
#endif

namespace qpk::providers {
namespace {

constexpr const wchar_t* kExtensions[] = {L"md", L"markdown", L"mdown", L"mkd", L"mdwn"};

std::string ReadWhole(HANDLE file, uint64_t size) {
  std::string out;
  if (file == nullptr || size == 0) return out;
  const DWORD budget = static_cast<DWORD>(std::min<uint64_t>(size, 8ull * 1024 * 1024));
  out.resize(budget);
  SetFilePointerEx(file, {}, nullptr, FILE_BEGIN);
  DWORD done = 0;
  if (!ReadFile(file, out.data(), budget, &done, nullptr)) return {};
  out.resize(done);
  return out;
}

ImU32 StyleColor(MdStyle style) {
  switch (style) {
    case MdStyle::Em:
      return IM_COL32(210, 214, 224, 255);
    case MdStyle::Strong:
      return IM_COL32(245, 247, 252, 255);
    case MdStyle::Code:
      return IM_COL32(206, 145, 120, 255);
    case MdStyle::Link:
      return IM_COL32(86, 156, 214, 255);
    case MdStyle::Del:
      return IM_COL32(140, 144, 156, 255);
    default:
      return IM_COL32(230, 232, 236, 255);
  }
}

#if defined(QPK_HAVE_MD4C)

MdStyle SpanStyle(MD_SPANTYPE type) {
  switch (type) {
    case MD_SPAN_EM:
      return MdStyle::Em;
    case MD_SPAN_STRONG:
      return MdStyle::Strong;
    case MD_SPAN_CODE:
      return MdStyle::Code;
    case MD_SPAN_A:
      return MdStyle::Link;
    case MD_SPAN_DEL:
      return MdStyle::Del;
    default:
      return MdStyle::Normal;
  }
}

struct ParseCtx {
  std::function<int(MD_BLOCKTYPE, void*)> enter_block;
  std::function<int(MD_BLOCKTYPE, void*)> leave_block;
  std::function<int(MD_SPANTYPE, void*)> enter_span;
  std::function<int(MD_SPANTYPE, void*)> leave_span;
  std::function<int(MD_TEXTTYPE, const MD_CHAR*, MD_SIZE)> text;
};

int TrEnterBlock(MD_BLOCKTYPE type, void* detail, void* userdata) {
  return static_cast<ParseCtx*>(userdata)->enter_block(type, detail);
}
int TrLeaveBlock(MD_BLOCKTYPE type, void* detail, void* userdata) {
  return static_cast<ParseCtx*>(userdata)->leave_block(type, detail);
}
int TrEnterSpan(MD_SPANTYPE type, void* detail, void* userdata) {
  return static_cast<ParseCtx*>(userdata)->enter_span(type, detail);
}
int TrLeaveSpan(MD_SPANTYPE type, void* detail, void* userdata) {
  return static_cast<ParseCtx*>(userdata)->leave_span(type, detail);
}
int TrText(MD_TEXTTYPE type, const MD_CHAR* text, MD_SIZE size, void* userdata) {
  return static_cast<ParseCtx*>(userdata)->text(type, text, size);
}

#endif  // QPK_HAVE_MD4C

}  // namespace

bool MarkdownProvider::CanHandle(const preview::PreviewRequest& request) {
  for (const wchar_t* candidate : kExtensions) {
    if (IEquals(request.extension, candidate)) return true;
  }
  return false;
}

void MarkdownProvider::Open(const preview::PreviewRequest& request,
                             preview::IPreviewHost& host) {
  Close();
  host_ = &host;
  seq_ = request.seq;
  scroll_y_ = 0.0;

  if (request.file == nullptr) {
    host.ReportError(qpk::ErrorCode::CorruptFile, L"缺少文件句柄");
    return;
  }

  const std::string bytes = ReadWhole(request.file, request.size);
  if (bytes.empty()) {
    host.ReportError(qpk::ErrorCode::CorruptFile, L"空文件");
    return;
  }

#if defined(QPK_HAVE_MD4C)
  const size_t probe_len = std::min(bytes.size(), static_cast<size_t>(64 * 1024));
  const EncodingProbe probe = DetectEncoding(bytes.substr(0, probe_len));
  std::string utf8;
  if (probe.encoding == TextEncoding::Utf8 || probe.encoding == TextEncoding::Utf8Bom) {
    utf8 = bytes;
    if (probe.encoding == TextEncoding::Utf8Bom && utf8.size() >= 3) utf8.erase(0, 3);
  } else {
    utf8 = qpk::WideToUtf8(DecodeToWide(bytes, probe.encoding));
  }

  nodes_.clear();
  current_index_ = static_cast<size_t>(-1);
  span_depth_ = 0;
  in_code_block_ = false;

  auto new_node = [&](MdNode::Kind kind, int level) -> MdNode& {
    nodes_.push_back(MdNode{});
    current_index_ = nodes_.size() - 1;
    MdNode& node = nodes_.back();
    node.kind = kind;
    node.level = level;
    return node;
  };

  ParseCtx ctx;
  ctx.enter_block = [&](MD_BLOCKTYPE type, void* detail) -> int {
    switch (type) {
      case MD_BLOCK_H: {
        const auto* h = static_cast<MD_BLOCK_H_DETAIL*>(detail);
        new_node(MdNode::Kind::Heading, static_cast<int>(h->level));
        break;
      }
      case MD_BLOCK_P:
        new_node(MdNode::Kind::Paragraph, 0);
        break;
      case MD_BLOCK_LI: {
        MdNode& node = new_node(MdNode::Kind::ListItem, 0);
        const auto* li = static_cast<MD_BLOCK_LI_DETAIL*>(detail);
        node.task_done = li != nullptr && li->is_task &&
                         (li->task_mark == L'x' || li->task_mark == L'X');
        break;
      }
      case MD_BLOCK_CODE:
        new_node(MdNode::Kind::CodeBlock, 0);
        in_code_block_ = true;
        break;
      case MD_BLOCK_QUOTE:
        new_node(MdNode::Kind::Quote, 0);
        break;
      case MD_BLOCK_HR:
        new_node(MdNode::Kind::Hr, 0);
        break;
      case MD_BLOCK_TR:
        new_node(MdNode::Kind::TableRow, 0);
        break;
      case MD_BLOCK_TH:
      case MD_BLOCK_TD:
        if (current_index_ != static_cast<size_t>(-1) &&
            !nodes_[current_index_].runs.empty()) {
          nodes_[current_index_].runs.push_back(MdRun{"  |  ", MdStyle::Normal});
        }
        break;
      default:
        break;
    }
    return 0;
  };

  ctx.leave_block = [&](MD_BLOCKTYPE type, void* /*detail*/) -> int {
    if (type == MD_BLOCK_CODE && current_index_ != static_cast<size_t>(-1)) {
      MdNode& node = nodes_[current_index_];
      if (!node.runs.empty()) {
        const std::string raw = node.runs.front().text;
        size_t start = 0;
        while (start < raw.size()) {
          size_t end = raw.find('\n', start);
          if (end == std::string::npos) end = raw.size();
          node.code_lines.push_back(raw.substr(start, end - start));
          start = end + 1;
        }
        node.runs.clear();
      }
      in_code_block_ = false;
    }
    return 0;
  };

  ctx.enter_span = [&](MD_SPANTYPE type, void* /*detail*/) -> int {
    if (span_depth_ < static_cast<int>(std::size(span_stack_))) {
      span_stack_[span_depth_++] = static_cast<int>(SpanStyle(type));
    }
    return 0;
  };

  ctx.leave_span = [&](MD_SPANTYPE /*type*/, void* /*detail*/) -> int {
    if (span_depth_ > 0) --span_depth_;
    return 0;
  };

  ctx.text = [&](MD_TEXTTYPE type, const MD_CHAR* text, MD_SIZE size) -> int {
    if (current_index_ == static_cast<size_t>(-1)) return 0;
    MdNode& node = nodes_[current_index_];
    MdStyle style = span_depth_ > 0
                        ? static_cast<MdStyle>(span_stack_[span_depth_ - 1])
                        : MdStyle::Normal;
    if (type == MD_TEXT_CODE) style = MdStyle::Code;

    std::string chunk(text, size);
    if (type == MD_TEXT_SOFTBR || type == MD_TEXT_BR) chunk = " ";
    if (node.runs.empty() || node.runs.back().style != style) {
      node.runs.push_back(MdRun{chunk, style});
    } else {
      node.runs.back().text += chunk;
    }
    return 0;
  };

  MD_PARSER parser{};
  parser.abi_version = 0;
  parser.flags = MD_FLAG_TABLES | MD_FLAG_STRIKETHROUGH | MD_FLAG_TASKLISTS;
  parser.enter_block = &TrEnterBlock;
  parser.leave_block = &TrLeaveBlock;
  parser.enter_span = &TrEnterSpan;
  parser.leave_span = &TrLeaveSpan;
  parser.text = &TrText;
  parser.debug_log = nullptr;
  parser.syntax = nullptr;

  md_parse(utf8.data(), static_cast<MD_SIZE>(utf8.size()), &parser, &ctx);
#endif

  if (nodes_.empty()) {
    degraded_ = true;
    fallback_ = std::make_unique<TextProvider>();
    fallback_->Open(request, host);
    return;
  }

  host.SetStatus(std::to_wstring(nodes_.size()) + L" 个段落", 1.0f);
  host.RequestRepaint();
}

void MarkdownProvider::Render(ImDrawList* draw_list, const preview::Rect& content) {
  if (degraded_ && fallback_) {
    fallback_->Render(draw_list, content);
    return;
  }
  if (host_ == nullptr || nodes_.empty()) return;

  ImFont* font = ImGui::GetFont();
  constexpr float kPad = 16.0f;
  float y = content.y - static_cast<float>(scroll_y_);

  draw_list->PushClipRect(ImVec2(content.x, content.y),
                          ImVec2(content.x + content.w, content.y + content.h), true);

  for (const MdNode& node : nodes_) {
    float line_h = 20.0f;
    float x = content.x + kPad;
    float size = 14.0f;

    switch (node.kind) {
      case MdNode::Kind::Heading: {
        size = std::clamp(24.0f - static_cast<float>(node.level) * 2.0f, 13.0f, 24.0f);
        line_h = size + 12.0f;
        break;
      }
      case MdNode::Kind::ListItem:
        x = content.x + kPad + 20.0f;
        draw_list->AddText(font, size, ImVec2(content.x + kPad, y),
                           IM_COL32(150, 154, 166, 255),
                           node.task_done ? "[x]" : "•");
        break;
      case MdNode::Kind::Quote:
        x = content.x + kPad + 16.0f;
        draw_list->AddRectFilled(ImVec2(content.x + kPad, y),
                                 ImVec2(content.x + kPad + 3.0f, y + line_h),
                                 IM_COL32(90, 120, 170, 180));
        break;
      case MdNode::Kind::CodeBlock: {
        size = 13.0f;
        for (const std::string& line : node.code_lines) {
          draw_list->AddRectFilled(ImVec2(content.x + kPad, y),
                                   ImVec2(content.x + content.w - kPad, y + 18.0f),
                                   IM_COL32(30, 32, 40, 180));
          draw_list->AddText(font, size, ImVec2(x, y + 2.0f),
                             IM_COL32(206, 145, 120, 255), line.c_str());
          y += 18.0f;
        }
        continue;
      }
      case MdNode::Kind::Hr:
        draw_list->AddLine(ImVec2(content.x + kPad, y + 8.0f),
                           ImVec2(content.x + content.w - kPad, y + 8.0f),
                           IM_COL32(90, 94, 106, 200), 1.0f);
        y += 16.0f;
        continue;
      default:
        break;
    }

    float cursor = x;
    for (const MdRun& run : node.runs) {
      const ImU32 color = node.kind == MdNode::Kind::Quote
                              ? IM_COL32(170, 174, 186, 255)
                              : StyleColor(run.style);
      draw_list->AddText(font, size, ImVec2(cursor, y), color, run.text.c_str());
      cursor += font->CalcTextSizeA(size, FLT_MAX, 0.0f, run.text.c_str()).x;
    }
    y += line_h;
  }

  draw_list->PopClipRect();
}

bool MarkdownProvider::OnInput(const preview::InputEvent& event) {
  if (degraded_ && fallback_) return fallback_->OnInput(event);
  if (host_ == nullptr) return false;

  if (event.type == preview::InputEvent::Type::MouseWheel) {
    scroll_y_ -= static_cast<double>(event.wheel) * 20.0 * 3.0;
    scroll_y_ = std::max(0.0, scroll_y_);
    host_->RequestRepaint();
    return true;
  }
  return false;
}

void MarkdownProvider::Close() {
  nodes_.clear();
  fallback_.reset();
  host_ = nullptr;
  degraded_ = false;
  scroll_y_ = 0.0;
}

preview::ProviderPtr CreateMarkdownProvider() {
  return std::make_unique<MarkdownProvider>();
}

}  // namespace qpk::providers
