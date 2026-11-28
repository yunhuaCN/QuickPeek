#pragma once

#include <cstdint>
#include <string>

namespace qpk::core {

struct Settings {
  std::wstring mode = L"hold";        // hold | toggle
  uint32_t max_width = 1280;
  uint32_t max_height = 860;
  std::wstring theme = L"auto";       // auto | light | dark
  std::wstring language = L"zh";      // zh | en
  int log_level = 1;                  // LogLevel, Warning by default
};

// Reads %LOCALAPPDATA%\QuickPeek\settings.ini; missing or invalid keys fall
// back to product defaults. No network, no telemetry in defaults.
Settings LoadSettings();

std::wstring SettingsDirectory();
std::wstring SettingsFilePath();
std::wstring LogDirectory();

}  // namespace qpk::core
