// .lnk shortcut resolution against a real temporary shell link created through
// IShellLinkW. COM is initialised on the test case thread and released at the
// end; both temporary files are deleted afterwards.

#include <catch2/catch_test_macros.hpp>

#include <windows.h>
#include <shobjidl.h>
#include <wrl/client.h>

#include <string>

#include "qpk/providers/path_normalize.h"

namespace {

std::wstring TempFileName(const wchar_t* prefix, const wchar_t* suffix) {
  wchar_t temp_dir[MAX_PATH] = L"";
  GetTempPathW(MAX_PATH, temp_dir);
  wchar_t buffer[MAX_PATH] = L"";
  GetTempFileNameW(temp_dir, prefix, 0, buffer);
  std::wstring result(buffer);
  const auto dot = result.rfind(L'.');
  if (dot != std::wstring::npos) result.resize(dot);
  result += suffix;
  return result;
}

}  // namespace

TEST_CASE("ResolveShortcutTarget reads the .lnk target and extension", "[shortcut]") {
  HRESULT com_hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

  const std::wstring target_path = TempFileName(L"qpk_t", L".txt");
  const std::wstring link_path = TempFileName(L"qpk_l", L".lnk");

  // Write a plain text target file.
  {
    HANDLE file = CreateFileW(target_path.c_str(), GENERIC_WRITE, 0, nullptr,
                              CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    REQUIRE(file != INVALID_HANDLE_VALUE);
    const char* body = "shortcut target body";
    DWORD written = 0;
    WriteFile(file, body, static_cast<DWORD>(std::char_traits<char>::length(body)),
              &written, nullptr);
    CloseHandle(file);
  }

  // Build the shell link pointing at the text file.
  {
    Microsoft::WRL::ComPtr<IShellLinkW> link;
    REQUIRE(SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr,
                                       CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&link))));
    REQUIRE(SUCCEEDED(link->SetPath(target_path.c_str())));

    Microsoft::WRL::ComPtr<IPersistFile> persist;
    REQUIRE(SUCCEEDED(link.As(&persist)));
    REQUIRE(SUCCEEDED(persist->Save(link_path.c_str(), TRUE)));
  }

  std::wstring resolved_target;
  std::wstring resolved_ext;
  const bool ok =
      qpk::providers::ResolveShortcutTarget(link_path, resolved_target, resolved_ext);

  CHECK(ok);
  CHECK_FALSE(resolved_target.empty());
  CHECK(resolved_ext == L"txt");
  CHECK(resolved_target.rfind(L".txt") != std::wstring::npos);

  // A non-shortcut file must be rejected rather than guessed at.
  std::wstring other_target;
  std::wstring other_ext;
  CHECK_FALSE(
      qpk::providers::ResolveShortcutTarget(target_path, other_target, other_ext));

  DeleteFileW(link_path.c_str());
  DeleteFileW(target_path.c_str());

  if (SUCCEEDED(com_hr)) CoUninitialize();
}

TEST_CASE("ResolveShortcutTarget rejects an empty path", "[shortcut]") {
  std::wstring target;
  std::wstring ext;
  CHECK_FALSE(qpk::providers::ResolveShortcutTarget(L"", target, ext));
}
