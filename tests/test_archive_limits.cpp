// Zip-bomb and path-traversal guards. All cases call the pure limit functions;
// no archive file is opened.

#include <catch2/catch_test_macros.hpp>

#include <cstdint>

#include "qpk/providers/archive_limits.h"

namespace {

using qpk::providers::ArchiveEntryMeta;
using qpk::providers::ArchiveLimits;
using qpk::providers::ArchiveVerdict;
using qpk::providers::IsSafeArchivePath;

constexpr uint64_t kMiB = 1024ull * 1024ull;

ArchiveEntryMeta Entry(std::string path, uint64_t compressed,
                       uint64_t uncompressed, bool directory = false) {
  ArchiveEntryMeta meta;
  meta.path = std::move(path);
  meta.compressed_size = compressed;
  meta.uncompressed_size = uncompressed;
  meta.is_directory = directory;
  return meta;
}

}  // namespace

TEST_CASE("a normal entry passes the limits", "[archive]") {
  const ArchiveLimits limits;
  const auto verdict =
      CheckArchiveEntry(Entry("a/b/c.txt", 100, 200), limits, 0, 0);
  CHECK(verdict == ArchiveVerdict::Ok);
}

TEST_CASE("entry count beyond the cap is rejected first", "[archive]") {
  const ArchiveLimits limits;
  const auto verdict = CheckArchiveEntry(
      Entry("a/b/c.txt", 100, 200), limits, limits.max_entries - 1, 0);
  CHECK(verdict == ArchiveVerdict::EntryCountExceeded);
}

TEST_CASE("a single file over 512 MB is rejected", "[archive]") {
  const ArchiveLimits limits;
  const auto verdict = CheckArchiveEntry(
      Entry("big.bin", 1024, limits.max_single_uncompressed + 1), limits, 0, 0);
  CHECK(verdict == ArchiveVerdict::SingleFileTooLarge);
}

TEST_CASE("path traversal entries are rejected", "[archive]") {
  const ArchiveLimits limits;

  for (const auto* path : {"../etc/passwd", "/abs", "C:\\abs", "..\\win.ini"}) {
    const auto verdict = CheckArchiveEntry(Entry(path, 100, 200), limits, 0, 0);
    CHECK(verdict == ArchiveVerdict::PathTraversal);
  }
}

TEST_CASE("compression ratio over 100:1 is rejected", "[archive]") {
  const ArchiveLimits limits;
  // 100 compressed bytes expanding to 10 001 bytes is a 100.01:1 ratio.
  const auto verdict =
      CheckArchiveEntry(Entry("tight.bin", 100, 10001), limits, 0, 0);
  CHECK(verdict == ArchiveVerdict::CompressionRatioExceeded);
}

TEST_CASE("running total over 2 GB is rejected", "[archive]") {
  const ArchiveLimits limits;
  const uint64_t accepted = limits.max_total_uncompressed - 100;
  const auto verdict =
      CheckArchiveEntry(Entry("next.bin", 100, 5000), limits, 0, accepted);
  CHECK(verdict == ArchiveVerdict::TotalSizeExceeded);
}

TEST_CASE("directory entries count toward entry count but skip size and ratio",
          "[archive]") {
  const ArchiveLimits limits;

  // A directory carrying an absurd uncompressed size is not charged to the
  // single-file, ratio or running-total checks.
  const auto verdict = CheckArchiveEntry(
      Entry("empty-dir/", 0, 999ull * kMiB, /*directory=*/true), limits, 0, 0);
  CHECK(verdict == ArchiveVerdict::Ok);
}

TEST_CASE("IsSafeArchivePath accepts relative paths and rejects traversal",
          "[archive]") {
  CHECK(IsSafeArchivePath("a/b/c.txt"));
  CHECK(IsSafeArchivePath("a\\b\\c.txt"));
  CHECK(IsSafeArchivePath("file.tar.gz"));

  CHECK_FALSE(IsSafeArchivePath(""));
  CHECK_FALSE(IsSafeArchivePath("/abs"));
  CHECK_FALSE(IsSafeArchivePath("\\abs"));
  CHECK_FALSE(IsSafeArchivePath("C:\\abs"));
  CHECK_FALSE(IsSafeArchivePath("../x"));
  CHECK_FALSE(IsSafeArchivePath("..\\x"));
  CHECK_FALSE(IsSafeArchivePath("a/../../b"));
}
