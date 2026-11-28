#include "qpk/providers/archive_limits.h"

#include <cctype>
#include <cstdint>

namespace qpk::providers {
namespace {

bool IsDrivePrefix(std::string_view path) {
  // `C:` style drive letter; second char must be a colon.
  return path.size() >= 2 && std::isalpha(static_cast<unsigned char>(path[0])) && path[1] == ':';
}

bool ContainsParentSegment(std::string_view path) {
  size_t start = 0;
  while (start <= path.size()) {
    const size_t sep = path.find_first_of("/\\", start);
    const size_t end = (sep == std::string_view::npos) ? path.size() : sep;
    const std::string_view segment = path.substr(start, end - start);
    if (segment == "..") return true;
    start = end + 1;
    if (sep == std::string_view::npos) break;
  }
  return false;
}

}  // namespace

bool IsSafeArchivePath(std::string_view entry_path) {
  if (entry_path.empty()) return false;
  if (entry_path.front() == '/' || entry_path.front() == '\\') return false;
  if (IsDrivePrefix(entry_path)) return false;
  if (ContainsParentSegment(entry_path)) return false;
  return true;
}

ArchiveVerdict CheckArchiveEntry(const ArchiveEntryMeta& entry, const ArchiveLimits& limits,
                                 uint64_t accepted_entries, uint64_t accepted_bytes) {
  // 1. Entry count: directories count the same way regular files do.
  if (accepted_entries + 1 >= limits.max_entries) {
    return ArchiveVerdict::EntryCountExceeded;
  }

  // Directory entries carry no payload: size/ratio/total checks are skipped.
  if (!entry.is_directory) {
    // 2. Single file size.
    if (entry.uncompressed_size > limits.max_single_uncompressed) {
      return ArchiveVerdict::SingleFileTooLarge;
    }
  }

  // 3. Path safety still applies to directory names.
  if (!IsSafeArchivePath(entry.path)) {
    return ArchiveVerdict::PathTraversal;
  }

  if (!entry.is_directory) {
    // 4. Compression ratio, compared as integers to avoid floating point:
    //    uncompressed / compressed > ratio  <=>  uncompressed > compressed * ratio.
    if (entry.compressed_size > 0 && limits.max_compression_ratio > 0) {
      const uint64_t ratio = limits.max_compression_ratio;
      const uint64_t product =
          (entry.compressed_size > UINT64_MAX / ratio) ? UINT64_MAX : entry.compressed_size * ratio;
      if (entry.uncompressed_size > product) {
        return ArchiveVerdict::CompressionRatioExceeded;
      }
    }

    // 5. Running total, guarded against addition overflow.
    if (accepted_bytes > limits.max_total_uncompressed ||
        entry.uncompressed_size > limits.max_total_uncompressed - accepted_bytes) {
      return ArchiveVerdict::TotalSizeExceeded;
    }
  }

  return ArchiveVerdict::Ok;
}

}  // namespace qpk::providers
