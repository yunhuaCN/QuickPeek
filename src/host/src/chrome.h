#pragma once

#include <imgui.h>
#include <imgui_internal.h>

#include <functional>
#include <string>

#include "qpk/common/error_code.h"
#include "qpk/preview/ipreview_provider.h"

namespace qpk::host {

struct ChromeActions {
  std::function<void()> on_open_default;
  std::function<void()> on_copy_path;
  std::function<void()> on_show_folder;
  std::function<void()> on_close;
  std::function<void()> on_retry;
};

struct ChromeState {
  std::wstring file_name;
  std::wstring status;         // left side of the status bar
  std::wstring right_status;  // zoom / page / progress on the right
  bool loading = true;
  bool has_error = false;
  ErrorCode error_code = ErrorCode::Ok;
  std::wstring error_detail;
  preview::ContentKind kind = preview::ContentKind::None;
  bool dark = true;
};

// Title bar, status bar, error card and skeleton overlay. All drawing happens
// after the provider's frame so chrome stays on top.
class Chrome {
 public:
  static constexpr float kTitleHeight = 44.0f;
  static constexpr float kStatusHeight = 28.0f;

  ImRect ContentRect(const ImVec2& viewport) const;
  void Draw(const ChromeState& state, const ChromeActions& actions);
};

}  // namespace qpk::host
