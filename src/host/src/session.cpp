#include "session.h"

#include "gfx.h"
#include "host_common.h"
#include "qpk/common/log.h"
#include "qpk/common/strings.h"
#include "qpk/providers/registry.h"

namespace qpk::host {
namespace {

// Decode runs on the IO thread. An access violation inside a provider reaches
// the process-level unhandled exception filter installed in main.cpp.
void RunOpen(preview::IPreviewProvider& provider, const preview::PreviewRequest& request,
             preview::IPreviewHost& host) {
  provider.Open(request, host);
}

}  // namespace

Session::Session(SessionDelegate& delegate) : delegate_(delegate) {
  registry_ = providers::CreateDefaultProviders();
  QPK_LOG_INFO("host", "provider registry built");
}

Session::~Session() { ShutdownIo(); }

void Session::Bind(Gfx* gfx, HWND hwnd, DWORD ui_thread_id) {
  gfx_ = gfx;
  hwnd_ = hwnd;
  ui_thread_id_ = ui_thread_id;
  if (!io_.joinable()) io_ = std::thread(&Session::IoThreadMain, this);
}

void Session::ResetState() {
  phase_ = SessionPhase::Idle;
  status_.clear();
  progress_ = 0.0f;
  error_code_ = ErrorCode::Ok;
  error_detail_.clear();
  content_w_ = content_h_ = 0.0f;
  ready_reported_ = false;
  first_frame_reported_ = false;
  dirty_.store(false);
}

void Session::StartRequest(preview::PreviewRequest request, bool owns_handle) {
  CloseProvider();

  request_ = std::move(request);
  owns_handle_ = owns_handle;
  seq_ = request_.seq;
  phase_ = SessionPhase::Loading;
  open_start_ = std::chrono::steady_clock::now();

  provider_ = providers::SelectProvider(registry_, request_);
  if (provider_ == nullptr) {
    qpk::Log::Instance().Write(qpk::LogLevel::Warning, "host",
                               "no provider matched, unsupported format",
                               ErrorCode::UnsupportedFormat,
                               qpk::WideToUtf8(request_.extension));
    ReportError(ErrorCode::UnsupportedFormat, L"暂不支持预览该格式");
    return;
  }
  qpk::Log::Instance().Write(qpk::LogLevel::Info, "host", "provider selected",
                             ErrorCode::Ok, qpk::WideToUtf8(request_.extension));

  dirty_.store(true);
  delegate_.EnsureWindowVisible();

  {
    std::lock_guard<std::mutex> lock(io_mu_);
    io_request_ = request_;
    io_pending_ = true;
  }
  io_cv_.notify_one();
}

void Session::CancelCurrent(uint32_t seq) {
  if (seq != 0 && seq == seq_) CloseProvider();
}

void Session::CloseProvider() {
  if (provider_ != nullptr) {
    provider_->Close();
    provider_ = nullptr;
  }
  if (owns_handle_ && request_.file != nullptr) {
    CloseHandle(request_.file);
    request_.file = nullptr;
  }
  owns_handle_ = false;
  ResetState();
}

void Session::Suspend() {
  if (provider_ != nullptr) provider_->Suspend();
  if (phase_ != SessionPhase::Error) phase_ = SessionPhase::Suspended;
}

void Session::Retry() {
  if (phase_ != SessionPhase::Error && phase_ != SessionPhase::Ready) return;
  phase_ = SessionPhase::Loading;
  error_code_ = ErrorCode::Ok;
  error_detail_.clear();
  ready_reported_ = false;
  first_frame_reported_ = false;
  open_start_ = std::chrono::steady_clock::now();
  dirty_.store(true);
  {
    std::lock_guard<std::mutex> lock(io_mu_);
    io_request_ = request_;
    io_pending_ = true;
  }
  io_cv_.notify_one();
}

void Session::ShutdownIo() {
  {
    std::lock_guard<std::mutex> lock(io_mu_);
    io_stop_ = true;
  }
  io_cv_.notify_one();
  if (io_.joinable()) io_.join();
}

void Session::IoThreadMain() {
  while (true) {
    preview::PreviewRequest request;
    {
      std::unique_lock<std::mutex> lock(io_mu_);
      io_cv_.wait(lock, [&] { return io_stop_ || io_pending_; });
      if (io_stop_) return;
      io_pending_ = false;
      request = io_request_;
    }
    if (provider_ != nullptr) RunOpen(*provider_, request, *this);
    PostMessageW(hwnd_, kWmAppOpenDone, static_cast<WPARAM>(request.seq), 0);
  }
}

void Session::ApplyHostCallback(LPARAM lparam) {
  ApplyCallback(std::unique_ptr<CallbackMsg>(reinterpret_cast<CallbackMsg*>(lparam)));
}

void Session::OnOpenDone(uint32_t seq) {
  if (seq != seq_) return;  // stale result for a superseded request
  QPK_LOG_INFO("host", "provider open finished");
  if (phase_ != SessionPhase::Error) {
    ready_reported_ = true;
    if (provider_ != nullptr) delegate_.OnReady(seq_, provider_->Kind());
  }
  dirty_.store(true);
}

void Session::RenderFrame(ImDrawList* draw_list, const preview::Rect& content) {
  if (provider_ == nullptr) return;
  if (phase_ != SessionPhase::Error) provider_->Render(draw_list, content);

  if (ready_reported_ && !first_frame_reported_) {
    first_frame_reported_ = true;
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - open_start_);
    delegate_.OnFirstFrame(seq_, static_cast<uint32_t>(elapsed.count()));
  }
}

