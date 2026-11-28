#include "detail/syntax.h"

#include <cwctype>

#include "qpk/common/strings.h"

namespace qpk::providers {
namespace {

constexpr std::wstring_view kClikeKeywords[] = {
    L"auto",    L"break",   L"case",   L"catch",  L"class",   L"const",
    L"continue", L"default", L"delete", L"do",     L"else",    L"enum",
    L"explicit", L"extern", L"finally", L"for",  L"friend",  L"goto",
    L"if",      L"inline",  L"new",    L"namespace", L"private", L"protected",
    L"public",  L"return",  L"sizeof", L"static", L"struct",  L"switch",
    L"template", L"this",   L"throw",  L"try",    L"typedef", L"union",
    L"using",   L"virtual", L"void",   L"while",  L"nullptr", L"true",
    L"false",   L"int",     L"char",   L"long",   L"short",   L"float",
    L"double", L"unsigned", L"signed", L"bool",   L"var",     L"final",
    L"interface", L"override", L"sealed", L"static_cast", L"reinterpret_cast",
};

constexpr std::wstring_view kPyKeywords[] = {
    L"def", L"class", L"return", L"if", L"elif", L"else", L"for", L"while",
    L"import", L"from", L"as", L"with", L"try", L"except", L"finally",
    L"raise", L"lambda", L"pass", L"break", L"continue", L"in", L"is",
    L"not", L"and", L"or", L"None", L"True", L"False", L"self", L"yield",
    L"global", L"nonlocal", L"assert", L"del", L"async", L"await",
};

constexpr std::wstring_view kScriptKeywords[] = {
    L"function", L"const", L"let", L"var", L"return", L"if", L"else",
    L"for", L"while", L"do", L"switch", L"case", L"break", L"continue",
    L"new", L"class", L"extends", L"super", L"this", L"typeof", L"instanceof",
    L"try", L"catch", L"finally", L"throw", L"async", L"await", L"yield",
    L"import", L"export", L"default", L"null", L"undefined", L"true", L"false",
    L"interface", L"enum", L"public", L"private", L"readonly", L"package",
};

constexpr std::wstring_view kGoKeywords[] = {
    L"package", L"import", L"func", L"return", L"if", L"else", L"for",
    L"range", L"switch", L"case", L"default", L"break", L"continue", L"go",
    L"defer", L"chan", L"struct", L"interface", L"map", L"type", L"var",
    L"const", L"nil", L"true", L"false", L"select", L"goto",
};

constexpr std::wstring_view kRsKeywords[] = {
    L"fn", L"let", L"mut", L"const", L"static", L"impl", L"trait", L"struct",
    L"enum", L"return", L"if", L"else", L"for", L"loop", L"while", L"match",
    L"break", L"continue", L"move", L"ref", L"pub", L"crate", L"mod", L"use",
    L"self", L"Self", L"Some", L"None", L"Ok", L"Err", L"true", L"false",
};

constexpr std::wstring_view kSqlKeywords[] = {
    L"SELECT", L"FROM", L"WHERE", L"INSERT", L"INTO", L"VALUES", L"UPDATE",
    L"SET", L"DELETE", L"CREATE", L"TABLE", L"INDEX", L"VIEW", L"JOIN", L"ON",
    L"LEFT", L"RIGHT", L"INNER", L"OUTER", L"GROUP", L"BY", L"ORDER", L"ASC",
    L"DESC", L"HAVING", L"LIMIT", L"UNION", L"ALL", L"AND", L"OR", L"NOT",
    L"NULL", L"PRIMARY", L"KEY", L"FOREIGN", L"REFERENCES", L"DEFAULT",
};

constexpr std::wstring_view kShellKeywords[] = {
    L"if", L"then", L"else", L"elif", L"fi", L"for", L"in", L"do", L"done",
    L"while", L"case", L"esac", L"function", L"return", L"exit", L"echo",
    L"export", L"local", L"readonly", L"cd", L"set", L"shift", L"source",
};

constexpr HighlightSpec kClikeSpec{L"//", kClikeKeywords, std::size(kClikeKeywords)};
constexpr HighlightSpec kHashSpecPy{L"#", kPyKeywords, std::size(kPyKeywords)};
constexpr HighlightSpec kHashSpecScript{L"#", kScriptKeywords,
                                        std::size(kScriptKeywords)};
constexpr HighlightSpec kHashSpecGo{L"#", kGoKeywords, std::size(kGoKeywords)};
constexpr HighlightSpec kHashSpecRs{L"#", kRsKeywords, std::size(kRsKeywords)};
constexpr HighlightSpec kSqlSpec{L"--", kSqlKeywords, std::size(kSqlKeywords)};
constexpr HighlightSpec kShellSpec{L"#", kShellKeywords, std::size(kShellKeywords)};
constexpr HighlightSpec kPlainHashSpec{L"#", nullptr, 0};
constexpr HighlightSpec kSemiSpec{L";", nullptr, 0};
constexpr HighlightSpec kDoubleSlashPlain{L"//", nullptr, 0};

struct ExtSpec {
  const wchar_t* ext;
  const HighlightSpec* spec;
};

constexpr ExtSpec kExtSpecs[] = {
    {L"c", &kClikeSpec},       {L"h", &kClikeSpec},
    {L"cpp", &kClikeSpec},     {L"hpp", &kClikeSpec},
    {L"cc", &kClikeSpec},      {L"cxx", &kClikeSpec},
    {L"cs", &kClikeSpec},      {L"java", &kClikeSpec},
    {L"m", &kClikeSpec},       {L"mm", &kClikeSpec},
    {L"swift", &kClikeSpec},    {L"kt", &kClikeSpec},
    {L"dart", &kClikeSpec},     {L"scala", &kClikeSpec},
    {L"py", &kHashSpecPy},     {L"yaml", &kHashSpecScript},
    {L"yml", &kHashSpecScript}, {L"toml", &kPlainHashSpec},
    {L"ini", &kSemiSpec},       {L"cfg", &kSemiSpec},
    {L"conf", &kSemiSpec},     {L"properties", &kSemiSpec},
    {L"js", &kDoubleSlashPlain}, {L"ts", &kDoubleSlashPlain},
    {L"jsx", &kDoubleSlashPlain}, {L"tsx", &kDoubleSlashPlain},
    {L"vue", &kDoubleSlashPlain}, {L"php", &kDoubleSlashPlain},
    {L"go", &kHashSpecGo},      {L"rs", &kHashSpecRs},
    {L"sql", &kSqlSpec},       {L"sh", &kShellSpec},
    {L"ps1", &kShellSpec},      {L"bat", &kPlainHashSpec},
    {L"lua", &kSqlSpec},        {L"rb", &kHashSpecScript},
    {L"css", &kDoubleSlashPlain}, {L"scss", &kDoubleSlashPlain},
    {L"less", &kDoubleSlashPlain},
};

bool IsWordChar(wchar_t ch) {
  return std::iswalnum(static_cast<wint_t>(ch)) || ch == L'_' || ch == L'$';
}

bool IsNumberWord(std::wstring_view word) {
  if (word.empty()) return false;
  for (wchar_t ch : word) {
    if (!std::iswdigit(static_cast<wint_t>(ch)) && ch != L'.' && ch != L'x' &&
        ch != L'X' && ch != L'a' && ch != L'b' && ch != L'c' && ch != L'd' &&
        ch != L'e' && ch != L'f' && ch != L'A' && ch != L'B' && ch != L'C' &&
        ch != L'D' && ch != L'E' && ch != L'F') {
      return false;
    }
  }
  return std::iswdigit(static_cast<wint_t>(word[0])) != 0;
}

bool Contains(const HighlightSpec* spec, std::wstring_view word) {
  if (spec == nullptr || spec->keywords == nullptr) return false;
  for (size_t i = 0; i < spec->keyword_count; ++i) {
    if (spec->keywords[i] == word) return true;
  }
  return false;
}

ImU32 DefaultColor() { return IM_COL32(230, 232, 236, 255); }

}  // namespace

const HighlightSpec* SpecForExtension(const std::wstring& extension) {
  for (const ExtSpec& entry : kExtSpecs) {
    if (IEquals(extension, entry.ext)) return entry.spec;
  }
  return nullptr;
}

std::vector<HighlightSegment> TokenizeLine(std::wstring_view line,
                                            const HighlightSpec* spec) {
  std::vector<HighlightSegment> segments;
  auto push = [&](std::wstring_view text, ImU32 color) {
    if (text.empty()) return;
    if (!segments.empty() && segments.back().color == color) {
      segments.back().text.append(text);
    } else {
      segments.push_back(HighlightSegment{std::wstring(text), color});
    }
  };

  size_t i = 0;
  while (i < line.size()) {
    const wchar_t ch = line[i];

    if (std::iswspace(static_cast<wint_t>(ch))) {
      size_t j = i;
      while (j < line.size() && std::iswspace(static_cast<wint_t>(line[j]))) ++j;
      push(line.substr(i, j - i), DefaultColor());
      i = j;
      continue;
    }

    if (spec != nullptr && spec->comment_prefix != nullptr) {
      const std::wstring_view marker = spec->comment_prefix;
      if (line.substr(i, marker.size()) == marker) {
        push(line.substr(i), IM_COL32(106, 153, 90, 255));
        break;
      }
    }

    if (ch == L'"' || ch == L'\'' || ch == L'`') {
      size_t j = i + 1;
      while (j < line.size() && line[j] != ch) {
        if (line[j] == L'\\' && j + 1 < line.size()) ++j;
        ++j;
      }
      if (j < line.size()) ++j;  // include closing quote
      push(line.substr(i, j - i), IM_COL32(206, 145, 120, 255));
      i = j;
      continue;
    }

    if (IsWordChar(ch)) {
      size_t j = i;
      while (j < line.size() && IsWordChar(line[j])) ++j;
      const std::wstring_view word = line.substr(i, j - i);
      ImU32 color = DefaultColor();
      if (IsNumberWord(word)) {
        color = IM_COL32(181, 206, 168, 255);
      } else if (Contains(spec, word)) {
        color = IM_COL32(86, 156, 214, 255);
      }
      push(word, color);
      i = j;
      continue;
    }

    push(line.substr(i, 1), DefaultColor());
    ++i;
  }
  return segments;
}

}  // namespace qpk::providers
