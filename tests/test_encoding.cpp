// Encoding detection and wide-character round trip. Detection never touches
// the disk: every sample is an in-memory byte stream.

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <string>
#include <vector>

#include "qpk/common/strings.h"
#include "qpk/providers/text_encoding.h"

namespace {

using qpk::providers::DecodeToWide;
using qpk::providers::DetectEncoding;
using qpk::providers::TextEncoding;

std::string Utf8Of(const std::wstring& text) { return qpk::WideToUtf8(text); }

std::vector<uint8_t> Utf16LeBytes(const std::wstring& text, bool bom) {
  std::vector<uint8_t> bytes;
  if (bom) {
    bytes.push_back(0xFF);
    bytes.push_back(0xFE);
  }
  for (const wchar_t ch : text) {
    bytes.push_back(static_cast<uint8_t>(ch & 0xFF));
    bytes.push_back(static_cast<uint8_t>((ch >> 8) & 0xFF));
  }
  return bytes;
}

}  // namespace

TEST_CASE("plain ASCII is detected as UTF-8 and round-trips", "[encoding]") {
  const std::string bytes = "hello world 123";
  const auto probe = DetectEncoding(bytes);

  CHECK(probe.encoding == TextEncoding::Utf8);
  CHECK_FALSE(probe.bom_detected);
  CHECK(DecodeToWide(bytes, TextEncoding::Utf8) == L"hello world 123");
}

TEST_CASE("BOM-less Chinese UTF-8 decodes back to the original text", "[encoding]") {
  const std::wstring expected = L"中文测试";
  const std::string bytes = Utf8Of(expected);
  const auto probe = DetectEncoding(bytes);

  CHECK(probe.encoding == TextEncoding::Utf8);
  CHECK(DecodeToWide(bytes, TextEncoding::Utf8) == expected);
}

TEST_CASE("UTF-8 BOM is recognised and stripped on decode", "[encoding]") {
  const std::wstring expected = L"中文测试";
  const std::string utf8 = Utf8Of(expected);
  std::string bytes;
  bytes.push_back(static_cast<char>(0xEF));
  bytes.push_back(static_cast<char>(0xBB));
  bytes.push_back(static_cast<char>(0xBF));
  bytes += utf8;

  const auto probe = DetectEncoding(bytes);
  CHECK(probe.encoding == TextEncoding::Utf8Bom);
  CHECK(probe.bom_detected);
  CHECK(DecodeToWide(bytes, TextEncoding::Utf8Bom) == expected);
}

TEST_CASE("UTF-16LE BOM is recognised and decodes to the original text", "[encoding]") {
  const std::wstring expected = L"中文测试";
  const auto bytes = Utf16LeBytes(expected, true);

  const auto probe = DetectEncoding(
      std::string(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
  CHECK(probe.encoding == TextEncoding::Utf16Le);
  CHECK(probe.bom_detected);

  CHECK(DecodeToWide(std::string(reinterpret_cast<const char*>(bytes.data()),
                                  bytes.size()),
                     TextEncoding::Utf16Le) == expected);
}

TEST_CASE("GBK byte stream is detected as GB18030 and decodes", "[encoding]") {
  // "中文测试" encoded in GBK: 中 D6D0, 文 CEC4, 测 B2E2, 试 CAD4.
  const std::string bytes = {'\xD6', '\xD0', '\xCE', '\xC4',
                             '\xB2', '\xE2', '\xCA', '\xD4'};
  const auto probe = DetectEncoding(bytes);

  CHECK(probe.encoding == TextEncoding::Gb18030);
  CHECK(DecodeToWide(bytes, TextEncoding::Gb18030) == L"中文测试");
}

TEST_CASE("CP1252-only control-range characters resolve to the Latin-1 pass",
          "[encoding]") {
  // 0x80 = euro sign, 0x93 = left double quote, 0x94 = right double quote in
  // CP1252. These code units fail strict UTF-8 and the GB18030 round trip, so
  // they must reach the last-resort CP1252 decoder.
  const std::string bytes = {'\x80', '\x93', '\x94'};
  const auto probe = DetectEncoding(bytes);

  REQUIRE(probe.encoding == TextEncoding::Latin1);
  CHECK(DecodeToWide(bytes, TextEncoding::Latin1) == L"\u20AC\u201C\u201D");
}
