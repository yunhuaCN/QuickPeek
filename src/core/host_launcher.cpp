#include "host_launcher.h"

#include <windows.h>

#include <vector>

#include "qpk/common/log.h"
#include "qpk/common/strings.h"

namespace qpk::core {
namespace {

constexpr const wchar_t* kHostWindowClass = L"QuickPeek.HostWindow";
HWND g_host_window = nullptr;

std::wstring ExecutableDirectory() {
  wchar_t path[MAX_PATH]{};
  GetModuleFileNameW(nullptr, path, static_cast<DWORD>(std::size(path)));
  std::wstring full(path);
  const size_t slash = full.find_last_of(L'\\');
  return slash == std::wstring::npos ? L"." : full.substr(0, slash);
}

}  // namespace

bool LaunchPreviewHost(const std::wstring& file_path) {
  ClosePreviewHost();

  const std::wstring exe = ExecutableDirectory() + L"\\QuickPeek.Host.exe";
  std::wstring command_line = L"\"" + exe + L"\" --file \"" + file_path + L"\"";

  STARTUPINFOW startup{};
  startup.cb = sizeof(startup);
  PROCESS_INFORMATION process{};

  if (!CreateProcessW(exe.c_str(), command_line.data(), nullptr, nullptr, FALSE,
                      CREATE_UNICODE_ENVIRONMENT, nullptr, ExecutableDirectory().c_str(),
                      &startup, &process)) {
    QPK_LOG_ERROR("core", "CreateProcess failed for host");
    return false;
  }
  CloseHandle(process.hThread);
  CloseHandle(process.hProcess);

  // The Host registers its window before showing it; poll briefly without
  // blocking the tray message loop.
  for (int attempt = 0; attempt < 40 && g_host_window == nullptr; ++attempt) {
    g_host_window = FindWindowW(kHostWindowClass, nullptr);
    if (g_host_window != nullptr) break;
    Sleep(5);
  }
  QPK_LOG_INFO("core", "host launched");
  return g_host_window != nullptr;
}

void ClosePreviewHost() {
  if (g_host_window != nullptr && IsWindow(g_host_window)) {
    PostMessageW(g_host_window, WM_CLOSE, 0, 0);
  }
  g_host_window = nullptr;
}

bool IsPreviewHostRunning() {
  return g_host_window != nullptr && IsWindow(g_host_window);
}

}  // namespace qpk::core
