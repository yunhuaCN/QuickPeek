#pragma once

#include <windows.h>

#include <optional>
#include <string>
#include <vector>

namespace qpk::core {

struct SelectionResult {
  std::vector<std::wstring> items;  // full paths, Explorer display order
  int marked_index = 0;
};

// True when the window class is a shell surface QuickPeek can read a selection
// from: Explorer, desktop, common file dialogs, known third-party managers.
bool IsSupportedHostWindow(HWND hwnd);

// Reads the current selection of an Explorer window via Shell COM (no injection).
// Returns nullopt when the window is unsupported or the selection cannot be read.
std::optional<SelectionResult> ReadExplorerSelection(HWND foreground);

// Focused element guard: returns true when keystrokes must be passed through
// (edit fields, IME composition, password boxes, fullscreen games).
bool ShouldPassThroughKeyboard(HWND foreground);

}  // namespace qpk::core
