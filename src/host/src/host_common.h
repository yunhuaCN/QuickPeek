#pragma once

#include <windows.h>

#include <cstdint>
#include <string>

namespace qpk::host {

// Window class name must stay in sync with the Core side that locates the Host
// window by class name while polling for launch completion.
inline constexpr const wchar_t* kWindowClass = L"QuickPeek.HostWindow";

// Custom window messages. WPARAM/LPARAM semantics are documented at the
// dispatch site in app.cpp.
inline constexpr UINT kWmAppIpcMessage = WM_APP + 1;   // LPARAM: owned Message*
inline constexpr UINT kWmAppPipeBroken = WM_APP + 2;
inline constexpr UINT kWmAppHostCallback = WM_APP + 3; // WPARAM: CallbackKind
inline constexpr UINT kWmAppOpenDone = WM_APP + 4;     // WPARAM: seq
inline constexpr UINT kWmAppFocusCheck = WM_APP + 5;   // timer
inline constexpr UINT kWmAppHeartbeat = WM_APP + 6;    // timer
inline constexpr UINT kWmAppIdleCheck = WM_APP + 7;    // timer
inline constexpr UINT kWmAppProbeEvent = WM_APP + 8;   // probe signaling

// Timer identifiers.
inline constexpr UINT_PTR kFocusTimerId = 1;
inline constexpr UINT_PTR kHeartbeatTimerId = 2;
inline constexpr UINT_PTR kIdleTimerId = 3;

// Focus polling interval and idle exit threshold, per process contract.
inline constexpr UINT kFocusPollMs = 120;
inline constexpr UINT kHeartbeatMs = 2000;
inline constexpr uint32_t kIdleExitSeconds = 60;

// Capability bits reported in the Hello message.
inline constexpr uint32_t kCapBgraTextures = 1u << 0;

// Clamped preview window bounds (physical pixels before DPI scaling).
inline constexpr int kMinWindowW = 480;
inline constexpr int kMinWindowH = 320;
inline constexpr int kMaxWindowW = 1280;
inline constexpr int kMaxWindowH = 860;
inline constexpr double kWorkAreaRatio = 0.70;

// Owned HANDLE RAII wrapper: closes the handle on destruction, never throws.
class UniqueHandle {
 public:
  UniqueHandle() = default;
  explicit UniqueHandle(HANDLE h) : handle_(h) {}
  UniqueHandle(const UniqueHandle&) = delete;
  UniqueHandle& operator=(const UniqueHandle&) = delete;

  ~UniqueHandle() { Reset(); }

  void Reset(HANDLE h = nullptr) {
    if (handle_ != nullptr && handle_ != INVALID_HANDLE_VALUE) {
      CloseHandle(handle_);
    }
    handle_ = h;
  }

  HANDLE Get() const { return handle_; }
  bool Valid() const { return handle_ != nullptr && handle_ != INVALID_HANDLE_VALUE; }
  HANDLE Release() {
    HANDLE h = handle_;
    handle_ = nullptr;
    return h;
  }

 private:
  HANDLE handle_ = nullptr;
};

// Builds the pipe name from the raw argument; the Core side supplies the full
// "\\.\pipe\..." name so the Host never has to reconstruct naming rules.
std::wstring NormalizePipeName(const std::wstring& argument);

// Reads the system light/dark theme preference; falls back to dark when the
// registry value cannot be read.
bool SystemThemeDark();

// OS build number (e.g. 22631); 0 when RtlGetVersion reports nothing usable.
uint32_t OsBuildNumber();

}  // namespace qpk::host
