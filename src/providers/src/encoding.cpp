#include "qpk/providers/text_encoding.h"

#include <windows.h>

#include <string>
#include <string_view>

#include "qpk/common/strings.h"

namespace qpk::providers {
namespace {

// Strict UTF-8 walk. Counts malformed code units so the caller can decide
// whether the probe looks like UTF-8 at all. Overlong encodings, surrogates
// and code points above U+10FFFF are rejected here.
struct Utf8Audit {
  size_t bad = 0;
  size_t total = 0;
};

// Returns the number of bytes the current sequence occupies, or 0 when the
// lead byte cannot start a valid sequence. `bad` is incremented on rejection.
int SequenceLength(uint8_t lead) {
  if (lead < 0x80) return 1;
  if ((lead & 0xE0) == 0xC0) return 2;
  if ((lead & 0xF0) == 0xE0) return 3;
  if ((lead & 0xF8) == 0xF0) return 4;
  return 0;
}

bool Continuation(uint8_t b) { return (b & 0xC0) == 0x80; }

bool ValidateSequence(const uint8_t* p, size_t remain, int len) {
  if (remain < static_cast<size_t>(len)) return false;
  for (int k = 1; k < len; ++k) {
    if (!Continuation(p[k])) return false;
  }
  uint32_t cp = 0;
  if (len == 1) {
    return true;
  } else if (len == 2) {
    cp = static_cast<uint32_t>(p[0] & 0x1F);
    if (cp < 0x02) return false;  // overlong ASCII
  } else if (len == 3) {
    cp = (static_cast<uint32_t>(p[0] & 0x0F) << 12) |
         (static_cast<uint32_t>(p[1] & 0x3F) << 6) | static_cast<uint32_t>(p[2] & 0x3F);
    if (cp < 0x0800) return false;
    if (cp >= 0xD800 && cp <= 0xDFFF) return false;  // surrogate
  } else {
    cp = (static_cast<uint32_t>(p[0] & 0x07) << 18) |
         (static_cast<uint32_t>(p[1] & 0x3F) << 12) |
         (static_cast<uint32_t>(p[2] & 0x3F) << 6) | static_cast<uint32_t>(p[3] & 0x3F);
    if (cp < 0x010000) return false;
    if (cp > 0x10FFFF) return false;
  }
  return true;
}

Utf8Audit AuditUtf8(const uint8_t* data, size_t size) {
  Utf8Audit audit;
  size_t i = 0;
  while (i < size) {
    const int len = SequenceLength(data[i]);
    if (len == 0 || !ValidateSequence(data + i, size - i, len)) {
      ++audit.bad;
      ++i;
      continue;
    }
    audit.total += static_cast<size_t>(len);
    i += static_cast<size_t>(len);
  }
  return audit;
}

void AppendCodePoint(std::wstring& out, uint32_t cp) {
  if (cp <= 0xFFFF) {
    out.push_back(static_cast<wchar_t>(cp));
  } else {
    cp -= 0x10000;
    out.push_back(static_cast<wchar_t>(0xD800 + (cp >> 10)));
    out.push_back(static_cast<wchar_t>(0xDC00 + (cp & 0x3FF)));
  }
}

// Tolerant UTF-8 decoder: any malformed byte becomes U+FFFD and scanning
// resumes one byte ahead. This never throws and never depends on locale.
std::wstring DecodeUtf8Tolerant(const uint8_t* data, size_t size) {
  std::wstring out;
  out.reserve(size);
  size_t i = 0;
  while (i < size) {
    const int len = SequenceLength(data[i]);
    if (len > 0 && ValidateSequence(data + i, size - i, len)) {
      uint32_t cp = 0;
      if (len == 1) {
        cp = data[i];
      } else if (len == 2) {
        cp = static_cast<uint32_t>(data[i] & 0x1F);
      } else if (len == 3) {
        cp = (static_cast<uint32_t>(data[i] & 0x0F) << 12) |
             (static_cast<uint32_t>(data[i + 1] & 0x3F) << 6) |
             static_cast<uint32_t>(data[i + 2] & 0x3F);
      } else {
        cp = (static_cast<uint32_t>(data[i] & 0x07) << 18) |
             (static_cast<uint32_t>(data[i + 1] & 0x3F) << 12) |
             (static_cast<uint32_t>(data[i + 2] & 0x3F) << 6) |
             static_cast<uint32_t>(data[i + 3] & 0x3F);
      }
      AppendCodePoint(out, cp);
      i += static_cast<size_t>(len);
    } else {
      out.push_back(L'\uFFFD');
      ++i;
    }
  }
  return out;
}

std::wstring DecodeMultiByte(UINT codepage, const std::string& bytes) {
  if (bytes.empty()) return {};
  const int needed = MultiByteToWideChar(codepage, 0, bytes.data(),
                                          static_cast<int>(bytes.size()), nullptr, 0);
  if (needed <= 0) return {};
  std::wstring out(static_cast<size_t>(needed), L'\0');
  MultiByteToWideChar(codepage, 0, bytes.data(), static_cast<int>(bytes.size()),
                      out.data(), needed);
  return out;
}

// Decodes and re-encodes through the code page. A mismatch means the stream
// does not map back byte-for-byte and belongs to the last-resort Latin-1 pass.
bool RoundtripCodepage(UINT codepage, const std::string& bytes) {
  if (bytes.empty()) return true;
  const int wlen = MultiByteToWideChar(codepage, MB_ERR_INVALID_CHARS, bytes.data(),
                                       static_cast<int>(bytes.size()), nullptr, 0);
  if (wlen <= 0) return false;
  std::wstring wide(static_cast<size_t>(wlen), L'\0');
  MultiByteToWideChar(codepage, MB_ERR_INVALID_CHARS, bytes.data(),
                      static_cast<int>(bytes.size()), wide.data(), wlen);
  const int blen = WideCharToMultiByte(codepage, 0, wide.data(), wlen, nullptr, 0,
                                       nullptr, nullptr);
  if (blen != static_cast<int>(bytes.size())) return false;
  std::string back(static_cast<size_t>(blen), '\0');
  WideCharToMultiByte(codepage, 0, wide.data(), wlen, back.data(), blen, nullptr,
                      nullptr);
  return back == bytes;
}

constexpr const wchar_t* kTextExtensions[] = {
    L"txt",   L"log",     L"ini",   L"cfg",    L"conf",   L"json",  L"jsonc",
    L"yaml",  L"yml",     L"toml", L"xml",    L"csv",    L"tsv",   L"c",
    L"h",     L"cpp",     L"hpp",  L"cc",     L"cxx",    L"cs",    L"java",
    L"py",    L"go",      L"rs",   L"js",     L"ts",     L"jsx",   L"tsx",
    L"sh",    L"ps1",     L"bat",  L"cmd",    L"lua",    L"rb",    L"php",
    L"sql",   L"proto",   L"gradle", L"mk",   L"gitignore", L"editorconfig",
    L"env",   L"xaml",    L"plist", L"diff",  L"patch",  L"htm",   L"html",
    L"css",   L"scss",    L"less", L"vue",    L"dart",   L"kt",    L"swift",
    L"m",     L"mm",      L"r",
};

}  // namespace

EncodingProbe DetectEncoding(const std::string& probe_bytes) {
  EncodingProbe probe;
  const auto* data = reinterpret_cast<const uint8_t*>(probe_bytes.data());
  const size_t size = probe_bytes.size();

  if (size >= 3 && data[0] == 0xEF && data[1] == 0xBB && data[2] == 0xBF) {
    probe.encoding = TextEncoding::Utf8Bom;
    probe.bom_detected = true;
    return probe;
  }
  if (size >= 2 && data[0] == 0xFF && data[1] == 0xFE) {
    probe.encoding = TextEncoding::Utf16Le;
    probe.bom_detected = true;
    return probe;
  }
  if (size >= 2 && data[0] == 0xFE && data[1] == 0xFF) {
    probe.encoding = TextEncoding::Utf16Be;
    probe.bom_detected = true;
    return probe;
  }
  if (size >= 4 && data[0] == 0xFF && data[1] == 0xFE && data[2] == 0x00 &&
      data[3] == 0x00) {
    probe.encoding = TextEncoding::Utf32Le;
    probe.bom_detected = true;
    return probe;
  }
  if (size >= 4 && data[0] == 0x00 && data[1] == 0x00 && data[2] == 0xFE &&
      data[3] == 0xFF) {
    probe.encoding = TextEncoding::Utf32Be;
    probe.bom_detected = true;
    return probe;
  }

  // BOM-less UTF-16 keeps NUL bytes on a fixed parity; an ASCII run in UTF-16
  // shows that pattern clearly, while single-byte encodings do not.
  if (size >= 4 && (size % 2) == 0) {
    size_t even_zero = 0;
    size_t odd_zero = 0;
    for (size_t j = 0; j + 1 < size; j += 2) {
      if (data[j] == 0) ++even_zero;
      if (data[j + 1] == 0) ++odd_zero;
    }
    if (odd_zero >= 2 && odd_zero >= 2 * even_zero) {
      probe.encoding = TextEncoding::Utf16Le;
      return probe;
    }
    if (even_zero >= 2 && even_zero >= 2 * odd_zero) {
      probe.encoding = TextEncoding::Utf16Be;
      return probe;
    }
  }

  const Utf8Audit audit = AuditUtf8(data, size);
  probe.strict_utf8_failure_ratio =
      size == 0 ? 0.0 : static_cast<double>(audit.bad) / static_cast<double>(size);

  if (probe.strict_utf8_failure_ratio <= 0.01) {
    probe.encoding = TextEncoding::Utf8;
    return probe;
  }

  // GB18030 covers the legacy Windows Chinese code page space; if the bytes
  // still reject there, fall back to CP1252 so nothing ever renders blank.
  probe.encoding = RoundtripCodepage(54936, probe_bytes) ? TextEncoding::Gb18030
                                                          : TextEncoding::Latin1;
  return probe;
}

std::wstring DecodeToWide(const std::string& bytes, TextEncoding encoding) {
  const auto* data = reinterpret_cast<const uint8_t*>(bytes.data());
  const size_t size = bytes.size();

  switch (encoding) {
    case TextEncoding::Utf8:
      return DecodeUtf8Tolerant(data, size);
    case TextEncoding::Utf8Bom: {
      if (size >= 3) return DecodeUtf8Tolerant(data + 3, size - 3);
      return {};
    }
    case TextEncoding::Utf16Le: {
      std::wstring out;
      size_t i = 0;
      if (size >= 2 && data[0] == 0xFF && data[1] == 0xFE) i = 2;
      for (; i + 1 < size + 1 && i + 2 <= size; i += 2) {
        const uint16_t unit = static_cast<uint16_t>(data[i]) |
                              (static_cast<uint16_t>(data[i + 1]) << 8);
        out.push_back(static_cast<wchar_t>(unit));
      }
      return out;
    }
    case TextEncoding::Utf16Be: {
      std::wstring out;
      size_t i = 0;
      if (size >= 2 && data[0] == 0xFE && data[1] == 0xFF) i = 2;
      for (; i + 2 <= size; i += 2) {
        const uint16_t unit = static_cast<uint16_t>(data[i + 1]) |
                              (static_cast<uint16_t>(data[i]) << 8);
        out.push_back(static_cast<wchar_t>(unit));
      }
      return out;
    }
    case TextEncoding::Utf32Le: {
      std::wstring out;
      for (size_t i = 0; i + 4 <= size; i += 4) {
        const uint32_t cp = static_cast<uint32_t>(data[i]) |
                            (static_cast<uint32_t>(data[i + 1]) << 8) |
                            (static_cast<uint32_t>(data[i + 2]) << 16) |
                            (static_cast<uint32_t>(data[i + 3]) << 24);
        if (cp > 0x10FFFF) {
          out.push_back(L'\uFFFD');
        } else {
          AppendCodePoint(out, cp);
        }
      }
      return out;
    }
    case TextEncoding::Utf32Be: {
      std::wstring out;
      for (size_t i = 0; i + 4 <= size; i += 4) {
        const uint32_t cp = static_cast<uint32_t>(data[i + 3]) |
                            (static_cast<uint32_t>(data[i + 2]) << 8) |
                            (static_cast<uint32_t>(data[i + 1]) << 16) |
                            (static_cast<uint32_t>(data[i]) << 24);
        if (cp > 0x10FFFF) {
          out.push_back(L'\uFFFD');
        } else {
          AppendCodePoint(out, cp);
        }
      }
      return out;
    }
    case TextEncoding::Gb18030:
      return DecodeMultiByte(54936, bytes);
    case TextEncoding::Latin1:
      return DecodeMultiByte(1252, bytes);
  }
  return {};
}

bool IsTextExtension(const std::wstring& lower_extension_no_dot) {
  if (lower_extension_no_dot.empty()) return false;
  for (const wchar_t* candidate : kTextExtensions) {
    if (IEquals(lower_extension_no_dot, candidate)) return true;
  }
  return false;
}

}  // namespace qpk::providers
