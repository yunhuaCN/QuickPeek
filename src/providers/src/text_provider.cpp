#include "text_provider.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cwctype>
#include <limits>
#include <string>

#include "qpk/common/error_code.h"
#include "qpk/common/strings.h"
#include "detail/syntax.h"

namespace qpk::providers {
namespace {

constexpr uint64_t kFullReadLimit = 8ull * 1024 * 1024;
constexpr uint64_t kMemoryMapLimit = 512ull * 1024 * 1024;
constexpr size_t kChunkBytes = 2ull * 1024 * 1024;
constexpr size_t kProbeBytes = 64ull * 1024;
constexpr float kLineHeight = 19.0f;
constexpr float kGutter = 52.0f;
constexpr float kPad = 10.0f;
constexpr float kFontSize = 14.0f;

std::string ReadHead(HANDLE file, uint64_t size, uint64_t budget) {
  std::string out;
  if (file == nullptr || size == 0 || budget == 0) return out;
  const DWORD read_size = static_cast<DWORD>(std::min<uint64_t>(size, budget));
  out.resize(read_size);
  SetFilePointerEx(file, {}, nullptr, FILE_BEGIN);
  DWORD done = 0;
  if (!ReadFile(file, out.data(), read_size, &done, nullptr)) return {};
  out.resize(done);
  return out;
}

std::string MapHead(HANDLE file, uint64_t size) {
  std::string out;
  HANDLE mapping = CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0, nullptr);
  if (mapping == nullptr) return ReadHead(file, size, kChunkBytes);

  const void* view = MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0);
  if (view != nullptr) {
    const size_t copy = static_cast<size_t>(std::min<uint64_t>(size, kChunkBytes));
    out.assign(static_cast<const char*>(view), copy);
    UnmapViewOfFile(view);
  }
  CloseHandle(mapping);
  return out;
}

std::wstring EncodingLabel(TextEncoding encoding) {
  switch (encoding) {
    case TextEncoding::Utf8:
      return L"UTF-8";
    case TextEncoding::Utf8Bom:
      return L"UTF-8 BOM";
    case TextEncoding::Utf16Le:
      return L"UTF-16 LE";
    case TextEncoding::Utf16Be:
      return L"UTF-16 BE";
    case TextEncoding::Utf32Le:
      return L"UTF-32 LE";
    case TextEncoding::Utf32Be:
      return L"UTF-32 BE";
    case TextEncoding::Gb18030:
      return L"GB18030";
    case TextEncoding::Latin1:
      return L"Latin-1";
  }
  return L"UTF-8";
}

void SplitLines(const std::wstring& wide, std::vector<std::wstring>& lines) {
  std::wstring current;
  for (wchar_t ch : wide) {
    if (ch == L'\n') {
      if (!current.empty() && current.back() == L'\r') current.pop_back();
      lines.push_back(std::move(current));
      current.clear();
    } else if (ch == L'\t') {
      current.append(L"    ");
    } else {
      current.push_back(ch);
    }
  }
  if (!current.empty()) {
    if (current.back() == L'\r') current.pop_back();
    lines.push_back(std::move(current));
  }
}

bool CaseContains(const std::wstring& haystack, const std::wstring& needle) {
  if (needle.empty()) return false;
  auto it = std::search(haystack.begin(), haystack.end(), needle.begin(), needle.end(),
                        [](wchar_t a, wchar_t b) {
                          return std::towlower(static_cast<wint_t>(a)) ==
                                 std::towlower(static_cast<wint_t>(b));
                        });
  return it != haystack.end();
}

}  // namespace

bool TextProvider::CanHandle(const preview::PreviewRequest& request) {
  return IsTextExtension(request.extension);
}

void TextProvider::Open(const preview::PreviewRequest& request,
                         preview::IPreviewHost& host) {
  Close();
  host_ = &host;
  seq_ = request.seq;
  size_ = request.size;
  language_ = request.extension;
  scroll_y_ = scroll_x_ = 0.0;
  lightweight_ = false;

  if (request.file == nullptr) {
    host.ReportError(qpk::ErrorCode::CorruptFile, L"缺少文件句柄");
    return;
  }

  std::string bytes;
  if (request.size <= kFullReadLimit) {
    bytes = ReadHead(request.file, request.size, request.size);
  } else if (request.size <= kMemoryMapLimit) {
    bytes = MapHead(request.file, request.size);
    lightweight_ = bytes.size() < request.size;
  } else {
    bytes = ReadHead(request.file, request.size, kChunkBytes);
    lightweight_ = true;
  }

  if (bytes.empty()) {
    host.ReportError(qpk::ErrorCode::CorruptFile, L"空文件");
    return;
  }

  const std::string probe = bytes.substr(0, std::min(bytes.size(), kProbeBytes));
  const EncodingProbe probe_result = DetectEncoding(probe);
  encoding_ = probe_result.encoding;

  const std::wstring wide = DecodeToWide(bytes, encoding_);
  SplitLines(wide, lines_);

  if (request.seq != seq_) return;

  std::wstring status = EncodingLabel(encoding_) + L" · " +
                        std::to_wstring(lines_.size()) + L" 行";
  if (lightweight_) status += L" · 文件较大，仅显示开头";
  host.SetStatus(status, 1.0f);
  host.RequestRepaint();
}

