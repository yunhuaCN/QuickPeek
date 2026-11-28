#include "metadata_provider.h"

#include <windows.h>

#include <cmath>
#include <cstdio>
#include <string>

namespace qpk::providers {
namespace {

std::wstring FormatSize(uint64_t bytes) {
  wchar_t buffer[64];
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

std::string FormatLocalTime(uint64_t filetime) {
  FILETIME ft{};
  ft.dwLowDateTime = static_cast<DWORD>(filetime & 0xFFFFFFFFu);
  ft.dwHighDateTime = static_cast<DWORD>(filetime >> 32);
  FILETIME local{};
  if (!FileTimeToLocalFileTime(&ft, &local)) return {};
  SYSTEMTIME st{};
  if (!FileTimeToSystemTime(&local, &st)) return {};
  char buffer[64];
  _snprintf_s(buffer, sizeof(buffer), _TRUNCATE, "%04u-%02u-%02u %02u:%02u", st.wYear, st.wMonth,
              st.wDay, st.wHour, st.wMinute);
  return buffer;
}

}  // namespace

bool MetadataProvider::CanHandle(const preview::PreviewRequest&) { return true; }

void MetadataProvider::Open(const preview::PreviewRequest& request, preview::IPreviewHost& host) {
  host_ = &host;
  name_ = request.display_name;
  extension_ = request.extension;
  size_ = request.size;
  mtime_ = request.mtime;
  host.SetStatus(FormatSize(size_), 1.0f);
}

void MetadataProvider::Render(ImDrawList* draw_list, const preview::Rect& content) {
  const float center_x = content.x + content.w * 0.5f;
  const float icon = 96.0f;
  const float icon_top = content.y + content.h * 0.32f;

  draw_list->AddRectFilled(ImVec2(center_x - icon * 0.5f, icon_top - icon * 0.5f),
                           ImVec2(center_x + icon * 0.5f, icon_top + icon * 0.5f),
                           IM_COL32(255, 255, 255, 12), 12.0f);
  draw_list->AddRect(ImVec2(center_x - icon * 0.5f, icon_top - icon * 0.5f),
                     ImVec2(center_x + icon * 0.5f, icon_top + icon * 0.5f),
                     IM_COL32(255, 255, 255, 28), 12.0f);

  ImFont* font = ImGui::GetFont();
  const std::wstring badge = extension_.empty() ? L"FILE" : extension_;
  const std::string badge_utf8 = WideToUtf8(badge);
  const ImVec2 badge_size = font->CalcTextSizeA(18.0f, FLT_MAX, 0.0f, badge_utf8.c_str());
  draw_list->AddText(font, 18.0f, ImVec2(center_x - badge_size.x * 0.5f, icon_top - 9.0f),
                     IM_COL32(235, 238, 245, 220), badge_utf8.c_str());

  const ImVec2 name_size = font->CalcTextSizeA(20.0f, content.w - 48.0f, 0.0f,
                                               WideToUtf8(name_).c_str());
  draw_list->AddText(font, 20.0f, ImVec2(center_x - name_size.x * 0.5f, icon_top + icon * 0.5f + 24.0f),
                     IM_COL32(240, 242, 248, 255), WideToUtf8(name_).c_str());

  const std::string details = WideToUtf8(FormatSize(size_)) + "   " + FormatLocalTime(mtime_);
  const ImVec2 detail_size = font->CalcTextSizeA(14.0f, FLT_MAX, 0.0f, details.c_str());
  draw_list->AddText(font, 14.0f,
                     ImVec2(center_x - detail_size.x * 0.5f, icon_top + icon * 0.5f + 56.0f),
                     IM_COL32(160, 164, 176, 255), details.c_str());

  const std::string hint = WideToUtf8(L"暂不支持预览该格式 · 可用默认应用打开");
  const ImVec2 hint_size = font->CalcTextSizeA(13.0f, FLT_MAX, 0.0f, hint.c_str());
  draw_list->AddText(font, 13.0f,
                     ImVec2(center_x - hint_size.x * 0.5f, content.y + content.h - 40.0f),
                     IM_COL32(140, 144, 156, 220), hint.c_str());
}

void MetadataProvider::Close() { host_ = nullptr; }

}  // namespace qpk::providers
