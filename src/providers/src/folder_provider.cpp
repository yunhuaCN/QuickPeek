#include "folder_provider.h"

#include <windows.h>
#include <winternl.h>

#include <algorithm>
#include <cmath>

#include "qpk/common/error_code.h"
#include "qpk/common/strings.h"

namespace qpk::providers {
namespace {

constexpr size_t kMaxListed = 200;
constexpr uint64_t kMaxEntries = 100000;
constexpr float kRowHeight = 24.0f;

typedef NTSTATUS(NTAPI* NtQueryDirectoryFileFn)(HANDLE, HANDLE, PVOID, PVOID, PVOID,
                                                PVOID, ULONG, FILE_INFORMATION_CLASS,
                                                BOOLEAN, PUNICODE_STRING, BOOLEAN);

typedef struct _FILE_BOTH_DIR_INFORMATION_QPK {
  ULONG NextEntryOffset;
  ULONG FileIndex;
  LARGE_INTEGER CreationTime;
  LARGE_INTEGER LastAccessTime;
  LARGE_INTEGER LastWriteTime;
  LARGE_INTEGER ChangeTime;
  LARGE_INTEGER EndOfFile;
  LARGE_INTEGER AllocationSize;
  ULONG FileAttributes;
  ULONG FileNameLength;
  ULONG EaSize;
  WCHAR FileName[1];
} FILE_BOTH_DIR_INFORMATION_QPK;

constexpr ULONG kFileBothDirectoryInformation = 3;
constexpr LONG kStatusNoMoreFiles = static_cast<LONG>(0x8000000A);

std::string FormatSize(uint64_t bytes) {
  wchar_t buffer[64]{};
  if (bytes < 1024) {
    swprintf_s(buffer, L"%llu B", static_cast<unsigned long long>(bytes));
  } else if (bytes < 1024ull * 1024) {
    swprintf_s(buffer, L"%.1f KB", static_cast<double>(bytes) / 1024.0);
  } else if (bytes < 1024ull * 1024 * 1024) {
    swprintf_s(buffer, L"%.1f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
  } else {
    swprintf_s(buffer, L"%.2f GB", static_cast<double>(bytes) / (1024.0 * 1024.0 * 1024.0));
  }
  return qpk::WideToUtf8(buffer);
}

std::string FormatTime(uint64_t filetime) {
  FILETIME ft{};
  ft.dwLowDateTime = static_cast<DWORD>(filetime & 0xFFFFFFFFu);
  ft.dwHighDateTime = static_cast<DWORD>(filetime >> 32);
  FILETIME local{};
  if (!FileTimeToLocalFileTime(&ft, &local)) return {};
  SYSTEMTIME st{};
  if (!FileTimeToSystemTime(&local, &st)) return {};
  char buffer[32]{};
  _snprintf_s(buffer, sizeof(buffer), _TRUNCATE, "%04u-%02u-%02u %02u:%02u", st.wYear,
              st.wMonth, st.wDay, st.wHour, st.wMinute);
  return buffer;
}

bool IsDirectoryHandle(HANDLE file) {
  FILE_ATTRIBUTE_TAG_INFO info{};
  if (!GetFileInformationByHandleEx(file, FileAttributeTagInfo, &info, sizeof(info))) {
    return false;
  }
  return (info.FileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

}  // namespace

bool FolderProvider::CanHandle(const preview::PreviewRequest& request) {
  return request.extension.empty() && request.size == 0;
}

void FolderProvider::Open(const preview::PreviewRequest& request,
                           preview::IPreviewHost& host) {
  Close();
  host_ = &host;
  seq_ = request.seq;

  if (request.file == nullptr) {
    host.ReportError(qpk::ErrorCode::CorruptFile, L"缺少文件句柄");
    return;
  }
  if (!IsDirectoryHandle(request.file)) {
    host.ReportError(qpk::ErrorCode::UnsupportedFormat, L"不是文件夹");
    return;
  }

  HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
  auto query = reinterpret_cast<NtQueryDirectoryFileFn>(
      ntdll != nullptr ? GetProcAddress(ntdll, "NtQueryDirectoryFile") : nullptr);
  if (query == nullptr) {
    host.ReportError(qpk::ErrorCode::Unknown, L"无法枚举文件夹");
    return;
  }

  std::vector<uint8_t> buffer(16 * 1024);
  BOOLEAN restart = TRUE;
  truncated_ = false;

  while (!truncated_) {
    IO_STATUS_BLOCK iosb{};
    const NTSTATUS status = query(request.file, nullptr, nullptr, nullptr, &iosb,
                                 buffer.data(), static_cast<ULONG>(buffer.size()),
                                 static_cast<FILE_INFORMATION_CLASS>(kFileBothDirectoryInformation),
                                 FALSE, nullptr, restart);
    restart = FALSE;
    if (status != 0 && status != kStatusNoMoreFiles) break;

    auto* info = reinterpret_cast<FILE_BOTH_DIR_INFORMATION_QPK*>(buffer.data());
    while (info != nullptr) {
      const std::wstring name(info->FileName, info->FileNameLength / sizeof(wchar_t));
      if (name != L"." && name != L"..") {
        FolderEntry entry;
        entry.name = name;
        entry.size = static_cast<uint64_t>(info->EndOfFile.QuadPart);
        entry.mtime = static_cast<uint64_t>(info->LastWriteTime.QuadPart);
        entry.is_directory = (info->FileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        total_size_ += entry.size;
        if (entries_.size() < kMaxListed) entries_.push_back(std::move(entry));
      }
      ++total_count_;
      if (total_count_ > kMaxEntries) {
        truncated_ = true;
        break;
      }
      if (info->NextEntryOffset == 0) break;
      info = reinterpret_cast<FILE_BOTH_DIR_INFORMATION_QPK*>(
          reinterpret_cast<uint8_t*>(info) + info->NextEntryOffset);
    }
    if (status == kStatusNoMoreFiles) break;
  }

  if (request.seq != seq_) return;
  host.SetStatus(std::to_wstring(total_count_) + L" 项 · " +
                     qpk::Utf8ToWide(FormatSize(total_size_)),
                 1.0f);
  host.RequestRepaint();
}

void FolderProvider::Render(ImDrawList* draw_list, const preview::Rect& content) {
  if (host_ == nullptr) return;
  ImFont* font = ImGui::GetFont();
  constexpr float kPad = 16.0f;

  if (entries_.empty()) {
    draw_list->AddText(font, 14.0f, ImVec2(content.x + kPad, content.y + kPad),
                       IM_COL32(160, 164, 176, 255), "空文件夹");
    return;
  }

  const int total = static_cast<int>(entries_.size());
  const int visible = static_cast<int>(std::ceil(content.h / kRowHeight)) + 2;
  int first = static_cast<int>(scroll_y_ / kRowHeight);
  first = std::clamp(first, 0, std::max(0, total - 1));

  draw_list->PushClipRect(ImVec2(content.x, content.y),
                          ImVec2(content.x + content.w, content.y + content.h), true);

  for (int i = first; i < std::min(total, first + visible); ++i) {
    const FolderEntry& entry = entries_[static_cast<size_t>(i)];
    const float y = content.y + static_cast<float>(i - first) * kRowHeight;

    const std::string badge = entry.is_directory ? "[D]" : "   ";
    draw_list->AddText(font, 14.0f, ImVec2(content.x + kPad, y + 4.0f),
                       IM_COL32(120, 124, 136, 255), badge.c_str());

    draw_list->AddText(font, 14.0f, ImVec2(content.x + kPad + 36.0f, y + 4.0f),
                       IM_COL32(230, 232, 236, 255),
                       qpk::WideToUtf8(entry.name).c_str());

    const std::string size_text = FormatSize(entry.size);
    const ImVec2 size_size = font->CalcTextSizeA(13.0f, FLT_MAX, 0.0f, size_text.c_str());
    draw_list->AddText(font, 13.0f,
                       ImVec2(content.x + content.w - kPad - size_size.x - 110.0f, y + 5.0f),
                       IM_COL32(160, 164, 176, 255), size_text.c_str());

    const std::string time_text = FormatTime(entry.mtime);
    draw_list->AddText(font, 13.0f,
                       ImVec2(content.x + content.w - kPad - 90.0f, y + 5.0f),
                       IM_COL32(140, 144, 156, 255), time_text.c_str());
  }

  draw_list->PopClipRect();
}

bool FolderProvider::OnInput(const preview::InputEvent& event) {
  if (host_ == nullptr) return false;
  if (event.type == preview::InputEvent::Type::MouseWheel) {
    const double max_scroll =
        std::max(0.0, static_cast<double>(entries_.size()) * kRowHeight - 200.0);
    scroll_y_ -= static_cast<double>(event.wheel) * kRowHeight * 3.0;
    scroll_y_ = std::clamp(scroll_y_, 0.0, max_scroll);
    host_->RequestRepaint();
    return true;
  }
  return false;
}

void FolderProvider::Close() {
  entries_.clear();
  total_count_ = 0;
  total_size_ = 0;
  truncated_ = false;
  scroll_y_ = 0.0;
  host_ = nullptr;
}

preview::ProviderPtr CreateFolderProvider() {
  return std::make_unique<FolderProvider>();
}

}  // namespace qpk::providers
