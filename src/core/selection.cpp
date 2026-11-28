#include "selection.h"

#include <exdisp.h>
#include <imm.h>
#include <shlguid.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <wrl/client.h>

#include <array>
#include <cwctype>

#include "qpk/common/log.h"
#include "qpk/common/strings.h"

using Microsoft::WRL::ComPtr;

namespace qpk::core {
namespace {

constexpr std::array<const wchar_t*, 8> kSupportedClasses = {
    L"CabinetWClass",   // Explorer window
    L"ExploreWClass",   // legacy Explorer
    L"Progman",         // desktop
    L"WorkerW",         // desktop underwallpaper host
    L"#32770",          // modern/legacy file dialogs
    L"TTOTAL_CMD",      // Total Commander
    L"ThunderRT6FormDC",// XYplorer
    L"ApplicationFrameWindow",  // Files (WinUI)
};

std::wstring ClassNameOf(HWND hwnd) {
  wchar_t buffer[256]{};
  GetClassNameW(hwnd, buffer, static_cast<int>(std::size(buffer)));
  return buffer;
}

bool IsEditLikeClass(const std::wstring& class_name) {
  return class_name == L"Edit" || class_name == L"RichEdit20W" ||
         class_name == L"RichEdit50W" || class_name == L"RICHEDIT60W" ||
         class_name == L"Scintilla";
}

// Reads the item path from the folder view item at `index`.
std::wstring PathOfItem(IFolderView2* view, int index) {
  PITEMID_CHILD pidl = nullptr;
  if (FAILED(view->Item(index, &pidl)) || pidl == nullptr) return {};
  ComPtr<IShellItem> item;
  std::wstring path;
  if (SUCCEEDED(SHCreateItemFromIDList(pidl, IID_PPV_ARGS(&item))) && item != nullptr) {
    wchar_t* name = nullptr;
    if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &name)) && name != nullptr) {
      path.assign(name);
      CoTaskMemFree(name);
    }
  }
  CoTaskMemFree(pidl);
  return path;
}

}  // namespace

bool IsSupportedHostWindow(HWND hwnd) {
  if (hwnd == nullptr) return false;
  const std::wstring class_name = ClassNameOf(hwnd);
  for (const wchar_t* candidate : kSupportedClasses) {
    if (_wcsicmp(class_name.c_str(), candidate) == 0) return true;
  }
  return false;
}

bool ShouldPassThroughKeyboard(HWND foreground) {
  // Input method composition in progress: never steal the key.
  if (ImmGetContext(foreground) != nullptr) {
    HIMC context = ImmGetContext(foreground);
    const BOOL open = ImmGetOpenStatus(context);
    ImmReleaseContext(foreground, context);
    if (open) return true;
  }

  // Focused element inside the foreground window.
  const DWORD thread = GetWindowThreadProcessId(foreground, nullptr);
  GUITHREADINFO info{};
  info.cbSize = sizeof(info);
  if (GetGUIThreadInfo(thread, &info) && info.hwndFocus != nullptr) {
    if (IsEditLikeClass(ClassNameOf(info.hwndFocus))) return true;

    // UIA password/edit check is intentionally deferred to the Core milestone
    // that owns the UIA adapter; class-name check covers the common cases.
  }

  // Fullscreen games and presentation mode.
  QUNS_STATE state = QUNS_ACCEPTS_NOTIFICATIONS;
  if (SUCCEEDED(SHQueryUserNotificationState(&state)) &&
      (state == QUNS_RUNNING_D3D_FULL_SCREEN || state == QUNS_PRESENTATION_MODE)) {
    return true;
  }

  // Modifier combinations belong to the user, not to the preview.
  if (GetKeyState(VK_CONTROL) < 0 || GetKeyState(VK_MENU) < 0 || GetKeyState(VK_LWIN) < 0 ||
      GetKeyState(VK_RWIN) < 0) {
    return true;
  }
  return false;
}

std::optional<SelectionResult> ReadExplorerSelection(HWND foreground) {
  ComPtr<IShellWindows> shell_windows;
  if (FAILED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_ALL,
                              IID_PPV_ARGS(&shell_windows)))) {
    return std::nullopt;
  }

  VARIANT location{};
  VariantInit(&location);
  location.vt = VT_I4;
  location.lVal = reinterpret_cast<long>(foreground);
  VARIANT root{};
  VariantInit(&root);

  long found_hwnd = 0;
  ComPtr<IDispatch> dispatch;
  if (FAILED(shell_windows->FindWindowSW(&location, &root, SWC_BROWSER, &found_hwnd,
                                         SWFO_NEEDDISPATCH, &dispatch)) ||
      dispatch == nullptr) {
    return std::nullopt;
  }

  ComPtr<IServiceProvider> service_provider;
  if (FAILED(dispatch.As(&service_provider))) return std::nullopt;

  ComPtr<IShellBrowser> browser;
  if (FAILED(service_provider->QueryService(SID_STopLevelBrowser, IID_PPV_ARGS(&browser))) ||
      browser == nullptr) {
    return std::nullopt;
  }

  ComPtr<IShellView> shell_view;
  if (FAILED(browser->QueryActiveShellView(&shell_view)) || shell_view == nullptr) {
    return std::nullopt;
  }

  ComPtr<IFolderView2> folder_view;
  if (FAILED(shell_view.As(&folder_view)) || folder_view == nullptr) return std::nullopt;

  SelectionResult result;
  int marked = 0;
  if (SUCCEEDED(folder_view->GetSelectionMarkedItem(&marked)) && marked >= 0) {
    result.marked_index = marked;
  }

  int count = 0;
  if (FAILED(folder_view->ItemCount(SVGIO_ALLVIEW, &count)) || count <= 0) return std::nullopt;

  // Guard against absurd folders; the preview only needs neighbours for arrow
  // key navigation, and the Host re-reads the list on selection change.
  count = (std::min)(count, 4096);
  for (int i = 0; i < count; ++i) {
    std::wstring path = PathOfItem(folder_view.Get(), i);
    if (!path.empty()) result.items.push_back(std::move(path));
  }
  if (result.items.empty()) return std::nullopt;
  if (result.marked_index >= static_cast<int>(result.items.size())) {
    result.marked_index = 0;
  }
  return result;
}

}  // namespace qpk::core
