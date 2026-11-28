#pragma once

#include <windows.h>

#include <string>

namespace qpk {

// Canonical error taxonomy, shared by Core, Host and providers.
// Wire format is int32; never renumber existing values.
enum class ErrorCode : int32_t {
  Ok = 0,
  CloudNotLocal = 1,
  NetworkTimeout = 2,
  AccessDenied = 3,
  SharingViolation = 4,
  UnsupportedFormat = 5,
  CorruptFile = 6,
  PasswordProtected = 7,
  TooLarge = 8,
  DecoderCrash = 9,
  Timeout = 10,
  OutOfMemory = 11,
  Cancelled = 12,
  Unknown = 13,
};

struct ErrorPresentation {
  const wchar_t* primary;    // 主文案
  const wchar_t* action1;    // 主按钮
  const wchar_t* action2;    // 次按钮，可为空
};

// UI language is a settings concern; Common only provides both variants.
ErrorPresentation GetErrorPresentation(ErrorCode code, bool chinese);
const wchar_t* ErrorCodeName(ErrorCode code);

// Maps a Win32 error from CreateFileW / ReadFile / device IO into the taxonomy.
ErrorCode MapWin32Error(DWORD win32_error);

// Maps an HRESULT into the taxonomy (access denied, sharing violation, OOM...).
ErrorCode MapHResult(HRESULT hr);

}  // namespace qpk
