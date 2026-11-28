#pragma once

#include <windows.h>

#include <chrono>
#include <string>

#include "chrome.h"
#include "gfx.h"
#include "imgui_layer.h"
#include "ipc_client.h"
#include "session.h"
#include "window.h"

namespace qpk::host {

struct HostArgs {
  std::wstring pipe_name;
  uint32_t parent_pid = 0;
  bool prewarm = false;
  std::wstring file;
  bool probe = false;
  // Dev-only override that replays the WM_DPICHANGED rebuild path at startup.
  uint32_t dpi_override = 0;
};

// Top-level orchestrator: wires window, renderer, ImGui, session and IPC on the
// UI thread. Implements the session delegate and the pipe sink.
class App : public SessionDelegate, public PipeClient::Sink {
 public:
  explicit App(const HostArgs& args);
  ~App() override;

  int Run();

  // Window proc forwarder.
  LRESULT HandleMessage(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam);

  // Probe inspection hooks.
  int ClientWidth() const { return window_.ClientWidth(); }
  int ClientHeight() const { return window_.ClientHeight(); }
  UINT Dpi() const { return window_.Dpi(); }
  int ForegroundChanges() const { return foreground_changes_; }
  bool FirstFrameReported() const { return first_frame_reported_; }
  bool ErrorState() const { return session_.HasError(); }
  preview::ContentKind Kind() const { return session_.Kind(); }
  uint32_t ElapsedMs() const { return elapsed_ms_; }
  HANDLE OpenFileEvent() const { return openfile_event_; }

 private:
  // SessionDelegate
  void OnRepaintRequested() override;
  void OnReady(uint32_t seq, preview::ContentKind kind) override;
  void OnFirstFrame(uint32_t seq, uint32_t elapsed_ms) override;
  void OnError(uint32_t seq, ErrorCode code, std::wstring detail) override;
  void EnsureWindowVisible() override;

  // PipeClient::Sink
  void OnMessage(const ipc::Message& message) override;
  void OnPipeBroken() override;

  void DispatchIpc(const ipc::Message& message);
  void OpenDevFile();
  void RenderFrame();
  void HideAndRelease();
  void CloseUserRequest();
  void CloseByCore(ipc::CloseReason reason);
  void OnDeviceLoss();
  void OnTimer(UINT_PTR timer_id);
  void ApplyInput(const ipc::InputPayload& payload);

  // Shell actions exposed to the chrome buttons.
  void ActionOpenDefault();
  void ActionCopyPath();
  void ActionShowFolder();
  void ActionRetry();

  // Focus-lost teardown is only eligible after the window has activated once
  // or the first frame is already on screen; early foreground switches before
  // that must not close a preview that has not appeared.
  bool FocusEligible() const { return activated_once_ || first_frame_shown_; }

  HostArgs args_;
  PreviewWindow window_;
  Gfx gfx_;
  ImGuiLayer imgui_;
  Chrome chrome_;
  Session session_;
  PipeClient pipe_;

  bool running_ = true;
  bool visible_ = false;
  bool dark_ = true;
  bool first_frame_reported_ = false;
  bool first_frame_shown_ = false;
  bool activated_once_ = false;
  bool first_render_logged_ = false;
  uint32_t elapsed_ms_ = 0;
  int foreground_changes_ = 0;
  HWND recorded_foreground_ = nullptr;
  HANDLE openfile_event_ = nullptr;
  HANDLE probe_handle_ = nullptr;
  uint32_t frame_counter_ = 0;
  std::chrono::steady_clock::time_point last_open_time_{};
};

}  // namespace qpk::host
