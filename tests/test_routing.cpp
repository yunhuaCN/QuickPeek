// Provider routing order and ContentKind selection. These cases only call the
// pure CanHandle / Kind contract; Open() is never invoked, so no decoder,
// device or shell session is touched.

#include <catch2/catch_test_macros.hpp>

#include <string>

#include "qpk/preview/ipreview_provider.h"
#include "qpk/providers/factories.h"
#include "qpk/providers/registry.h"

namespace {

qpk::preview::PreviewRequest MakeRequest(std::wstring extension, uint64_t size = 1) {
  qpk::preview::PreviewRequest request;
  request.extension = std::move(extension);
  request.size = size;
  return request;
}

}  // namespace

TEST_CASE("default provider list has the ten built-ins in routing order", "[routing]") {
  const auto providers = qpk::providers::CreateDefaultProviders();

  REQUIRE(providers.size() == 10);

  // Factory order (first match wins):
  // Image -> Pdf -> Media -> Archive -> Font -> Folder -> Office -> Markdown
  // -> Text -> Metadata. Kind() before Open() reports the static default; the
  // media provider distinguishes audio/video only after Open() inspects the
  // stream, so it reports Video here.
  const std::vector<qpk::preview::ContentKind> expected = {
      qpk::preview::ContentKind::Image,       // 0 image
      qpk::preview::ContentKind::Pdf,         // 1 pdf
      qpk::preview::ContentKind::Video,       // 2 media (pre-Open default)
      qpk::preview::ContentKind::Archive,     // 3 archive
      qpk::preview::ContentKind::Font,        // 4 font
      qpk::preview::ContentKind::Folder,      // 5 folder
      qpk::preview::ContentKind::Office,       // 6 office
      qpk::preview::ContentKind::Text,        // 7 markdown (reports Text)
      qpk::preview::ContentKind::Text,         // 8 text
      qpk::preview::ContentKind::MetadataOnly, // 9 metadata fallback
  };

  for (size_t i = 0; i < providers.size(); ++i) {
    REQUIRE(providers[i] != nullptr);
    CHECK(providers[i]->Kind() == expected[i]);
  }
}

TEST_CASE("SelectProvider never returns nullptr for any request", "[routing]") {
  auto providers = qpk::providers::CreateDefaultProviders();

  const std::vector<std::wstring> extensions = {
      L"png", L"jpg",  L"md",    L"txt", L"pdf", L"mp4",
      L"mp3", L"zip",  L"ttf",   L"xyz", L"",    L"tar.gz",
  };

  for (const auto& extension : extensions) {
    const auto* selected =
        qpk::providers::SelectProvider(providers, MakeRequest(extension, 1));
    CHECK(selected != nullptr);
  }
}

TEST_CASE("image extensions route to the image provider", "[routing]") {
  auto providers = qpk::providers::CreateDefaultProviders();

  for (const auto& extension : {L"png", L"jpg", L"jpeg", L"gif", L"bmp", L"webp"}) {
    const auto* selected =
        qpk::providers::SelectProvider(providers, MakeRequest(extension, 1024));
    REQUIRE(selected != nullptr);
    CHECK(selected->Kind() == qpk::preview::ContentKind::Image);
  }

  // Image CanHandle requires a non-empty file; a zero-byte image extension
  // must not be claimed by the image provider.
  const auto* zero_byte =
      qpk::providers::SelectProvider(providers, MakeRequest(L"png", 0));
  REQUIRE(zero_byte != nullptr);
  CHECK(zero_byte->Kind() != qpk::preview::ContentKind::Image);
}

TEST_CASE("text and markdown routing", "[routing]") {
  auto providers = qpk::providers::CreateDefaultProviders();

  const auto* text = qpk::providers::SelectProvider(providers, MakeRequest(L"txt"));
  REQUIRE(text != nullptr);
  CHECK(text->Kind() == qpk::preview::ContentKind::Text);

  // `.md` is claimed by the markdown provider before the text provider; its
  // Kind() reports Text because the markdown viewer reuses the text chrome.
  const auto* markdown =
      qpk::providers::SelectProvider(providers, MakeRequest(L"md"));
  REQUIRE(markdown != nullptr);
  CHECK(markdown->Kind() == qpk::preview::ContentKind::Text);

  const auto markdown_provider = qpk::providers::CreateMarkdownProvider();
  const auto text_provider = qpk::providers::CreateTextProvider();
  CHECK(markdown_provider->CanHandle(MakeRequest(L"md")));
  CHECK_FALSE(text_provider->CanHandle(MakeRequest(L"md")));
}

TEST_CASE("pdf route", "[routing]") {
  auto providers = qpk::providers::CreateDefaultProviders();
  const auto* selected =
      qpk::providers::SelectProvider(providers, MakeRequest(L"pdf", 2048));
  REQUIRE(selected != nullptr);
  CHECK(selected->Kind() == qpk::preview::ContentKind::Pdf);
}

TEST_CASE("media route: video before Open reports Video, audio still routes to media",
          "[routing]") {
  auto providers = qpk::providers::CreateDefaultProviders();

  const auto* video =
      qpk::providers::SelectProvider(providers, MakeRequest(L"mp4", 8192));
  REQUIRE(video != nullptr);
  CHECK(video->Kind() == qpk::preview::ContentKind::Video);

  // Audio kind is decided inside Open() after the Media Foundation stream is
  // inspected; before that the provider reports the Video default. The
  // routing contract under test here is only that mp3 reaches the media
  // provider rather than the metadata fallback.
  const auto* audio =
      qpk::providers::SelectProvider(providers, MakeRequest(L"mp3", 8192));
  REQUIRE(audio != nullptr);
  CHECK(audio->Kind() == qpk::preview::ContentKind::Video);
}

TEST_CASE("archive, font and office routes", "[routing]") {
  auto providers = qpk::providers::CreateDefaultProviders();

  const auto* archive =
      qpk::providers::SelectProvider(providers, MakeRequest(L"zip", 4096));
  REQUIRE(archive != nullptr);
  CHECK(archive->Kind() == qpk::preview::ContentKind::Archive);

  const auto* font =
      qpk::providers::SelectProvider(providers, MakeRequest(L"ttf", 4096));
  REQUIRE(font != nullptr);
  CHECK(font->Kind() == qpk::preview::ContentKind::Font);

  const auto* office =
      qpk::providers::SelectProvider(providers, MakeRequest(L"docx", 4096));
  REQUIRE(office != nullptr);
  CHECK(office->Kind() == qpk::preview::ContentKind::Office);
}

TEST_CASE("unknown extension falls back to the metadata card", "[routing]") {
  auto providers = qpk::providers::CreateDefaultProviders();

  const auto* unknown =
      qpk::providers::SelectProvider(providers, MakeRequest(L"xyz", 100));
  REQUIRE(unknown != nullptr);
  CHECK(unknown->Kind() == qpk::preview::ContentKind::MetadataOnly);
}

TEST_CASE("empty extension with size zero routes to the folder provider", "[routing]") {
  auto providers = qpk::providers::CreateDefaultProviders();

  const auto* folder =
      qpk::providers::SelectProvider(providers, MakeRequest(L"", 0));
  REQUIRE(folder != nullptr);
  CHECK(folder->Kind() == qpk::preview::ContentKind::Folder);

  // An empty extension but a non-zero size is not a directory hint; it falls
  // through to the metadata fallback.
  const auto* bare_file =
      qpk::providers::SelectProvider(providers, MakeRequest(L"", 64));
  REQUIRE(bare_file != nullptr);
  CHECK(bare_file->Kind() == qpk::preview::ContentKind::MetadataOnly);
}
