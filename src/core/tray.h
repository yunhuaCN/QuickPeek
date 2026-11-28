#pragma once

#include <windows.h>
#include <shellapi.h>

namespace qpk::core {

constexpr UINT kTrayCmdPause = 1;
constexpr UINT kTrayCmdSettings = 2;
constexpr UINT kTrayCmdLogs = 3;
constexpr UINT kTrayCmdExit = 4;

// Resident tray icon. Menu commands are reported through the owner window's
// WM_COMMAND so the message loop stays in main.cpp.
class Tray {
 public:
  Tray() = default;
  ~Tray();

  Tray(const Tray&) = delete;
  Tray& operator=(const Tray&) = delete;

  bool Create(HWND owner, UINT callback_message, HINSTANCE instance);
  void Destroy();
  void ShowBalloon(const wchar_t* text);
  void ShowContextMenu(HWND owner, bool paused);

 private:
  NOTIFYICONDATAW data_{};
  UINT callback_message_ = 0;
  bool created_ = false;
};

}  // namespace qpk::core
