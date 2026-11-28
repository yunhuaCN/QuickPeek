#include "text_provider.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstring>

#include "qpk/common/log.h"
#include "qpk/common/strings.h"

namespace qpk::providers {
namespace {

constexpr const wchar_t* kTextExtensions[] = {
    L"txt",  L"log",  L"md",   L"json", L"xml",  L"yaml", L"yml",  L"ini",  L"csv",
    L"tsv",  L"toml", L"cfg",  L"conf", L"cmake", L"gradle", L"ts",  L"tsx",  L"js",
    L"jsx",  L"py",   L"java", L"c",    L"cpp",  L"cc",   L"h",    L"hpp",  L"go",
    L"rs",   L"sql",  L"sh",   L"bat",  L"ps1",  L"kt",   L"swift", L"m",   L"mm",
    L"cs",   L"vb",   L"php",  L"rb",   L"lua",  L"r",    L"dart", L"vue",  L"html",
    L"htm",  L"css",  L"scss", L"less", L"dockerfile", L"gitignore", L"env",
};

constexpr size_t kMaxReadBytes = 8u * 1024u * 1024u;

bool IsTextExtension(const std::wstring& extension) {
  if (extension.empty()) return false;
  for (const wchar_t* candidate : kTextExtensions) {
    if (IEquals(extension, candidate)) return true;
  }
  return false;
}

bool IsValidUtf8(const uint8_t* data, size_t size) {
  size_t bad = 0;
  size_t i = 0;
  while (i < size) {
    const uint8_t c = data[i];
    if (c < 0x80) {
      ++i;
      continue;
    }
    int extra = 0;
    if ((c & 0xE0) == 0xC0) extra = 1;
    else if ((c & 0xF0) == 0xE0) extra = 2;
    else if ((c & 0xF8) == 0xF0) extra = 3;
    else { ++bad; ++i; continue; }

    if (i + static_cast<size_t>(extra) >= size) { ++bad; break; }
    for (int k = 1; k <= extra; ++k) {
      if ((data[i + k] & 0xC0) != 0x80) { ++bad; break; }
    }
    i += static_cast<size_t>(extra) + 1;
  }
  return bad * 100 <= size;  // ≤ 1% invalid tolerated
}

std::string ToUtf8(const std::vector<uint8_t>& bytes, const std::string& encoding) {
  if (encoding == "GB18030") {
    const int wide_len = MultiByteToWideChar(54936, 0, bytes.data(), static_cast<int>(bytes.size()),
                                             nullptr, 0);
    if (wide_len <= 0) return {};
    std::wstring wide(static_cast<size_t>(wide_len), L'\0');
    MultiByteToWideChar(54936, 0, bytes.data(), static_cast<int>(bytes.size()), wide.data(), wide_len);
    return WideToUtf8(wide);
  }
  return std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size());
}

}  // namespace

bool TextProvider::CanHandle(const preview::PreviewRequest& request) {
  return IsTextExtension(request.extension);
}

void TextProvider::Open(const preview::PreviewRequest& request, preview::IPreviewHost& host) {
  Close();
  host_ = &host;
  size_ = request.size;
  scroll_px_ = 0.0;

  std::vector<uint8_t> bytes;
  SetFilePointer(request.file, 0, nullptr, FILE_BEGIN);
  const DWORD budget = static_cast<DWORD>(std::min<uint64_t>(request.size, kMaxReadBytes));
  if (budget == 0) {
    host.ReportError(ErrorCode::CorruptFile, L"空文件");
    return;
  }
  bytes.resize(budget);
  DWORD read = 0;
  if (!ReadFile(request.file, bytes.data(), budget, &read, nullptr) || read == 0) {
    host.ReportError(ErrorCode::AccessDenied, L"读取失败");
    return;
  }
  bytes.resize(read);
  truncated_ = request.size > kMaxReadBytes;

  encoding_ = "UTF-8";
  if (bytes.size() >= 3 && bytes[0] == 0xEF && bytes[1] == 0xBB && bytes[2] == 0xBF) {
    encoding_ = "UTF-8";
    bytes.erase(bytes.begin(), bytes.begin() + 3);
  } else if (bytes.size() >= 2 && bytes[0] == 0xFF && bytes[1] == 0xFE) {
    encoding_ = "UTF-16LE";
    bytes.erase(bytes.begin(), bytes.begin() + 2);
  } else if (!IsValidUtf8(bytes.data(), bytes.size())) {
    encoding_ = "GB18030";
  }

  std::string utf8;
  if (encoding_ == "UTF-16LE") {
    // Convert UTF-16LE to UTF-8.
    const size_t chars = bytes.size() / 2;
    std::wstring wide(chars, L'\0');
    std::memcpy(wide.data(), bytes.data(), chars * 2);
    utf8 = WideToUtf8(wide);
  } else {
    utf8 = ToUtf8(bytes, encoding_);
  }
  if (utf8.empty()) {
    host.ReportError(ErrorCode::CorruptFile, L"无法解码文本");
    return;
  }

  lines_.clear();
  size_t start = 0;
  for (size_t i = 0; i < utf8.size(); ++i) {
    if (utf8[i] == '\n') {
      size_t end = i;
      if (end > start && utf8[end - 1] == '\r') --end;
      lines_.push_back(utf8.substr(start, end - start));
      start = i + 1;
    }
  }
  if (start < utf8.size()) lines_.push_back(utf8.substr(start));

  const std::wstring status = encoding_ + L" · " + std::to_wstring(lines_.size()) + L" 行";
  host.SetStatus(status, 1.0f);
  host.RequestRepaint();
}

void TextProvider::Render(ImDrawList* draw_list, const preview::Rect& content) {
  if (lines_.empty()) return;

  const float line_height = 19.0f;
  const float gutter = 52.0f;
  const float pad = 10.0f;
  const int total = static_cast<int>(lines_.size());
  const int visible = static_cast<int>(std::ceil(content.h / line_height)) + 2;
  int first = static_cast<int>(scroll_px_ / line_height);
  first = std::clamp(first, 0, std::max(0, total - 1));

  draw_list->PushClipRect(ImVec2(content.x, content.y),
                          ImVec2(content.x + content.w, content.y + content.h), true);

  const float base_y = content.y - static_cast<float>(scroll_px_ - first * line_height);
  ImFont* font = ImGui::GetFont();
  const float font_size = 14.0f;

  for (int i = first; i < std::min(total, first + visible); ++i) {
    const float y = base_y + static_cast<float>(i - first) * line_height;
    const std::string number = std::to_string(i + 1);
    draw_list->AddText(font, font_size, ImVec2(content.x + pad, y),
                       IM_COL32(120, 120, 130, 255), number.c_str());
    draw_list->AddText(font, font_size, ImVec2(content.x + gutter, y),
                       IM_COL32(230, 232, 236, 255), lines_[static_cast<size_t>(i)].c_str());
  }
  draw_list->PopClipRect();
}

bool TextProvider::OnInput(const preview::InputEvent& event) {
  if (event.type != preview::InputEvent::Type::MouseWheel) return false;

  const float line_height = 19.0f;
  const double max_scroll = std::max(0.0, static_cast<double>(lines_.size()) * line_height - 200.0);
  scroll_px_ -= static_cast<double>(event.wheel) * line_height * 3.0;
  scroll_px_ = std::clamp(scroll_px_, 0.0, max_scroll);
  if (host_ != nullptr) host_->RequestRepaint();
  return true;
}

void TextProvider::Close() {
  lines_.clear();
  host_ = nullptr;
  scroll_px_ = 0.0;
  truncated_ = false;
}

}  // namespace qpk::providers
