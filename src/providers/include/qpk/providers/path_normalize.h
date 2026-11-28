#pragma once

#include <windows.h>

#include <string>
#include <string_view>

namespace qpk::providers {

// Path canonicalisation shared by routing and tests. Purely lexical: no file
// system access, no allocation beyond the returned string.
struct NormalizedPath {
  std::wstring full_path;   // absolute, backslash separators, no trailing dot
  std::wstring display;     // as shown in the title bar
  std::wstring extension;   // lower-case, without the dot; empty when none
  bool is_unc = false;
  bool is_device = false;   // \\?\ or \\.\ prefix present on input
  bool is_directory_hint = false;  // trailing separator on input
};

// Long-path (>260), UNC and device-prefixed inputs survive normalisation.
NormalizedPath NormalizePathForPreview(std::wstring_view raw);

// Lower-cases an extension, strips the leading dot and surrounding dots/spaces.
std::wstring NormalizeExtension(std::wstring_view extension);

// Resolves a .lnk shortcut target without launching it. Returns false when the
// file is not a shortcut or the target cannot be read; `out_ext` is filled only
// on success.
bool ResolveShortcutTarget(std::wstring_view shortcut, std::wstring& out_target,
                           std::wstring& out_ext);

}  // namespace qpk::providers
