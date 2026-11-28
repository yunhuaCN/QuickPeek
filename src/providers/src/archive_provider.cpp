#include "archive_provider.h"

#include <windows.h>

#include <algorithm>

#include "provider_shared.h"
#include "qpk/common/strings.h"
#include "qpk/providers/archive_limits.h"
#include "qpk/providers/factories.h"

#if defined(QPK_HAVE_LIBARCHIVE)
#include <archive.h>
#include <archive_entry.h>
#endif

namespace qpk::providers {
namespace {

constexpr const wchar_t* kExtensions[] = {
    L"zip", L"rar", L"7z", L"tar", L"gz",   L"tgz",
    L"bz2", L"tbz2", L"xz", L"txz", L"zst", L"cab",
};

bool Matches(const std::wstring& extension) {
  for (const wchar_t* candidate : kExtensions) {
    if (IEquals(extension, candidate)) return true;
  }
  return false;
}

std::string BaseName(std::string_view path) {
  const size_t sep = path.find_last_of("/\\");
  return std::string(sep == std::string_view::npos ? path : path.substr(sep + 1));
}

int PathDepth(std::string_view path) {
  int depth = 0;
  for (const char ch : path) {
    if (ch == '/' || ch == '\\') ++depth;
  }
  return depth;
}

#if defined(QPK_HAVE_LIBARCHIVE)

struct ArchiveReadContext {
  HANDLE handle;
  std::vector<uint8_t> chunk;
};

la_ssize_t ArchiveReadCb(struct archive*, void* client_data, const void** buffer) {
  auto* context = static_cast<ArchiveReadContext*>(client_data);
  DWORD read = 0;
  if (!ReadFile(context->handle, context->chunk.data(),
                static_cast<DWORD>(context->chunk.size()), &read, nullptr)) {
    return -1;
  }
  *buffer = context->chunk.data();
  return static_cast<la_ssize_t>(read);
}

la_int64_t ArchiveSkipCb(struct archive*, void* client_data, la_int64_t request) {
  auto* context = static_cast<ArchiveReadContext*>(client_data);
  LARGE_INTEGER move{};
  move.QuadPart = request;
  const DWORD low = SetFilePointer(context->handle, move.LowPart, &move.HighPart, FILE_CURRENT);
  if (low == INVALID_SET_FILE_POINTER) return -1;
  return request;
}

la_int64_t ArchiveSeekCb(struct archive*, void* client_data, la_int64_t offset, int whence) {
  auto* context = static_cast<ArchiveReadContext*>(client_data);
  DWORD method = FILE_BEGIN;
  if (whence == SEEK_CUR) {
    method = FILE_CURRENT;
  } else if (whence == SEEK_END) {
    method = FILE_END;
  }
  LARGE_INTEGER move{};
  move.QuadPart = offset;
  const DWORD low = SetFilePointer(context->handle, move.LowPart, &move.HighPart, method);
  if (low == INVALID_SET_FILE_POINTER && GetLastError() != NO_ERROR) return -1;
  LARGE_INTEGER now{};
  now.LowPart = low;
  now.HighPart = move.HighPart;
  return now.QuadPart;
}

int ArchiveCloseCb(struct archive*, void*) { return ARCHIVE_OK; }

#endif  // QPK_HAVE_LIBARCHIVE

}  // namespace

ArchiveProvider::ArchiveProvider() = default;

ArchiveProvider::~ArchiveProvider() { Close(); }

bool ArchiveProvider::CanHandle(const preview::PreviewRequest& request) { return Matches(request.extension); }

void ArchiveProvider::Open(const preview::PreviewRequest& request, preview::IPreviewHost& host) {
  Close();
  host_ = &host;
  seq_ = request.seq;
  name_ = request.display_name;
  extension_ = request.extension;
  size_ = request.size;
  mtime_ = request.mtime;

#if defined(QPK_HAVE_LIBARCHIVE)
  OpenArchive(request.file);
#else
  // Compile-time degradation: claim the extension, show the container metadata.
  degraded_ = true;
  host.SetContentSize(640.0f, 480.0f);
  host.SetStatus(L"未启用压缩包组件", 0.0f);
#endif
}

#if defined(QPK_HAVE_LIBARCHIVE)

void ArchiveProvider::OpenArchive(HANDLE file) {
  struct archive* a = archive_read_new();
  if (a == nullptr) {
    host_->ReportError(ErrorCode::OutOfMemory, L"压缩包解码器初始化失败");
    return;
  }

  archive_read_support_format_zip(a);
  archive_read_support_format_rar(a);
  archive_read_support_format_rar5(a);
  archive_read_support_format_7zip(a);
  archive_read_support_format_tar(a);
  archive_read_support_filter_gzip(a);
  archive_read_support_filter_bzip2(a);
  archive_read_support_filter_xz(a);
  archive_read_support_filter_zstd(a);

  auto* context = new ArchiveReadContext{file, std::vector<uint8_t>(64ull * 1024)};
  const int open_result = archive_read_open2(a, context, nullptr, &ArchiveReadCb,
                                            &ArchiveSkipCb, &ArchiveSeekCb, &ArchiveCloseCb);
  if (open_result != ARCHIVE_OK) {
    host_->ReportError(ErrorCode::CorruptFile, L"压缩包打开失败");
    archive_read_free(a);
    delete context;
    return;
  }

  archive_ = a;
  read_context_ = context;

  const ArchiveLimits limits;
  while (true) {
    struct archive_entry* entry = nullptr;
    const int next = archive_read_next_header(a, &entry);
    if (next == ARCHIVE_EOF) break;
    if (next < ARCHIVE_OK) {
      host_->ReportError(ErrorCode::CorruptFile, L"压缩包条目读取失败");
      break;
    }

    const char* path_utf8 = archive_entry_pathname_utf8(entry);
    if (path_utf8 == nullptr) path_utf8 = archive_entry_pathname(entry);
    if (path_utf8 == nullptr) path_utf8 = "";

    ArchiveEntryMeta meta;
    meta.path = path_utf8;
    meta.compressed_size = static_cast<uint64_t>(archive_entry_comp_size(entry));
    meta.uncompressed_size = static_cast<uint64_t>(archive_entry_size(entry));
    meta.is_directory = archive_entry_isdir(entry) ||
                        archive_entry_filetype(entry) == AE_IFDIR;

    const ArchiveVerdict verdict =
        CheckArchiveEntry(meta, limits, accepted_entries_, accepted_bytes_);
    if (verdict != ArchiveVerdict::Ok) {
      switch (verdict) {
        case ArchiveVerdict::EntryCountExceeded:
          host_->ReportError(ErrorCode::TooLarge, L"条目数量超出安全上限");
          break;
        case ArchiveVerdict::TotalSizeExceeded:
          host_->ReportError(ErrorCode::TooLarge, L"解压后总大小超出安全上限");
          break;
        case ArchiveVerdict::SingleFileTooLarge:
          host_->ReportError(ErrorCode::TooLarge, L"单个文件超出安全上限");
          break;
        case ArchiveVerdict::CompressionRatioExceeded:
          host_->ReportError(ErrorCode::TooLarge, L"压缩比异常");
          break;
        case ArchiveVerdict::PathTraversal:
          host_->ReportError(ErrorCode::CorruptFile, L"包含不安全路径");
          break;
        default:
          break;
      }
      break;
    }

    if (archive_entry_is_encrypted(entry)) {
      host_->ReportError(ErrorCode::PasswordProtected, L"压缩包已加密");
      break;
    }

    Entry out;
    out.name = BaseName(meta.path);
    out.uncompressed_size = meta.uncompressed_size;
    out.is_directory = meta.is_directory;
    out.depth = PathDepth(meta.path);
    entries_.push_back(std::move(out));

    ++accepted_entries_;
    if (!meta.is_directory) accepted_bytes_ += meta.uncompressed_size;
  }

  if (host_ != nullptr) {
    host_->SetStatus(std::to_wstring(entries_.size()) + L" 项", 1.0f);
    host_->RequestRepaint();
  }
}

void ArchiveProvider::CloseArchive() {
  if (archive_ != nullptr) {
    archive_read_free(static_cast<struct archive*>(archive_));
    archive_ = nullptr;
  }
  if (read_context_ != nullptr) {
    delete static_cast<ArchiveReadContext*>(read_context_);
    read_context_ = nullptr;
  }
}

#endif  // QPK_HAVE_LIBARCHIVE

void ArchiveProvider::Render(ImDrawList* draw_list, const preview::Rect& content) {
  if (degraded_) {
    shared::InfoCard card;
    card.name = name_;
    card.extension = extension_;
    card.size = size_;
    card.mtime = mtime_;
    card.status_line = "压缩包预览需要可选组件";
    card.hint = "暂不支持预览该格式 · 可用默认应用打开";
    shared::DrawInfoCard(draw_list, content, card);
    return;
  }

  ImFont* font = ImGui::GetFont();
  const float row_height = 22.0f;
  float y = content.y + 16.0f;

  if (entries_.empty()) {
    const std::string hint = "压缩包为空，或内容无法读取";
    const ImVec2 hint_size = font->CalcTextSizeA(14.0f, FLT_MAX, 0.0f, hint.c_str());
    draw_list->AddText(font, 14.0f,
                       ImVec2(content.x + (content.w - hint_size.x) * 0.5f,
                              content.y + content.h * 0.5f),
                       IM_COL32(160, 164, 176, 220), hint.c_str());
    return;
  }

  const size_t visible = std::min(entries_.size(),
                                  static_cast<size_t>((content.h - 32.0f) / row_height));
  for (size_t i = 0; i < visible; ++i) {
    const Entry& entry = entries_[i];
    std::string label = entry.name;
    if (entry.is_directory) label += "/";
    if (entry.depth > 3) label += "  · 嵌套过深";

    draw_list->AddText(font, 14.0f, ImVec2(content.x + 24.0f, y),
                       IM_COL32(220, 224, 232, 235), label.c_str());

    if (!entry.is_directory) {
      const std::string size_text = WideToUtf8(shared::FormatByteSize(entry.uncompressed_size));
      const ImVec2 size_size = font->CalcTextSizeA(14.0f, FLT_MAX, 0.0f, size_text.c_str());
      draw_list->AddText(font, 14.0f,
                         ImVec2(content.x + content.w - 24.0f - size_size.x, y),
                         IM_COL32(150, 154, 166, 220), size_text.c_str());
    }
    y += row_height;
  }
}

bool ArchiveProvider::OnInput(const preview::InputEvent&) { return false; }

void ArchiveProvider::Close() {
#if defined(QPK_HAVE_LIBARCHIVE)
  CloseArchive();
#endif
  entries_.clear();
  accepted_entries_ = 0;
  accepted_bytes_ = 0;
  host_ = nullptr;
}

preview::ProviderPtr CreateArchiveProvider() { return std::make_unique<ArchiveProvider>(); }

}  // namespace qpk::providers
