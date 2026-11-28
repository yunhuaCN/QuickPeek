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

// The shell hands out child windows (ShellTabWindowClass / SHELLDLL_DefView)
// while GetForegroundWindow returns the top-level frame. Compare roots.
HWND RootOf(HWND hwnd) {
  if (hwnd == nullptr) return nullptr;
  HWND root = GetAncestor(hwnd, GA_ROOT);
  return root != nullptr ? root : hwnd;
}

// Reads the filesystem path of a child PIDL that is relative to `folder`.
// IFolderView2::Item returns child PIDLs, so SHCreateItemFromIDList (which
// expects an absolute PIDL) would resolve every item against the desktop.
std::wstring PathOfChild(IShellFolder* folder, PCUITEMID_CHILD pidl) {
  if (folder == nullptr || pidl == nullptr) return {};
  ComPtr<IShellItem> item;
  std::wstring path;
  if (SUCCEEDED(SHCreateItemWithParent(nullptr, folder, pidl, IID_PPV_ARGS(&item))) &&
      item != nullptr) {
    wchar_t* name = nullptr;
    if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &name)) && name != nullptr) {
      path.assign(name);
      CoTaskMemFree(name);
    }
  }
  return path;
}

std::wstring PathOfItem(IFolderView2* view, IShellFolder* folder, int index) {
  PITEMID_CHILD pidl = nullptr;
  if (FAILED(view->Item(index, &pidl)) || pidl == nullptr) return {};
  std::wstring path = PathOfChild(folder, pidl);
  CoTaskMemFree(pidl);
  return path;
}

// The marked item is the one the shell considers current; when it is not set
// (single selection driven by accessibility or a fresh view), fall back to the
// first selected item so the user still gets a preview.
std::wstring SelectedPath(IShellView* view, IShellFolder* folder) {
  if (view == nullptr) return {};
  ComPtr<IEnumIDList> selection;
  if (FAILED(view->GetItemObject(SVGIO_SELECTION, IID_PPV_ARGS(&selection))) ||
      selection == nullptr) {
    return {};
  }
  PITEMID_CHILD pidl = nullptr;
  ULONG fetched = 0;
  std::wstring path;
  if (selection->Next(1, &pidl, &fetched) == S_OK && pidl != nullptr) {
    path = PathOfChild(folder, pidl);
    CoTaskMemFree(pidl);
  }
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

  // Match the foreground frame against the shell window that owns it. The
  // shell exposes child handles, so both sides are reduced to their root.
  const HWND foreground_root = RootOf(foreground);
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

    HWND candidate_root = nullptr;
    ComPtr<IOleWindow> browser_window;
    if (SUCCEEDED(candidate.As(&browser_window))) {
      HWND browser_hwnd = nullptr;
      if (SUCCEEDED(browser_window->GetWindow(&browser_hwnd))) {
        candidate_root = RootOf(browser_hwnd);
      }
    }

    // Desktop and some hosts expose the view window instead of a browser
    // window; fall back to the active view when the browser handle is empty.
    ComPtr<IShellView> shell_view;
    if (candidate_root == nullptr && SUCCEEDED(candidate->QueryActiveShellView(&shell_view)) &&
        shell_view != nullptr) {
      ComPtr<IOleWindow> view_window;
      if (SUCCEEDED(shell_view.As(&view_window))) {
        HWND view_hwnd = nullptr;
        if (SUCCEEDED(view_window->GetWindow(&view_hwnd))) {
          candidate_root = RootOf(view_hwnd);
        }
      }
    }

    if (candidate_root != nullptr && candidate_root == foreground_root) {
      browser = candidate;
      break;
    }
  }
  if (browser == nullptr) return std::nullopt;

  ComPtr<IShellView> shell_view;
  if (FAILED(browser->QueryActiveShellView(&shell_view)) || shell_view == nullptr) {
    return std::nullopt;
  }

  ComPtr<IFolderView2> folder_view;
  if (FAILED(shell_view.As(&folder_view)) || folder_view == nullptr) return std::nullopt;

  ComPtr<IShellFolder> folder;
  if (FAILED(folder_view->GetFolder(IID_PPV_ARGS(&folder))) || folder == nullptr) {
    return std::nullopt;
  }

  SelectionResult result;
  int marked = -1;
  folder_view->GetSelectionMarkedItem(&marked);
  std::wstring selected_path = SelectedPath(shell_view.Get(), folder.Get());
  if (selected_path.empty() && marked < 0) return std::nullopt;

  int view_count = 0;
  if (FAILED(folder_view->ItemCount(SVGIO_ALLVIEW, &view_count)) || view_count <= 0) {
    return std::nullopt;
  }
  // Only neighbours for arrow-key navigation are needed; keep the list small.
  view_count = (std::min)(view_count, 4096);
  int marked_position = -1;
  for (int i = 0; i < view_count; ++i) {
    std::wstring path = PathOfItem(folder_view.Get(), folder.Get(), i);
    if (path.empty()) continue;  // virtual item (This PC, Control Panel, ...)
    const bool is_marked = (i == marked) ||
                           (!selected_path.empty() &&
                            _wcsicmp(path.c_str(), selected_path.c_str()) == 0);
    if (is_marked && marked_position < 0) marked_position = static_cast<int>(result.items.size());
    result.items.push_back(std::move(path));
  }
  if (result.items.empty() || marked_position < 0) return std::nullopt;
  result.marked_index = marked_position;
  return result;
}

}  // namespace qpk::core
