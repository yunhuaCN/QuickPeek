#include "qpk/common/log.h"

#include <windows.h>

#include <chrono>
#include <cstdio>
#include <mutex>
#include <vector>

namespace qpk {
namespace {

constexpr size_t kMaxLogBytes = 4u * 1024u * 1024u;

const char* LevelName(LogLevel level) {
  switch (level) {
    case LogLevel::Error:
      return "ERROR";
    case LogLevel::Warning:
      return "WARN";
    case LogLevel::Info:
      return "INFO";
    case LogLevel::Debug:
      return "DEBUG";
    default:
      return "INFO";
  }
}

}  // namespace

struct Log::Impl {
  std::mutex mutex;
  FILE* file = nullptr;
  std::wstring path;
};

Log& Log::Instance() {
  static Log instance;
  return instance;
}

void Log::Initialize(const wchar_t* app_name, LogLevel min_level) {
  if (impl_ != nullptr) return;
  min_level_ = min_level;
  auto* impl = new Impl();

  std::wstring dir;
  wchar_t base[MAX_PATH]{};
  if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_LOCAL_APPDATA, nullptr, 0, base))) {
    dir = std::wstring(base) + L"\\QuickPeek\\logs";
  } else {
    dir = L".\\logs";
  }
  CreateDirectoryW((std::wstring(base) + L"\\QuickPeek").c_str(), nullptr);
  CreateDirectoryW(dir.c_str(), nullptr);

  wchar_t stamp[64]{};
  SYSTEMTIME now{};
  GetLocalTime(&now);
  swprintf_s(stamp, std::size(stamp), L"%04u%02u%02u", now.wYear, now.wMonth, now.wDay);
  impl->path = dir + L"\\" + app_name + L"-" + stamp + L".log";

  impl->file = _wfopen(impl->path.c_str(), L"ab");
  impl_ = impl;
  Write(LogLevel::Info, app_name, "log initialized");
}

void Log::SetMinLevel(LogLevel level) { min_level_ = level; }

void Log::Write(LogLevel level, std::string_view module, std::string_view message) {
  Impl* impl = impl_;
  if (impl == nullptr || level > min_level_ || impl->file == nullptr) return;

  SYSTEMTIME now{};
  GetLocalTime(&now);
  char line[1024];
  _snprintf_s(line, sizeof(line), _TRUNCATE, "%04u-%02u-%02u %02u:%02u:%02u.%03u %-5s [%.*s] %.*s\n",
              now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond,
              now.wMilliseconds, LevelName(level), static_cast<int>(module.size()), module.data(),
              static_cast<int>(message.size()), message.data());

  std::lock_guard<std::mutex> lock(impl->mutex);
  std::fwrite(line, 1, std::strlen(line), impl->file);
  std::fflush(impl->file);
}

void Log::Flush() {
  Impl* impl = impl_;
  if (impl == nullptr) return;
  std::lock_guard<std::mutex> lock(impl->mutex);
  if (impl->file != nullptr) std::fflush(impl->file);
}

void Log::Shutdown() {
  Impl* impl = impl_;
  if (impl == nullptr) return;
  {
    std::lock_guard<std::mutex> lock(impl->mutex);
    if (impl->file != nullptr) {
      std::fclose(impl->file);
      impl->file = nullptr;
    }
  }
  delete impl;
  impl_ = nullptr;
}

std::string RedactPath(const wchar_t* path) {
  if (path == nullptr || *path == L'\0') return "<file:unknown>";
  std::wstring text(path);

  wchar_t ext_buffer[64]{};
  const wchar_t* dot = wcsrchr(path, L'.');
  if (dot != nullptr) _snwprintf_s(ext_buffer, std::size(ext_buffer), _TRUNCATE, L"%s", dot);

  std::wstring bare = text;
  // FNV-1a over the path bytes gives a stable short tag without leaking the path.
  uint64_t hash = 0xcbf29ce484222325ull;
  for (wchar_t ch : bare) {
    hash ^= static_cast<uint64_t>(static_cast<uint16_t>(ch));
    hash *= 0x100000001b3ull;
  }
  char out[160];
  _snprintf_s(out, sizeof(out), _TRUNCATE, "<file:%016llx%s>",
              static_cast<unsigned long long>(hash),
              WideToUtf8(ext_buffer).c_str());
  return out;
}

void LogMessage(LogLevel level, std::string_view module, std::string_view message) {
  Log::Instance().Write(level, module, message);
}

}  // namespace qpk
