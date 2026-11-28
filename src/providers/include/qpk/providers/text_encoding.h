#pragma once

#include <cstdint>
#include <string>

namespace qpk::providers {

enum class TextEncoding : int32_t {
  Utf8 = 0,
  Utf8Bom = 1,
  Utf16Le = 2,
  Utf16Be = 3,
  Utf32Le = 4,
  Utf32Be = 5,
  Gb18030 = 6,
  Latin1 = 7,
};

struct EncodingProbe {
  TextEncoding encoding = TextEncoding::Utf8;
  double strict_utf8_failure_ratio = 0.0;  // 0..1 measured over the probe window
  bool bom_detected = false;
};

// BOM wins. Otherwise strict UTF-8 is attempted over the probe window; when
// more than 1% of the sampled code units fail strict validation the file is
// re-probed as GB18030 and finally as Latin-1. Detection never reads the disk.
EncodingProbe DetectEncoding(const std::string& probe_bytes);

// Decodes to UTF-16 for ImGui. Invalid sequences are replaced; this never throws.
std::wstring DecodeToWide(const std::string& bytes, TextEncoding encoding);

// True for extensions the plain text viewer claims (`txt`, `log`, `json`, ...).
bool IsTextExtension(const std::wstring& lower_extension_no_dot);

}  // namespace qpk::providers
