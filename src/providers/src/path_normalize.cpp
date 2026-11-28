#include "qpk/providers/path_normalize.h"

#include <windows.h>
#include <shobjidl.h>
#include <wrl/client.h>

#include <string>
#include <string_view>
#include <vector>

#include "qpk/common/strings.h"

namespace qpk::providers {
namespace {

constexpr std::wstring_view kDevicePrefixDos = L"\\\\?\\";
constexpr std::wstring_view kDevicePrefixNative = L"\\\\.\\";

bool StartsWith(std::wstring_view text, std::wstring_view prefix) {
  return text.size() >= prefix.size() && text.substr(0, prefix.size()) == prefix;
}

// Windows trims trailing dots and spaces from path segments; mirroring that
// lexically keeps extension extraction and matching consistent with the shell.
std::wstring CleanSegment(std::wstring_view segment) {
  // Dot segments carry their own lexical meaning and must not be trimmed.
  if (segment == L"." || segment == L"..") return std::wstring(segment);
  size_t end = segment.size();
  while (end > 0 && (segment[end - 1] == L'.' || segment[end - 1] == L' ')) --end;
  return std::wstring(segment.substr(0, end));
}

std::wstring ExtensionOfSegment(std::wstring_view segment) {
  const size_t dot = segment.rfind(L'.');
  if (dot == std::wstring_view::npos || dot == 0) return {};
  return ToLower(segment.substr(dot + 1));
}

}  // namespace

NormalizedPath NormalizePathForPreview(std::wstring_view raw) {
  NormalizedPath out;
  out.display = std::wstring(raw);
  if (raw.empty()) return out;

  std::wstring_view rest = raw;
  std::wstring prefix;

  if (StartsWith(rest, kDevicePrefixDos) || StartsWith(rest, kDevicePrefixNative)) {
    out.is_device = true;
    prefix = std::wstring(rest.substr(0, 4));
    rest = rest.substr(4);
  } else if (StartsWith(rest, L"\\\\")) {
    out.is_unc = true;
  }

  // A trailing separator marks a directory even without directory metadata.
  if (!rest.empty() && (rest.back() == L'\\' || rest.back() == L'/')) {
    out.is_directory_hint = true;
  }

  std::vector<std::wstring> segments;
  std::wstring current;
  for (const wchar_t ch : rest) {
    if (ch == L'\\' || ch == L'/') {
      segments.push_back(CleanSegment(current));
      current.clear();
    } else {
      current.push_back(ch);
    }
  }
  segments.push_back(CleanSegment(current));

  // Anchor pieces survive folding: a drive letter segment or the two UNC
  // server/share segments.
  bool anchored = false;
  std::vector<std::wstring> folded;
  for (size_t i = 0; i < segments.size(); ++i) {
    const std::wstring& seg = segments[i];
    if (seg.empty()) continue;

    if (seg == L".") continue;

    const bool drive = seg.size() == 2 && seg[1] == L':';
    if (seg == L"..") {
      if (!folded.empty() && folded.back() != L".." && !drive) {
        // Never pop a drive letter or a UNC server/share anchor.
        const size_t anchor_limit = out.is_unc ? 2 : (anchored ? 1 : 0);
        if (folded.size() > anchor_limit) folded.pop_back();
      } else if (!anchored) {
        folded.push_back(L"..");
      }
      continue;
    }

    if (drive) anchored = true;
    folded.push_back(seg);
  }

  if (prefix.empty()) {
    if (out.is_unc) {
      out.full_path = L"\\\\" + (folded.empty() ? std::wstring{} : folded[0]);
      for (size_t i = 1; i < folded.size(); ++i) {
        out.full_path += L"\\" + folded[i];
      }
    } else {
      for (size_t i = 0; i < folded.size(); ++i) {
        if (i > 0) out.full_path += L"\\";
        out.full_path += folded[i];
      }
    }
  } else {
    out.full_path = prefix;
    for (size_t i = 0; i < folded.size(); ++i) {
      if (i > 0) out.full_path += L"\\";
      out.full_path += folded[i];
    }
  }

  if (!folded.empty()) out.extension = ExtensionOfSegment(folded.back());
  return out;
}

std::wstring NormalizeExtension(std::wstring_view extension) {
  size_t begin = 0;
  while (begin < extension.size() &&
         (extension[begin] == L'.' || extension[begin] == L' ')) {
    ++begin;
  }
  size_t end = extension.size();
  while (end > begin && (extension[end - 1] == L'.' || extension[end - 1] == L' ')) {
    --end;
  }
  return ToLower(extension.substr(begin, end - begin));
}

bool ResolveShortcutTarget(std::wstring_view shortcut, std::wstring& out_target,
                           std::wstring& out_ext) {
  if (shortcut.empty()) return false;

  Microsoft::WRL::ComPtr<IShellLinkW> link;
  HRESULT hr = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&link));
  if (FAILED(hr)) return false;

  Microsoft::WRL::ComPtr<IPersistFile> persist;
  hr = link.As(&persist);
  if (FAILED(hr)) return false;

  const std::wstring path(shortcut);
  hr = persist->Load(path.c_str(), STGM_READ);
  if (FAILED(hr)) return false;

  wchar_t target[MAX_PATH] = L"";
  hr = link->GetPath(target, MAX_PATH, nullptr, 0);
  if (FAILED(hr) || target[0] == L'\0') return false;

  out_target = target;
  out_ext = NormalizeExtension(qpk::ExtensionOf(out_target));
  return true;
}

}  // namespace qpk::providers