void TextProvider::Render(ImDrawList* draw_list, const preview::Rect& content) {
  if (host_ == nullptr) return;
  if (lines_.empty()) {
    ImFont* font = ImGui::GetFont();
    const std::string hint = "空文件";
    draw_list->AddText(font, kFontSize, ImVec2(content.x + kPad, content.y + kPad),
                       IM_COL32(160, 164, 176, 255), hint.c_str());
    return;
  }

  const int total = static_cast<int>(lines_.size());
  const int visible = static_cast<int>(std::ceil(content.h / kLineHeight)) + 2;
  int first = static_cast<int>(scroll_y_ / kLineHeight);
  first = std::clamp(first, 0, std::max(0, total - 1));

  const HighlightSpec* spec = SpecForExtension(language_);
  ImFont* font = ImGui::GetFont();

  draw_list->PushClipRect(ImVec2(content.x, content.y),
                          ImVec2(content.x + content.w, content.y + content.h), true);

  for (int i = first; i < std::min(total, first + visible); ++i) {
    const float y = content.y + static_cast<float>(i - first) * kLineHeight;

    if (i == match_line_) {
      draw_list->AddRectFilled(ImVec2(content.x, y),
                               ImVec2(content.x + content.w, y + kLineHeight),
                               IM_COL32(60, 90, 140, 90));
    }

    const std::wstring number = std::to_wstring(i + 1);
    draw_list->AddText(font, kFontSize, ImVec2(content.x + kPad, y),
                       IM_COL32(120, 120, 130, 255),
                       qpk::WideToUtf8(number).c_str());

    const std::wstring& line = lines_[static_cast<size_t>(i)];
    std::vector<HighlightSegment> segments = TokenizeLine(line, spec);
    float cursor = content.x + kGutter - static_cast<float>(scroll_x_);
    for (const HighlightSegment& segment : segments) {
      const std::string utf8 = qpk::WideToUtf8(segment.text);
      draw_list->AddText(font, kFontSize, ImVec2(cursor, y), segment.color, utf8.c_str());
      cursor += font->CalcTextSizeA(kFontSize, FLT_MAX, 0.0f, utf8.c_str()).x;
    }
  }

  draw_list->PopClipRect();
}

bool TextProvider::OnInput(const preview::InputEvent& event) {
  if (host_ == nullptr) return false;

  if (event.type == preview::InputEvent::Type::MouseWheel) {
    const double max_scroll =
        std::max(0.0, static_cast<double>(lines_.size()) * kLineHeight - 200.0);
    scroll_y_ -= static_cast<double>(event.wheel) * kLineHeight * 3.0;
    scroll_y_ = std::clamp(scroll_y_, 0.0, max_scroll);
    host_->RequestRepaint();
    return true;
  }
  return false;
}

void TextProvider::SetFindQuery(std::wstring query) {
  find_query_ = std::move(query);
  match_line_ = -1;
  if (find_query_.empty() || lines_.empty()) return;

  const size_t cap = std::min(lines_.size(), static_cast<size_t>(50000));
  for (size_t i = 0; i < cap; ++i) {
    if (CaseContains(lines_[i], find_query_)) {
      match_line_ = static_cast<int>(i);
      scroll_y_ = static_cast<double>(i) * kLineHeight;
      break;
    }
  }
  if (host_ != nullptr) host_->RequestRepaint();
}

void TextProvider::JumpToLine(int line) {
  if (lines_.empty()) return;
  const int clamped = std::clamp(line, 1, static_cast<int>(lines_.size()));
  scroll_y_ = static_cast<double>(clamped - 1) * kLineHeight;
  if (host_ != nullptr) host_->RequestRepaint();
}

void TextProvider::Close() {
  lines_.clear();
  host_ = nullptr;
  scroll_y_ = scroll_x_ = 0.0;
  lightweight_ = false;
  match_line_ = -1;
  find_query_.clear();
}

preview::ProviderPtr CreateTextProvider() {
  return std::make_unique<TextProvider>();
}

}  // namespace qpk::providers
