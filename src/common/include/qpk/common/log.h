#pragma once

#include <string>
#include <string_view>

namespace qpk {

enum class LogLevel { Error = 0, Warning = 1, Info = 2, Debug = 3 };

// Minimal file logger. Rules from the product privacy promise:
//  - never log file content
//  - never log a full path; log "<redacted:\hash\ext>" instead
// Log location: %LOCALAPPDATA%\QuickPeek\logs\quickpeek.log
class Log {
 public:
  static Log& Instance();

  void Initialize(const wchar_t* app_name, LogLevel min_level);
  void SetMinLevel(LogLevel level);
  LogLevel MinLevel() const { return min_level_; }
  void Shutdown();

  void Write(LogLevel level, std::string_view module, std::string_view message);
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

// Path redaction helper: returns e.g. "<file:3f2a…1b.jpg>".
std::string RedactPath(const wchar_t* path);

void LogMessage(LogLevel level, std::string_view module, std::string_view message);

}  // namespace qpk

#define QPK_LOG_ERROR(module, msg) ::qpk::LogMessage(::qpk::LogLevel::Error, module, msg)
#define QPK_LOG_WARN(module, msg) ::qpk::LogMessage(::qpk::LogLevel::Warning, module, msg)
#define QPK_LOG_INFO(module, msg) ::qpk::LogMessage(::qpk::LogLevel::Info, module, msg)
#define QPK_LOG_DEBUG(module, msg) ::qpk::LogMessage(::qpk::LogLevel::Debug, module, msg)