void Session::FeedInput(const preview::InputEvent& event) {
  if (provider_ == nullptr || phase_ == SessionPhase::Error) return;
  if (provider_->OnInput(event)) dirty_.store(true);
}

preview::ContentKind Session::Kind() const {
  return provider_ != nullptr ? provider_->Kind() : preview::ContentKind::None;
}

// ---- IPreviewHost -----------------------------------------------------------

void Session::PostCallback(std::unique_ptr<CallbackMsg> msg) {
  if (hwnd_ == nullptr) return;
  PostMessageW(hwnd_, kWmAppHostCallback, 0, reinterpret_cast<LPARAM>(msg.release()));
}

void Session::ApplyCallback(std::unique_ptr<CallbackMsg> msg) {
  if (msg->seq != 0 && msg->seq != seq_) return;  // drop stale provider results
  switch (msg->kind) {
    case CallbackKind::Repaint:
      dirty_.store(true);
      break;
    case CallbackKind::Status:
      status_ = std::move(msg->text);
      progress_ = msg->progress;
      dirty_.store(true);
      break;
    case CallbackKind::Error:
      error_code_ = msg->code;
      error_detail_ = std::move(msg->text);
      phase_ = SessionPhase::Error;
      dirty_.store(true);
      delegate_.OnError(seq_, error_code_, error_detail_);
      break;
    case CallbackKind::ContentSize:
      content_w_ = msg->width;
      content_h_ = msg->height;
      break;
  }
}

void Session::RequestRepaint() {
  dirty_.store(true);
  if (GetCurrentThreadId() == ui_thread_id_) {
    delegate_.OnRepaintRequested();
  } else {
    auto msg = std::make_unique<CallbackMsg>();
    msg->kind = CallbackKind::Repaint;
    msg->seq = seq_;
    PostCallback(std::move(msg));
  }
}

void Session::SetStatus(const std::wstring& text, float progress) {
  auto msg = std::make_unique<CallbackMsg>();
  msg->kind = CallbackKind::Status;
  msg->seq = seq_;
  msg->text = text;
  msg->progress = progress;
  if (GetCurrentThreadId() == ui_thread_id_) {
    ApplyCallback(std::move(msg));
  } else {
    PostCallback(std::move(msg));
  }
}

void Session::ReportError(qpk::ErrorCode code, const std::wstring& detail) {
  auto msg = std::make_unique<CallbackMsg>();
  msg->kind = CallbackKind::Error;
  msg->seq = seq_;
  msg->code = code;
  msg->text = detail;
  if (GetCurrentThreadId() == ui_thread_id_) {
    ApplyCallback(std::move(msg));
  } else {
    PostCallback(std::move(msg));
  }
}

void Session::SetContentSize(float width, float height) {
  auto msg = std::make_unique<CallbackMsg>();
  msg->kind = CallbackKind::ContentSize;
  msg->seq = seq_;
  msg->width = width;
  msg->height = height;
  if (GetCurrentThreadId() == ui_thread_id_) {
    ApplyCallback(std::move(msg));
  } else {
    PostCallback(std::move(msg));
  }
}

ImTextureID Session::CreateTextureFromBgra(const void* pixels, int width, int height) {
  if (gfx_ == nullptr) return 0;
  return gfx_->CreateTextureFromBgra(pixels, width, height);
}

void Session::DestroyTexture(ImTextureID texture) {
  if (gfx_ != nullptr) gfx_->DestroyTexture(texture);
}

}  // namespace qpk::host
