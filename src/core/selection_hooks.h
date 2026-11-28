#pragma once

#include <windows.h>

namespace qpk::core {

// Focus guard: true when the keystroke must reach the focused application
// untouched (edit fields, IME composition, password boxes, fullscreen games,
// presentations, remote sessions, modifier combinations, the preview window).
bool ShouldPassThroughKeyboard(HWND foreground);

// True for the Host preview window class; the hook never steals keys from it.
bool IsPreviewWindow(HWND hwnd);

}  // namespace qpk::core
