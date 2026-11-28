#include "selection.h"

// IShellWindows lives in exdisp.h; shlguid.h re-includes shldisp.h, which
// redefines the shell dispinterfaces against a different base, so it is kept
// out of this TU on purpose. exdisp.h must come after shobjidl.h: the
// `interface` macro it relies on is defined by the OBJIDL headers.
#include <shlobj.h>
#include <shobjidl.h>
#include <exdisp.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>

#include "qpk/common/log.h"
#include "qpk/common/strings.h"

using Microsoft::WRL::ComPtr;

namespace qpk::core {
namespace {

constexpr std::array<const wchar_t*, 8> kSupportedClasses = {
    L"CabinetWClass",          // Explorer window
    L"ExploreWClass",          // legacy Explorer
    L"Progman",                // desktop
    L"WorkerW",                // desktop wallpaper host
    L"#32770",                 // common file dialogs
    L"TTOTAL_CMD",             // Total Commander
    L"ThunderRT6FormDC",       // XYplorer
    L"ApplicationFrameWindow", // Files (WinUI)
};

// SID_STopLevelBrowser, fixed shell service id; declared locally to avoid
// pulling shlguid.h (and its shldisp.h conflict) into this translation unit.
constexpr GUID kSidTopLevelBrowser = {
    0x4C96BE40, 0x915C, 0x11CF, {0x99, 0xD3, 0x00, 0xAA, 0x00, 0x4A, 0xE8, 0x37}};

std::wstring ClassNameOf(HWND hwnd) {
  wchar_t buffer[256]{};
  GetClassNameW(hwnd, buffer, static_cast<int>(std::size(buffer)));
  return buffer;
}

// Reads the filesystem path of the folder-view item at `index`.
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

std::optional<SelectionResult> ReadExplorerSelection(HWND foreground) {
  ComPtr<IShellWindows> shell_windows;
  if (FAILED(CoCreateInstance(CLSID_ShellWindows, nullptr, CLSCTX_ALL,
                              IID_PPV_ARGS(&shell_windows)))) {
    return std::nullopt;
  }

  long count = 0;
  if (FAILED(shell_windows->get_Count(&count)) || count <= 0) return std::nullopt;

  // Match the foreground window by its owning shell view instead of passing
  // the HWND through FindWindowSW: that API carries the handle in a `long`,
  // which truncates a 64-bit HWND.
  ComPtr<IShellBrowser> browser;
  for (long i = 0; i < count; ++i) {
    VARIANT index{};
    VariantInit(&index);
    index.vt = VT_I4;
    index.lVal = i;

    ComPtr<IDispatch> dispatch;
    if (FAILED(shell_windows->Item(index, &dispatch)) || dispatch == nullptr) continue;

    ComPtr<IServiceProvider> service_provider;
    if (FAILED(dispatch.As(&service_provider))) continue;

    ComPtr<IShellBrowser> candidate;
    if (FAILED(service_provider->QueryService(kSidTopLevelBrowser, IID_PPV_ARGS(&candidate)))) {
      continue;
    }

    ComPtr<IShellView> shell_view;
    if (FAILED(candidate->QueryActiveShellView(&shell_view)) || shell_view == nullptr) continue;

    ComPtr<IOleWindow> ole_window;
    if (SUCCEEDED(shell_view.As(&ole_window))) {
      HWND view_hwnd = nullptr;
      if (SUCCEEDED(ole_window->GetWindow(&view_hwnd)) && view_hwnd == foreground) {
        browser = candidate;
        break;
      }
    }
  }
  if (browser == nullptr) return std::nullopt;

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

  int view_count = 0;
  if (FAILED(folder_view->ItemCount(SVGIO_ALLVIEW, &view_count)) || view_count <= 0) {
    return std::nullopt;
  }
  // Only neighbours for arrow-key navigation are needed; keep the list small.
  view_count = (std::min)(view_count, 4096);
  for (int i = 0; i < view_count; ++i) {
    std::wstring path = PathOfItem(folder_view.Get(), i);
    if (!path.empty()) result.items.push_back(std::move(path));
  }
  if (result.items.empty()) return std::nullopt;
  if (result.marked_index >= static_cast<int>(result.items.size())) result.marked_index = 0;
  return result;
}

}  // namespace qpk::core
