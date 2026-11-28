// Lexical path normalisation: long paths, UNC, device prefixes, segment
// folding, extension extraction and trailing dot/space cleanup.

#include <catch2/catch_test_macros.hpp>

#include <string>

#include "qpk/providers/path_normalize.h"

namespace {

using qpk::providers::NormalizeExtension;
using qpk::providers::NormalizePathForPreview;

}  // namespace

TEST_CASE("long paths beyond MAX_PATH survive normalisation", "[path]") {
  std::wstring long_path = L"C:\\";
  for (int i = 0; i < 20; ++i) {
    long_path += L"abcdefghijklmno\\";
  }
  long_path += L"x.txt";
  REQUIRE(long_path.size() > 260);

  const auto normalized = NormalizePathForPreview(long_path);
  CHECK_FALSE(normalized.full_path.empty());
  CHECK(normalized.extension == L"txt");
  CHECK(normalized.full_path.back() == L't');
  CHECK(normalized.full_path.rfind(L"x.txt") != std::wstring::npos);
}

TEST_CASE("UNC shares keep the server and share anchors", "[path]") {
  const auto normalized =
      NormalizePathForPreview(L"\\\\server\\share\\dir\\x.txt");

  CHECK(normalized.is_unc);
  CHECK_FALSE(normalized.is_device);
  CHECK(normalized.extension == L"txt");
  CHECK(normalized.full_path.rfind(L"\\\\server\\share") == 0);
}

TEST_CASE("parent segments fold without popping the drive anchor", "[path]") {
  const auto normalized =
      NormalizePathForPreview(L"C:\\a\\b\\..\\c\\..\\d\\x.txt");

  CHECK(normalized.full_path == L"C:\\a\\d\\x.txt");
  CHECK(normalized.extension == L"txt");
}

TEST_CASE("double extension keeps the trailing suffix", "[path]") {
  CHECK(NormalizePathForPreview(L"C:\\archive\\file.tar.gz").extension == L"gz");
}

TEST_CASE("dotfiles and extension-less names have no extension", "[path]") {
  CHECK(NormalizePathForPreview(L"C:\\repo\\.gitignore").extension.empty());
  CHECK(NormalizePathForPreview(L"C:\\repo\\Makefile").extension.empty());
}

TEST_CASE("trailing dots and spaces are stripped from segments", "[path]") {
  const auto normalized =
      NormalizePathForPreview(L"C:\\dir\\name.txt. ");
  CHECK(normalized.extension == L"txt");
  CHECK(normalized.full_path.find(L'.') != std::wstring::npos);
}

TEST_CASE("forward and back slashes are mixed safely", "[path]") {
  const auto normalized = NormalizePathForPreview(L"C:/a/b\\c/d.txt");
  CHECK(normalized.extension == L"txt");
  CHECK(normalized.full_path.find(L'/') == std::wstring::npos);
  CHECK(normalized.full_path == L"C:\\a\\b\\c\\d.txt");
}

TEST_CASE("device prefix is detected and preserved", "[path]") {
  const auto normalized = NormalizePathForPreview(L"\\\\?\\C:\\a\\b.txt");
  CHECK(normalized.is_device);
  CHECK_FALSE(normalized.is_unc);
  CHECK(normalized.extension == L"txt");
  CHECK(normalized.full_path.rfind(L"b.txt") != std::wstring::npos);
}

TEST_CASE("empty input does not crash", "[path]") {
  const auto normalized = NormalizePathForPreview(L"");
  CHECK(normalized.full_path.empty());
  CHECK(normalized.extension.empty());
  CHECK_FALSE(normalized.is_unc);
  CHECK_FALSE(normalized.is_device);
}

TEST_CASE("NormalizeExtension lower-cases and trims dots and spaces", "[path]") {
  CHECK(NormalizeExtension(L".JPG ") == L"jpg");
  CHECK(NormalizeExtension(L"  .TAR.GZ") == L"tar.gz");
  CHECK(NormalizeExtension(L"") == L"");
  CHECK(NormalizeExtension(L"...") == L"");
}
