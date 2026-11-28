#include "config.h"

#include <windows.h>
#include <shlobj.h>

#include <algorithm>
#include <cstdio>

namespace qpk::core {
namespace {

std::wstring Trim(std::wstring text) {
  const size_t first = text.find_first_not_of(L" \t\r\n");
  const size_t last = text.find_last_not_of(L" \t\r\n");
  if (first == std::wstring::npos) return {};
  return text.substr(first, last - first + 1);
}

uint32_t ParseUint(const std::wstring& text, uint32_t fallback, uint32_t low, uint32_t high) {
  if (text.empty()) return fallback;
  int value = 0;
  if (swscanf_s(text.c_str(), L"%d", &value) != 1 || value < 0) return fallback;
  return std::clamp(static_cast<uint32_t>(value), low, high);
}

}  // namespace

std::wstring SettingsDirectory() {
  wchar_t base[MAX_PATH]{};
  if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, base))) {
    return std::wstring(base) + L"\\QuickPeek";
  }
  return L".\\QuickPeek";
}

std::wstring SettingsFilePath() { return SettingsDirectory() + L"\\settings.ini"; }

std::wstring LogDirectory() { return SettingsDirectory() + L"\\logs"; }

Settings LoadSettings() {
  Settings settings;
  const std::wstring path = SettingsFilePath();
  FILE* file = _wfopen(path.c_str(), L"r, ccs=UTF-8");
  if (file == nullptr) return settings;

  std::wstring section;
  wchar_t line[512]{};
  while (fgetws(line, static_cast<int>(std::size(line)), file) != nullptr) {
    const std::wstring raw = Trim(line);
    if (raw.empty() || raw[0] == L'#') continue;
    if (raw.front() == L'[' && raw.back() == L']') {
      section = Trim(raw.substr(1, raw.size() - 2));
      continue;
    }
    const size_t equals = raw.find(L'=');
    if (equals == std::wstring::npos) continue;
    const std::wstring key = Trim(raw.substr(0, equals));
    const std::wstring value = Trim(raw.substr(equals + 1));

    if (section == L"preview") {
      if (key == L"mode") {
        if (value == L"hold" || value == L"toggle") settings.mode = value;
      } else if (key == L"max_width") {
        settings.max_width = ParseUint(value, settings.max_width, 256, 7680);
      } else if (key == L"max_height") {
        settings.max_height = ParseUint(value, settings.max_height, 256, 4320);
      }
    } else if (section == L"appearance") {
      if (key == L"theme") {
        if (value == L"auto" || value == L"light" || value == L"dark") settings.theme = value;
      }
    } else if (section.empty() && key == L"language") {
      if (value == L"zh" || value == L"en") settings.language = value;
    } else if (section == L"advanced") {
      if (key == L"log_level") {
        settings.log_level = static_cast<int>(ParseUint(value, 1, 0, 3));
      }
    }
  }
  fclose(file);
  return settings;
}

}  // namespace qpk::core
