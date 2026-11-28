#include "qpk/common/error_code.h"

namespace qpk {
namespace {

struct Entry {
  const wchar_t* zh_primary;
  const wchar_t* zh_action1;
  const wchar_t* zh_action2;
  const wchar_t* en_primary;
  const wchar_t* en_action1;
  const wchar_t* en_action2;
};

// Keep the copy identical to the product document's error table.
constexpr Entry kEntries[] = {
    /*Ok*/ {L"", L"", L"", L"", L"", L""},
    /*CloudNotLocal*/ {L"这个文件还在云端，下载后才能预览。", L"下载并预览", L"取消",
                        L"This file is still in the cloud. Download it to preview.",
                        L"Download and preview", L"Cancel"},
    /*NetworkTimeout*/ {L"网络位置响应较慢，已停止加载。", L"重试", L"用默认应用打开",
                         L"The network location is slow. Loading stopped.", L"Retry",
                         L"Open with default app"},
    /*AccessDenied*/ {L"没有权限读取这个文件。", L"重试", L"取消",
                       L"You do not have permission to read this file.", L"Retry", L"Cancel"},
    /*SharingViolation*/ {L"文件正被其他程序占用。", L"重试", L"用默认应用打开",
                          L"The file is in use by another program.", L"Retry",
                          L"Open with default app"},
    /*UnsupportedFormat*/ {L"暂不支持预览该格式。", L"查找插件", L"用默认应用打开",
                           L"This format is not supported yet.", L"Find plugins",
                           L"Open with default app"},
    /*CorruptFile*/ {L"文件可能已损坏，只能显示基础信息。", L"查看信息", L"用默认应用打开",
                     L"The file may be corrupted. Only basic information is shown.",
                     L"Show info", L"Open with default app"},
    /*PasswordProtected*/ {L"这个文件需要密码。", L"输入密码", L"取消",
                           L"This file requires a password.", L"Enter password", L"Cancel"},
    /*TooLarge*/ {L"文件过大，已切换为轻量预览。", L"继续完整加载", L"取消",
                  L"The file is very large. Lightweight preview is shown.",
                  L"Load fully", L"Cancel"},
    /*DecoderCrash*/ {L"预览组件异常，已隔离。", L"重试", L"反馈",
                      L"The preview component failed and was isolated.", L"Retry", L"Report"},
    /*Timeout*/ {L"加载超时，已停止。", L"重试", L"用默认应用打开",
                 L"Loading timed out and stopped.", L"Retry", L"Open with default app"},
    /*OutOfMemory*/ {L"内存不足，已释放缓存。", L"重试", L"关闭其他预览",
                     L"Out of memory. Caches were released.", L"Retry", L"Close other previews"},
    /*Cancelled*/ {L"已取消。", L"关闭", L"", L"Cancelled.", L"Close", L""},
    /*Unknown*/ {L"无法预览这个文件。", L"用默认应用打开", L"反馈",
                 L"This file cannot be previewed.", L"Open with default app", L"Report"},
};

struct NameEntry {
  ErrorCode code;
  const wchar_t* name;
};

constexpr NameEntry kNames[] = {
    {ErrorCode::Ok, L"Ok"},
    {ErrorCode::CloudNotLocal, L"CloudNotLocal"},
    {ErrorCode::NetworkTimeout, L"NetworkTimeout"},
    {ErrorCode::AccessDenied, L"AccessDenied"},
    {ErrorCode::SharingViolation, L"SharingViolation"},
    {ErrorCode::UnsupportedFormat, L"UnsupportedFormat"},
    {ErrorCode::CorruptFile, L"CorruptFile"},
    {ErrorCode::PasswordProtected, L"PasswordProtected"},
    {ErrorCode::TooLarge, L"TooLarge"},
    {ErrorCode::DecoderCrash, L"DecoderCrash"},
    {ErrorCode::Timeout, L"Timeout"},
    {ErrorCode::OutOfMemory, L"OutOfMemory"},
    {ErrorCode::Cancelled, L"Cancelled"},
    {ErrorCode::Unknown, L"Unknown"},
};

constexpr int IndexOf(ErrorCode code) { return static_cast<int>(code); }

bool InRange(ErrorCode code) {
  const int index = IndexOf(code);
  return index >= 0 && index < static_cast<int>(std::size(kEntries));
}

}  // namespace

ErrorPresentation GetErrorPresentation(ErrorCode code, bool chinese) {
  if (!InRange(code)) code = ErrorCode::Unknown;
  const Entry& e = kEntries[IndexOf(code)];
  ErrorPresentation p{};
  if (chinese) {
    p.primary = e.zh_primary;
    p.action1 = e.zh_action1;
    p.action2 = e.zh_action2;
  } else {
    p.primary = e.en_primary;
    p.action1 = e.en_action1;
    p.action2 = e.en_action2;
  }
  return p;
}

const wchar_t* ErrorCodeName(ErrorCode code) {
  for (const NameEntry& entry : kNames) {
    if (entry.code == code) return entry.name;
  }
  return L"Unknown";
}

ErrorCode MapWin32Error(DWORD win32_error) {
  switch (win32_error) {
    case ERROR_SUCCESS:
      return ErrorCode::Ok;
    case ERROR_ACCESS_DENIED:
    case ERROR_PRIVILEGE_NOT_HELD:
      return ErrorCode::AccessDenied;
    case ERROR_SHARING_VIOLATION:
    case ERROR_LOCK_VIOLATION:
      return ErrorCode::SharingViolation;
    case ERROR_FILE_NOT_FOUND:
    case ERROR_PATH_NOT_FOUND:
    case ERROR_INVALID_DRIVE:
      return ErrorCode::Unknown;
    case ERROR_NOT_ENOUGH_MEMORY:
    case ERROR_OUTOFMEMORY:
      return ErrorCode::OutOfMemory;
    case ERROR_FILE_INVALID:
    case ERROR_FILE_CORRUPT:
    case ERROR_CRC:
      return ErrorCode::CorruptFile;
    case ERROR_NETNAME_DELETED:
    case ERROR_NETWORK_UNREACHABLE:
    case ERROR_NETWORK_BUSY:
    case ERROR_REM_NOT_LIST:
    case ERROR_BAD_NETPATH:
    case ERROR_SEM_TIMEOUT:
    case ERROR_NOT_CONNECTED:
      return ErrorCode::NetworkTimeout;
    case ERROR_TIMEOUT:
      return ErrorCode::Timeout;
    default:
      return ErrorCode::Unknown;
  }
}

ErrorCode MapHResult(HRESULT hr) {
  switch (hr) {
    case E_ACCESSDENIED:
      return ErrorCode::AccessDenied;
    case E_OUTOFMEMORY:
      return ErrorCode::OutOfMemory;
    case HRESULT_FROM_WIN32(ERROR_SHARING_VIOLATION):
      return ErrorCode::SharingViolation;
    case HRESULT_FROM_WIN32(ERROR_TIMEOUT):
      return ErrorCode::Timeout;
    case HRESULT_FROM_WIN32(ERROR_FILE_CORRUPT):
      return ErrorCode::CorruptFile;
    case HRESULT_FROM_WIN32(ERROR_FILE_INVALID):
      return ErrorCode::CorruptFile;
    case HRESULT_FROM_WIN32(ERROR_NOT_ENOUGH_MEMORY):
      return ErrorCode::OutOfMemory;
    default:
      return ErrorCode::Unknown;
  }
}

}  // namespace qpk
