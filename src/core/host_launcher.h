#pragma once

#include <string>

namespace qpk::core {

// Launches QuickPeek.Host for a file path and remembers its window.
bool LaunchPreviewHost(const std::wstring& file_path);

// Closes the current preview window, if any.
void ClosePreviewHost();

bool IsPreviewHostRunning();

}  // namespace qpk::core
