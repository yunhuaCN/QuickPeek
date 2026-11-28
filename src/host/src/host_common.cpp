#include "host_common.h"

#include <winreg.h>

namespace qpk::host {

std::wstring NormalizePipeName(const std::wstring& argument) {
  // The Core passes the fully qualified name; trim surrounding quotes only.
  std::wstring name = argument;
  if (!name.empty() && name.front() == L'"' && name.back() == L'"') {
    name = name.substr(1, name.size() - 2);
  }
  return name;
}

bool SystemThemeDark() {
  HKEY key = nullptr;
  if (RegOpenKeyExW(HKEY_CURRENT_USER,
                     L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     0, KEY_READ, &key) != ERROR_SUCCESS) {
    return true;  // unknown -> dark, matching the safe fallback in the contract
  }
  DWORD value = 1;
  DWORD type = 0;
  DWORD size = sizeof(value);
  const bool ok = RegQueryValueExW(key, L"AppsUseLightTheme", nullptr, &type,
                                   reinterpret_cast<BYTE*>(&value), &size) == ERROR_SUCCESS;
  RegCloseKey(key);
  if (!ok || type != REG_DWORD) return true;
  return value == 0;
}

uint32_t OsBuildNumber() {
  HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
  if (ntdll == nullptr) return 0;
  auto* fn = reinterpret_cast<LONG(WINAPI*)(void*)>(GetProcAddress(ntdll, "RtlGetVersion"));
  if (fn == nullptr) return 0;

  // Layout matches RTL_OSVERSIONINFOW; the SDK header does not expose it under
  // WIN32_LEAN_AND_MEAN, so query through the loaded ntdll export directly.
  struct OsVersionInfo {
    ULONG size;
    ULONG major;
    ULONG minor;
    ULONG build;
    ULONG platform;
    WCHAR service_pack[128];
  } info{};
  info.size = sizeof(info);
  if (fn(&info) != 0) return 0;
  return info.build;
}

}  // namespace qpk::host
