#pragma once

#include <windows.h>

#include <imgui.h>

#include <string>

#include "qpk/common/strings.h"
#include "qpk/preview/ipreview_provider.h"

namespace qpk::providers::shared {

// Human-readable byte size, B/KB/MB/GB.
inline std::wstring FormatByteSize(uint64_t bytes) {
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

// FILETIME epoch -> "YYYY-MM-DD HH:MM" local time; empty when conversion fails.
inline std::string FormatLocalTime(uint64_t filetime) {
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

// Everything a degraded / metadata card needs. No decoder state lives here.
struct InfoCard {
  std::wstring name;
  std::wstring extension;
  uint64_t size = 0;
  uint64_t mtime = 0;
  std::string status_line;  // muted line under the details row; may be empty
  std::string hint;        // bottom hint line; may be empty
};

// Centered card: badge, file name, size + modified time, status and hint.
// Pure ImGui drawing; safe to call from Render only.
inline void DrawInfoCard(ImDrawList* draw_list, const preview::Rect& content, const InfoCard& card) {
  const float center_x = content.x + content.w * 0.5f;
  const float icon = 96.0f;
  const float icon_top = content.y + content.h * 0.30f;
  ImFont* font = ImGui::GetFont();

  draw_list->AddRectFilled(ImVec2(center_x - icon * 0.5f, icon_top - icon * 0.5f),
                           ImVec2(center_x + icon * 0.5f, icon_top + icon * 0.5f),
                           IM_COL32(255, 255, 255, 12), 12.0f);
  draw_list->AddRect(ImVec2(center_x - icon * 0.5f, icon_top - icon * 0.5f),
                     ImVec2(center_x + icon * 0.5f, icon_top + icon * 0.5f),
                     IM_COL32(255, 255, 255, 28), 12.0f);

  const std::string badge_utf8 = WideToUtf8(card.extension.empty() ? L"FILE" : card.extension);
  const ImVec2 badge_size = font->CalcTextSizeA(18.0f, FLT_MAX, 0.0f, badge_utf8.c_str());
  draw_list->AddText(font, 18.0f, ImVec2(center_x - badge_size.x * 0.5f, icon_top - 9.0f),
                     IM_COL32(235, 238, 245, 220), badge_utf8.c_str());

  const std::string name_utf8 = WideToUtf8(card.name);
  const ImVec2 name_size = font->CalcTextSizeA(20.0f, content.w - 48.0f, 0.0f, name_utf8.c_str());
  draw_list->AddText(font, 20.0f,
                     ImVec2(center_x - name_size.x * 0.5f, icon_top + icon * 0.5f + 24.0f),
                     IM_COL32(240, 242, 248, 255), name_utf8.c_str());

  const std::string details = WideToUtf8(FormatByteSize(card.size)) + "   " + FormatLocalTime(card.mtime);
  const ImVec2 detail_size = font->CalcTextSizeA(14.0f, FLT_MAX, 0.0f, details.c_str());
  draw_list->AddText(font, 14.0f,
                     ImVec2(center_x - detail_size.x * 0.5f, icon_top + icon * 0.5f + 56.0f),
                     IM_COL32(160, 164, 176, 255), details.c_str());

  float cursor_y = icon_top + icon * 0.5f + 84.0f;
  if (!card.status_line.empty()) {
    const ImVec2 status_size = font->CalcTextSizeA(14.0f, FLT_MAX, 0.0f, card.status_line.c_str());
    draw_list->AddText(font, 14.0f, ImVec2(center_x - status_size.x * 0.5f, cursor_y),
                       IM_COL32(190, 170, 120, 230), card.status_line.c_str());
    cursor_y += 26.0f;
  }
  if (!card.hint.empty()) {
    const ImVec2 hint_size = font->CalcTextSizeA(13.0f, FLT_MAX, 0.0f, card.hint.c_str());
    draw_list->AddText(font, 13.0f,
                       ImVec2(center_x - hint_size.x * 0.5f, content.y + content.h - 40.0f),
                       IM_COL32(140, 144, 156, 220), card.hint.c_str());
  }
}

}  // namespace qpk::providers::shared
