// Error taxonomy mapping and presentation copy. The Ok entry intentionally
// carries empty copy (it is not shown in the UI), so it is excluded from the
// non-empty presentation checks.

#include <catch2/catch_test_macros.hpp>

#include <windows.h>

#include "qpk/common/error_code.h"

namespace {

using qpk::ErrorCode;
using qpk::ErrorCodeName;
using qpk::GetErrorPresentation;
using qpk::MapHResult;
using qpk::MapWin32Error;

}  // namespace

TEST_CASE("Win32 errors map into the canonical taxonomy", "[error]") {
  CHECK(MapWin32Error(ERROR_ACCESS_DENIED) == ErrorCode::AccessDenied);
  CHECK(MapWin32Error(ERROR_SHARING_VIOLATION) == ErrorCode::SharingViolation);
  CHECK(MapWin32Error(ERROR_FILE_NOT_FOUND) == ErrorCode::Unknown);
  CHECK(MapWin32Error(ERROR_NOT_ENOUGH_MEMORY) == ErrorCode::OutOfMemory);
  CHECK(MapWin32Error(ERROR_SUCCESS) == ErrorCode::Ok);
}

TEST_CASE("HRESULTs map into the canonical taxonomy", "[error]") {
  CHECK(MapHResult(E_ACCESSDENIED) == ErrorCode::AccessDenied);
  CHECK(MapHResult(E_OUTOFMEMORY) == ErrorCode::OutOfMemory);
  CHECK(MapHResult(HRESULT_FROM_WIN32(ERROR_SHARING_VIOLATION)) ==
        ErrorCode::SharingViolation);
}

TEST_CASE("every non-Ok error has Chinese and English primary copy and an action",
          "[error]") {
  for (int code = 1; code <= 13; ++code) {
    const auto value = static_cast<ErrorCode>(code);

    const auto zh = GetErrorPresentation(value, true);
    CHECK(zh.primary != nullptr);
    CHECK(std::wstring(zh.primary).empty() == false);
    CHECK(zh.action1 != nullptr);
    CHECK(std::wstring(zh.action1).empty() == false);

    const auto en = GetErrorPresentation(value, false);
    CHECK(en.primary != nullptr);
    CHECK(std::wstring(en.primary).empty() == false);
    CHECK(en.action1 != nullptr);
    CHECK(std::wstring(en.action1).empty() == false);
  }
}

TEST_CASE("error code names are non-empty", "[error]") {
  for (int code = 0; code <= 13; ++code) {
    const wchar_t* name = ErrorCodeName(static_cast<ErrorCode>(code));
    CHECK(name != nullptr);
    CHECK(std::wstring(name).empty() == false);
  }
}
