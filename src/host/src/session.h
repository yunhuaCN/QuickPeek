#pragma once

#include <windows.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "qpk/common/error_code.h"
#include "qpk/preview/ipreview_provider.h"

namespace qpk::host {

class Gfx;

// UI-side sink implemented by the App. All calls arrive on the UI thread.
class SessionDelegate {
 public:
  virtual ~SessionDelegate() = default;
  virtual void OnRepaintRequested() = 0;
  virtual void OnReady(uint32_t seq, preview::ContentKind kind) = 0;
  virtual void OnFirstFrame(uint32_t seq, uint32_t elapsed_ms) = 0;
  virtual void OnError(uint32_t seq, ErrorCode code, std::wstring detail) = 0;
  virtual void EnsureWindowVisible() = 0;
};

enum class SessionPhase { Idle, Loading, Ready, Error, Suspended };

// Owns the provider registry, the current preview request and the single IO
// thread that serializes provider Open calls. D3D/ImGui are touched only on
// the UI thread; IO-thread callbacks marshal back through window messages.
class Session : public preview::IPreviewHost {
 public:
  explicit Session(SessionDelegate& delegate);
  ~Session();

  void Bind(Gfx* gfx, HWND hwnd, DWORD ui_thread_id);

  // UI thread: starts a new request, closing any previous provider first.
  void StartRequest(preview::PreviewRequest request, bool owns_handle);
  void CancelCurrent(uint32_t seq);
  void CloseProvider();
  void Suspend();
  void Retry();
  void ShutdownIo();

  // UI thread: per-frame provider rendering and input forwarding.
  void RenderFrame(ImDrawList* draw_list, const preview::Rect& content);
  void FeedInput(const preview::InputEvent& event);

  void OnOpenDone(uint32_t seq);
  // Takes ownership of the marshaled CallbackMsg carried in lParam.
  void ApplyHostCallback(LPARAM lparam);

  bool NeedsRepaint() const { return dirty_.load(); }
  void ClearDirty() { dirty_.store(false); }
  bool HasActiveSession() const { return provider_ != nullptr; }
  uint32_t Seq() const { return seq_; }
  preview::ContentKind Kind() const;
  bool IsError() const { return phase_ == SessionPhase::Error; }

  // ---- IPreviewHost (may be invoked from the IO thread) --------------------
  void RequestRepaint() override;
  void SetStatus(const std::wstring& text, float progress) override;
  void ReportError(ErrorCode code, const std::wstring& detail) override;
  void SetContentSize(float width, float height) override;
  ImTextureID CreateTextureFromBgra(const void* pixels, int width, int height) override;
  void DestroyTexture(ImTextureID texture) override;

  // Snapshot for the chrome overlay.
  std::wstring FileName() const { return request_.display_name; }
  std::wstring StatusText() const { return status_; }
  bool Loading() const { return phase_ == SessionPhase::Loading; }
  bool HasError() const { return phase_ == SessionPhase::Error; }
  qpk::ErrorCode GetErrorCode() const { return error_code_; }
  std::wstring ErrorDetail() const { return error_detail_; }
  float ContentWidth() const { return content_w_; }
  float ContentHeight() const { return content_h_; }

 private:
  enum class CallbackKind { Repaint, Status, Error, ContentSize };
  struct CallbackMsg {
    CallbackKind kind;
    uint32_t seq = 0;
    std::wstring text;
    float progress = 0.0f;
    float width = 0.0f;
    float height = 0.0f;
    qpk::ErrorCode code = qpk::ErrorCode::Ok;
  };

  void PostCallback(std::unique_ptr<CallbackMsg> msg);
  void ApplyCallback(std::unique_ptr<CallbackMsg> msg);
  void IoThreadMain();
  void ResetState();

  SessionDelegate& delegate_;
  Gfx* gfx_ = nullptr;
  HWND hwnd_ = nullptr;
  DWORD ui_thread_id_ = 0;

  std::vector<preview::ProviderPtr> registry_;
  preview::IPreviewProvider* provider_ = nullptr;
  preview::PreviewRequest request_;
  bool owns_handle_ = false;

  uint32_t seq_ = 0;
  SessionPhase phase_ = SessionPhase::Idle;
  std::wstring status_;
  float progress_ = 0.0f;
  qpk::ErrorCode error_code_ = qpk::ErrorCode::Ok;
  std::wstring error_detail_;
  float content_w_ = 0.0f;
  float content_h_ = 0.0f;

  bool ready_reported_ = false;
  bool first_frame_reported_ = false;
  std::chrono::steady_clock::time_point open_start_{};

  std::atomic<bool> dirty_{false};

  std::thread io_;
  std::mutex io_mu_;
  std::condition_variable io_cv_;
  bool io_stop_ = false;
  bool io_pending_ = false;
  preview::PreviewRequest io_request_;
};

}  // namespace qpk::host
