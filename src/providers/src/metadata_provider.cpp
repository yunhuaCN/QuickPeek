#include "metadata_provider.h"

#include <windows.h>

#include <cstdio>
#include <string>

#include "qpk/common/strings.h"

namespace qpk::providers {
namespace {

std::wstring FormatSize(uint64_t bytes) {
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
  return buffer;
}

std::wstring FormatLocalTime(uint64_t filetime) {
  FILETIME ft{};
  ft.dwLowDateTime = static_cast<DWORD>(filetime & 0xFFFFFFFFu);
  ft.dwHighDateTime = static_cast<DWORD>(filetime >> 32);
  FILETIME local{};
  if (!FileTimeToLocalFileTime(&ft, &local)) return L"";
  SYSTEMTIME st{};
  if (!FileTimeToSystemTime(&local, &st)) return L"";
  wchar_t buffer[32]{};
  swprintf_s(buffer, L"%04u-%02u-%02u %02u:%02u", st.wYear, st.wMonth, st.wDay,
             st.wHour, st.wMinute);
  return buffer;
}

std::wstring FormatAttributes(DWORD attributes) {
  std::wstring out;
  if (attributes & FILE_ATTRIBUTE_READONLY) out += L"只读 ";
  if (attributes & FILE_ATTRIBUTE_HIDDEN) out += L"隐藏 ";
  if (attributes & FILE_ATTRIBUTE_SYSTEM) out += L"系统 ";
  if (out.empty()) out = L"常规";
  return out;
}

}  // namespace

bool MetadataProvider::CanHandle(const preview::PreviewRequest&) { return true; }

void MetadataProvider::Open(const preview::PreviewRequest& request,
                             preview::IPreviewHost& host) {
  host_ = &host;
  name_ = request.display_name;
  extension_ = request.extension;
  size_ = request.size;
  mtime_ = request.mtime;
  attributes_ = 0;

  if (request.file != nullptr) {
    BY_HANDLE_FILE_INFORMATION info{};
    if (GetFileInformationByHandle(request.file, &info)) {
      attributes_ = info.dwFileAttributes;
    }
  }
  host.SetStatus(FormatSize(size_), 1.0f);
}

void MetadataProvider::Render(ImDrawList* draw_list, const preview::Rect& content) {
  const float center_x = content.x + content.w * 0.5f;
  const float icon = 88.0f;
  const float icon_top = content.y + 110.0f;

  draw_list->AddRectFilled(ImVec2(center_x - icon * 0.5f, icon_top - icon * 0.5f),
                           ImVec2(center_x + icon * 0.5f, icon_top + icon * 0.5f),
                           IM_COL32(255, 255, 255, 12), 12.0f);
  draw_list->AddRect(ImVec2(center_x - icon * 0.5f, icon_top - icon * 0.5f),
                     ImVec2(center_x + icon * 0.5f, icon_top + icon * 0.5f),
                     IM_COL32(255, 255, 255, 28), 12.0f);

  ImFont* font = ImGui::GetFont();
  const std::wstring badge = extension_.empty() ? L"FILE" : extension_;
  const std::string badge_utf8 = qpk::WideToUtf8(badge);
  const ImVec2 badge_size = font->CalcTextSizeA(18.0f, FLT_MAX, 0.0f, badge_utf8.c_str());
  draw_list->AddText(font, 18.0f,
                     ImVec2(center_x - badge_size.x * 0.5f, icon_top - 9.0f),
                     IM_COL32(235, 238, 245, 220), badge_utf8.c_str());

  const ImVec2 name_size = font->CalcTextSizeA(20.0f, content.w - 64.0f, 0.0f,
                                               qpk::WideToUtf8(name_).c_str());
  draw_list->AddText(font, 20.0f,
                     ImVec2(center_x - name_size.x * 0.5f, icon_top + icon * 0.5f + 22.0f),
                     IM_COL32(240, 242, 248, 255), qpk::WideToUtf8(name_).c_str());

  struct Row {
    const wchar_t* label;
    std::wstring value;
  };
  const Row rows[] = {
      {L"类型", extension_.empty() ? L"无扩展名" : extension_},
      {L"大小", FormatSize(size_)},
      {L"修改时间", FormatLocalTime(mtime_)},
      {L"属性", FormatAttributes(attributes_)},
  };

  float row_y = icon_top + icon * 0.5f + 56.0f;
  constexpr float kRowHeight = 24.0f;
  const float label_x = center_x - 150.0f;
  const float value_x = center_x - 60.0f;
  for (const Row& row : rows) {
    draw_list->AddText(font, 13.0f, ImVec2(label_x, row_y),
                       IM_COL32(140, 144, 156, 255),
                       qpk::WideToUtf8(row.label).c_str());
    draw_list->AddText(font, 13.0f, ImVec2(value_x, row_y),
                       IM_COL32(210, 214, 224, 255),
                       qpk::WideToUtf8(row.value).c_str());
    row_y += kRowHeight;
  }

  const std::string hint = qpk::WideToUtf8(L"暂不支持预览该格式 · 可用默认应用打开");
  const ImVec2 hint_size = font->CalcTextSizeA(13.0f, FLT_MAX, 0.0f, hint.c_str());
  draw_list->AddText(font, 13.0f,
                     ImVec2(center_x - hint_size.x * 0.5f, content.y + content.h - 36.0f),
                     IM_COL32(140, 144, 156, 220), hint.c_str());
}

void MetadataProvider::Close() { host_ = nullptr; }

preview::ProviderPtr CreateMetadataProvider() {
  return std::make_unique<MetadataProvider>();
}

}  // namespace qpk::providers
