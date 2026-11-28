#include "qpk/common/strings.h"

#include <windows.h>

#include <algorithm>
#include <cwctype>

namespace qpk {

std::wstring Utf8ToWide(std::string_view text) {
  if (text.empty()) return {};
  const int required = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                                           nullptr, 0);
  if (required <= 0) return {};
  std::wstring out(static_cast<size_t>(required), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), required);
  return out;
}

std::string WideToUtf8(std::wstring_view text) {
  if (text.empty()) return {};
  const int required = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()),
                                           nullptr, 0, nullptr, nullptr);
  if (required <= 0) return {};
  std::string out(static_cast<size_t>(required), '\0');
  WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), required,
                      nullptr, nullptr);
  return out;
}

std::wstring ToLower(std::wstring_view text) {
  std::wstring out(text);
  for (wchar_t& ch : out) ch = static_cast<wchar_t>(std::towlower(ch));
  return out;
}

bool IEquals(std::wstring_view a, std::wstring_view b) {
  if (a.size() != b.size()) return false;
  for (size_t i = 0; i < a.size(); ++i) {
    if (std::towlower(a[i]) != std::towlower(b[i])) return false;
  }
  return true;
}

std::wstring ExtensionOf(const std::wstring& file_name) {
  const wchar_t* dot = wcsrchr(file_name.c_str(), L'.');
  if (dot == nullptr || dot == file_name.c_str()) return {};
  return ToLower(dot + 1);
}

std::wstring MiddleEllipsis(const std::wstring& text, size_t max_chars) {
  if (text.size() <= max_chars || max_chars < 8) return text;
  const size_t keep = (max_chars - 1) / 2;
  return text.substr(0, keep) + L"…" + text.substr(text.size() - keep);
}

std::wstring NormalizePath(const std::wstring& path) {
  std::wstring input = path;
  if (input.rfind(L"\\\\?\\", 0) == 0) return input;

  wchar_t full[MAX_PATH * 2]{};
  if (GetFullPathNameW(input.c_str(), static_cast<DWORD>(std::size(full)), full, nullptr) == 0) {
    return input;
  }
  std::wstring result(full);
  if (result.size() >= MAX_PATH && result.rfind(L"\\\\", 0) != 0) result = L"\\\\?\\" + result;
  return result;
}

bool IsNetworkPath(const std::wstring& path) {
  return path.rfind(L"\\\\", 0) == 0 && path.rfind(L"\\\\?\\", 0) != 0;
}

}  // namespace qpk
