#pragma once

#include <imgui.h>

#include <string>
#include <string_view>
#include <vector>

namespace qpk::providers {

struct HighlightSegment {
  std::wstring text;
  ImU32 color;
};

struct HighlightSpec {
  const wchar_t* comment_prefix;  // line comment marker, may be nullptr
  const std::wstring_view* keywords;
  size_t keyword_count;
};

// Selects a lightweight spec by lower-case extension. No syntax highlighting
// library is involved: comments, strings and a keyword table are enough for a
// quick-look preview.
const HighlightSpec* SpecForExtension(const std::wstring& extension);

// Breaks one decoded line into colored segments. Whitespace and punctuation
// keep the default foreground; unknown tokens fall back silently.
std::vector<HighlightSegment> TokenizeLine(std::wstring_view line,
                                           const HighlightSpec* spec);

}  // namespace qpk::providers
