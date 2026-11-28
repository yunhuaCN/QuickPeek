#pragma once

#include <string>
#include <string_view>

#include "qpk/common/error_code.h"

namespace qpk {

enum class LogLevel { Error = 0, Warning = 1, Info = 2, Debug = 3 };

// Minimal file logger. Privacy rules from the product promise:
//  - never log file content
//  - never log a full path or a file name; only extension + a short hash tag
//  - no network calls, no telemetry
// Log location: %LOCALAPPDATA%\QuickPeek\logs\qpk-YYYYMMDD.log
class Log {
 public:
  static Log& Instance();

  void Initialize(const wchar_t* app_name, LogLevel min_level);
  void SetMinLevel(LogLevel level);
  LogLevel MinLevel() const { return min_level_; }
  void Shutdown();

  // Structured fields are optional and empty by default; the line only emits
  // what the caller supplied. No path or content may appear in `message`
  // either: route anything file-related through RedactPath().
  void Write(LogLevel level, std::string_view module, std::string_view message,
             ErrorCode code = ErrorCode::Ok, std::string_view ext = {},
             std::string_view file_hash = {}, uint32_t elapsed_ms = 0,
             std::string_view msg_type = {});
  void Flush();

  Log(const Log&) = delete;
  Log& operator=(const Log&) = delete;

 private:
  Log() = default;
  ~Log() = default;

  struct Impl;
  Impl* impl_ = nullptr;
  LogLevel min_level_ = LogLevel::Warning;
};

// Privacy-safe file tag: extension plus a hash of the first 64 KB of content
// (falls back to a hash of the path when the file cannot be opened). The tag
// never contains the path or the file name.
std::string RedactPath(const wchar_t* path);

// FNV-1a over the first 64 KB of the file; empty string when unreadable.
std::string HashFileContent(const wchar_t* path);

void LogMessage(LogLevel level, std::string_view module, std::string_view message);

}  // namespace qpk

#define QPK_LOG_ERROR(module, msg) ::qpk::LogMessage(::qpk::LogLevel::Error, module, msg)
#define QPK_LOG_WARN(module, msg) ::qpk::LogMessage(::qpk::LogLevel::Warning, module, msg)
#define QPK_LOG_INFO(module, msg) ::qpk::LogMessage(::qpk::LogLevel::Info, module, msg)
#define QPK_LOG_DEBUG(module, msg) ::qpk::LogMessage(::qpk::LogLevel::Debug, module, msg)
