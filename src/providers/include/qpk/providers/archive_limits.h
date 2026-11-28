#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace qpk::providers {

// Zip-bomb and path-traversal guards. A public entry point over pure functions
// so archive handling can be tested without touching the file system.
struct ArchiveLimits {
  uint64_t max_entries = 100000ull;
  uint64_t max_total_uncompressed = 2ull * 1024 * 1024 * 1024;
  uint64_t max_single_uncompressed = 512ull * 1024 * 1024;
  uint64_t max_compression_ratio = 100ull;  // uncompressed / compressed
};

enum class ArchiveVerdict : int32_t {
  Ok = 0,
  EntryCountExceeded = 1,
  TotalSizeExceeded = 2,
  SingleFileTooLarge = 3,
  CompressionRatioExceeded = 4,
  PathTraversal = 5,
};

struct ArchiveEntryMeta {
  std::string path;  // archive-internal path, forward or back slashes
  uint64_t compressed_size = 0;
  uint64_t uncompressed_size = 0;
  bool is_directory = false;
};

// Evaluates one entry against the limits plus the running totals of the entries
// already accepted. Directory entries only contribute to the entry count: size,
// compression ratio and running-total checks are skipped for them; the path
// safety check still applies because a directory name can itself traverse.
//
// Deterministic check order (first failure wins):
//   1. entry count     - accepted_entries + 1 >= max_entries   -> EntryCountExceeded
//   2. single file size- uncompressed_size > max_single_uncompressed -> SingleFileTooLarge
//   3. path safety     - unsafe internal path                  -> PathTraversal
//   4. compression ratio - compressed>0 and uncompressed/compressed
//                         > max_compression_ratio               -> CompressionRatioExceeded
//   5. running total  - accepted_bytes + uncompressed_size
//                         > max_total_uncompressed               -> TotalSizeExceeded
ArchiveVerdict CheckArchiveEntry(const ArchiveEntryMeta& entry, const ArchiveLimits& limits,
                                 uint64_t accepted_entries, uint64_t accepted_bytes);

// Rejects empty paths, absolute paths (leading `/` or `\`), drive letters
// (`C:`) and any `..` segment separated by `/` or `\`. Relative paths such as
// `a/b/c.txt` and `a\b\c.txt` are accepted.
bool IsSafeArchivePath(std::string_view entry_path);

}  // namespace qpk::providers
