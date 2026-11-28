#include "tray.h"

#include <shellapi.h>

namespace qpk::core {

Tray::~Tray() { Destroy(); }

bool Tray::Create(HWND owner, UINT callback_message, HINSTANCE instance) {
  data_ = {};
  data_.cbSize = sizeof(data_);
  data_.hWnd = owner;
  data_.uID = 1;
  data_.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
  data_.uCallbackMessage = callback_message;
  data_.hIcon = LoadIconW(instance, IDI_APPLICATION);
  if (data_.hIcon == nullptr) {
    data_.hIcon = ExtractIconW(GetModuleHandleW(nullptr), L"shell32.dll", 0);
  }
  wcscpy_s(data_.szTip, L"QuickPeek");
  callback_message_ = callback_message;
  created_ = Shell_NotifyIconW(NIM_ADD, &data_) != FALSE;
  return created_;
}

void Tray::Destroy() {
  if (created_) {
    Shell_NotifyIconW(NIM_DELETE, &data_);
    created_ = false;
  }
}

void Tray::ShowBalloon(const wchar_t* text) {
  if (!created_) return;
  data_.uFlags = NIF_INFO;
  wcscpy_s(data_.szInfoTitle, L"QuickPeek");
  wcscpy_s(data_.szInfo, text);
  data_.dwInfoFlags = NIIF_INFO;
  Shell_NotifyIconW(NIM_MODIFY, &data_);
}

void Tray::ShowContextMenu(HWND owner, bool paused) {
  HMENU menu = CreatePopupMenu();
  AppendMenuW(menu, MF_STRING | (paused ? MF_CHECKED : 0), kTrayCmdPause,
              paused ? L"恢复预览" : L"暂停预览");
  AppendMenuW(menu, MF_STRING, kTrayCmdSettings, L"打开设置目录");
  AppendMenuW(menu, MF_STRING, kTrayCmdLogs, L"打开日志目录");
  AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  AppendMenuW(menu, MF_STRING, kTrayCmdExit, L"退出");

  POINT cursor{};
  GetCursorPos(&cursor);
  SetForegroundWindow(owner);
  TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, cursor.x, cursor.y, 0, owner,
                 nullptr);
  DestroyMenu(menu);
}

}  // namespace qpk::core
