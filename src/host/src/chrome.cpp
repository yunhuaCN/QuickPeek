#include "chrome.h"

#include <algorithm>

#include "qpk/common/error_code.h"
#include "qpk/common/strings.h"

namespace qpk::host {
namespace {

const char* KindLabel(preview::ContentKind kind) {
  switch (kind) {
    case preview::ContentKind::Image: return "IMG";
    case preview::ContentKind::Text: return "TXT";
    case preview::ContentKind::Pdf: return "PDF";
    case preview::ContentKind::Video: return "VID";
    case preview::ContentKind::Audio: return "AUD";
    case preview::ContentKind::Archive: return "ZIP";
    case preview::ContentKind::Font: return "FONT";
    case preview::ContentKind::Folder: return "DIR";
    case preview::ContentKind::Office: return "OFF";
    case preview::ContentKind::MetadataOnly: return "FILE";
    default: return "FILE";
  }
}

struct Theme {
  ImU32 text;
  ImU32 secondary;
  ImU32 strip;
  ImU32 panel;
  ImU32 panel_border;
  ImU32 badge;
};

Theme DarkTheme() {
  return {IM_COL32(236, 239, 246, 255), IM_COL32(150, 156, 170, 255),
          IM_COL32(255, 255, 255, 12),  IM_COL32(30, 30, 37, 225),
          IM_COL32(255, 255, 255, 24),  IM_COL32(90, 120, 200, 220)};
}

Theme LightTheme() {
  return {IM_COL32(28, 30, 36, 255),  IM_COL32(105, 110, 122, 255),
          IM_COL32(0, 0, 0, 10),      IM_COL32(246, 247, 250, 235),
          IM_COL32(0, 0, 0, 20),      IM_COL32(70, 110, 190, 220)};
}

}  // namespace

ImRect Chrome::ContentRect(const ImVec2& viewport) const {
  return ImRect(0.0f, kTitleHeight, viewport.x, viewport.y - kStatusHeight);
}

void Chrome::Draw(const ChromeState& state, const ChromeActions& actions) {
  ImGuiViewport* vp = ImGui::GetMainViewport();
  const ImVec2 size = vp->Size;
  const Theme theme = state.dark ? DarkTheme() : LightTheme();

  ImGui::SetNextWindowPos(vp->Pos);
  ImGui::SetNextWindowSize(size);
  const ImGuiWindowFlags flags =
      ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings |
      ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoCollapse;
  ImGui::Begin("qpk_chrome", nullptr, flags);
  ImDrawList* dl = ImGui::GetWindowDrawList();

  // ---- Title bar -----------------------------------------------------------
  dl->AddRectFilled(ImVec2(0, 0), ImVec2(size.x, kTitleHeight), theme.strip);

  const float badge_x = 14.0f;
  const float badge_y = (kTitleHeight - 24.0f) * 0.5f;
  dl->AddRectFilled(ImVec2(badge_x, badge_y), ImVec2(badge_x + 24.0f, badge_y + 24.0f),
                     theme.badge, 6.0f);
  dl->AddText(ImVec2(badge_x + 5.0f, badge_y + 7.0f), theme.text, KindLabel(state.kind));

  const std::string name = WideToUtf8(qpk::MiddleEllipsis(state.file_name, 42));
  dl->AddText(ImVec2(badge_x + 36.0f, 8.0f), theme.text, name.c_str());
  const std::string sub = WideToUtf8(qpk::MiddleEllipsis(state.file_name, 60));
  dl->AddText(ImVec2(badge_x + 36.0f, 27.0f), theme.secondary, sub.c_str());

  struct ActionButton {
    const char* label;
    std::function<void()> action;
  };
  const ActionButton buttons[] = {
      {"打开", actions.on_open_default}, {"复制路径", actions.on_copy_path},
      {"定位", actions.on_show_folder}, {"关闭", actions.on_close},
  };
  constexpr float kButtonW = 78.0f;
  constexpr float kButtonH = 24.0f;
  constexpr float kGap = 8.0f;
  float bx = size.x - 14.0f - kButtonW;
  for (const auto& button : buttons) {
    ImGui::SetCursorPos(ImVec2(bx, (kTitleHeight - kButtonH) * 0.5f));
    if (button.action && ImGui::Button(button.label, ImVec2(kButtonW, kButtonH))) {
      button.action();
    }
    bx -= kButtonW + kGap;
  }

  // ---- Status bar ----------------------------------------------------------
  dl->AddRectFilled(ImVec2(0, size.y - kStatusHeight), ImVec2(size.x, size.y), theme.strip);
  const std::string status = WideToUtf8(state.status);
  dl->AddText(ImVec2(14.0f, size.y - kStatusHeight + 8.0f), theme.secondary, status.c_str());
  if (!state.right_status.empty()) {
    const std::string right = WideToUtf8(state.right_status);
    const ImVec2 rs = ImGui::CalcTextSize(right.c_str());
    dl->AddText(ImVec2(size.x - 14.0f - rs.x, size.y - kStatusHeight + 8.0f), theme.secondary,
                right.c_str());
  }

  const ImRect content = ContentRect(size);

  // ---- Error card ----------------------------------------------------------
  if (state.has_error) {
    const ErrorPresentation presentation = GetErrorPresentation(state.error_code, true);
    const float card_w = std::min(420.0f, size.x - 80.0f);
    const float card_h = 190.0f;
    const ImVec2 card_pos((size.x - card_w) * 0.5f,
                          content.Min.y + (content.GetHeight() - card_h) * 0.4f);
    dl->AddRectFilled(card_pos, ImVec2(card_pos.x + card_w, card_pos.y + card_h), theme.panel,
                      12.0f);
    dl->AddRect(card_pos, ImVec2(card_pos.x + card_w, card_pos.y + card_h), theme.panel_border,
                12.0f);

    const std::string primary = WideToUtf8(presentation.primary);
    dl->AddText(ImVec2(card_pos.x + 24.0f, card_pos.y + 28.0f), theme.text, primary.c_str());
    if (!state.error_detail.empty()) {
      const std::string detail = WideToUtf8(state.error_detail);
      dl->AddText(ImVec2(card_pos.x + 24.0f, card_pos.y + 62.0f), theme.secondary,
                  detail.c_str());
    }

    float button_x = card_pos.x + 24.0f;
    const std::string action1 = WideToUtf8(presentation.action1);
    if (actions.on_retry) {
      ImGui::SetCursorPos(ImVec2(button_x, card_pos.y + card_h - 48.0f));
      if (ImGui::Button(action1.c_str(), ImVec2(110.0f, 30.0f))) actions.on_retry();
      button_x += 122.0f;
    }
    if (presentation.action2 != nullptr && presentation.action2[0] != L'\0' &&
        actions.on_open_default) {
      const std::string action2 = WideToUtf8(presentation.action2);
      ImGui::SetCursorPos(ImVec2(button_x, card_pos.y + card_h - 48.0f));
      if (ImGui::Button(action2.c_str(), ImVec2(140.0f, 30.0f))) actions.on_open_default();
    }
  } else if (state.loading) {
    // ---- Skeleton: guarantees a non-blank window within 3s -----------------
    const float block_w = 220.0f;
    const float block_h = 130.0f;
    const ImVec2 block_pos((size.x - block_w) * 0.5f,
                           content.Min.y + (content.GetHeight() - block_h) * 0.35f);
    dl->AddRectFilled(block_pos, ImVec2(block_pos.x + block_w, block_pos.y + block_h),
                      IM_COL32(255, 255, 255, 28), 12.0f);
    const ImVec2 name_size = ImGui::CalcTextSize(name.c_str());
    dl->AddText(ImVec2((size.x - name_size.x) * 0.5f, block_pos.y + block_h + 18.0f),
                theme.text, name.c_str());
    const char* loading = "正在加载";
    const ImVec2 load_size = ImGui::CalcTextSize(loading);
    dl->AddText(ImVec2((size.x - load_size.x) * 0.5f, block_pos.y + block_h + 44.0f),
                theme.secondary, loading);
  }

  ImGui::End();
}

}  // namespace qpk::host
