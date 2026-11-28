#pragma once

#include <string>
#include <string_view>

namespace qpk {

std::wstring Utf8ToWide(std::string_view text);
std::string WideToUtf8(std::wstring_view text);

std::wstring ToLower(std::wstring_view text);
bool IEquals(std::wstring_view a, std::wstring_view b);

// Lower-case extension without the dot ("JPG" -> "jpg"); empty when absent.
std::wstring ExtensionOf(const std::wstring& file_name);

// Middle-ellipsis used by the title bar: "very-long-file-name….jpg".
std::wstring MiddleEllipsis(const std::wstring& text, size_t max_chars);

// Removes the "\\?\" prefix and expands to an absolute long path.
std::wstring NormalizePath(const std::wstring& path);

// True when the path points at a UNC share.
bool IsNetworkPath(const std::wstring& path);

}  // namespace qpk
