#include "ipc_client.h"

#include "qpk/common/log.h"

namespace qpk::host {

namespace {
const char* MessageTypeName(ipc::MessageType type) {
  switch (type) {
    case ipc::MessageType::Hello: return "Hello";
    case ipc::MessageType::OpenFile: return "OpenFile";
    case ipc::MessageType::Cancel: return "Cancel";
    case ipc::MessageType::Resize: return "Resize";
    case ipc::MessageType::Input: return "Input";
    case ipc::MessageType::Ready: return "Ready";
    case ipc::MessageType::FirstFrame: return "FirstFrame";
    case ipc::MessageType::Error: return "Error";
    case ipc::MessageType::Close: return "Close";
    case ipc::MessageType::Heartbeat: return "Heartbeat";
    case ipc::MessageType::Shutdown: return "Shutdown";
    default: return "?";
  }
}
}  // namespace

PipeClient::~PipeClient() { Disconnect(); }

bool PipeClient::Connect(const std::wstring& pipe_name, Sink& sink) {
  sink_ = &sink;
  const DWORD deadline = GetTickCount() + 500;
  while (true) {
    HANDLE h = CreateFileW(pipe_name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                            OPEN_EXISTING, 0, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
      pipe_ = h;
      break;
    }
    if (GetTickCount() >= deadline) {
      QPK_LOG_WARN("host", "pipe connect timed out");
      return false;
    }
    Sleep(10);
  }

  DWORD mode = PIPE_READMODE_MESSAGE;
  SetNamedPipeHandleState(pipe_, &mode, nullptr, nullptr);

  wake_event_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
  reader_ = std::thread(&PipeClient::ReaderMain, this);
  QPK_LOG_INFO("host", "pipe connected, reader started");
  return true;
}

void PipeClient::Disconnect() {
  if (wake_event_ != INVALID_HANDLE_VALUE) {
    SetEvent(wake_event_);
  }
  if (pipe_ != INVALID_HANDLE_VALUE) {
    CloseHandle(pipe_);
    pipe_ = INVALID_HANDLE_VALUE;
  }
  if (reader_.joinable()) reader_.join();
  if (wake_event_ != INVALID_HANDLE_VALUE) {
    CloseHandle(wake_event_);
    wake_event_ = INVALID_HANDLE_VALUE;
  }
  sink_ = nullptr;
}

bool PipeClient::Enqueue(ipc::MessageType type, uint64_t seq, const void* payload,
                         uint32_t payload_size, std::wstring_view text) {
  if (!Connected()) return false;
  QueuedMessage msg;
  msg.type = type;
  msg.seq = seq;
  msg.text.assign(text);
  if (payload_size > 0 && payload != nullptr) {
    const auto* bytes = static_cast<const std::byte*>(payload);
    msg.payload.assign(bytes, bytes + payload_size);
  }
  {
    std::lock_guard<std::mutex> lock(queue_mu_);
    out_queue_.push_back(std::move(msg));
  }
  if (wake_event_ != INVALID_HANDLE_VALUE) SetEvent(wake_event_);
  return true;
}

bool PipeClient::SendHello(uint32_t pid, uint32_t capabilities) {
  ipc::HelloPayload payload{pid, capabilities};
  return Enqueue(ipc::MessageType::Hello, 0, &payload, sizeof(payload));
}

bool PipeClient::SendReady(uint32_t seq, preview::ContentKind kind) {
  ipc::ReadyPayload payload{static_cast<uint32_t>(seq), static_cast<uint32_t>(kind)};
  return Enqueue(ipc::MessageType::Ready, seq, &payload, sizeof(payload));
}

bool PipeClient::SendFirstFrame(uint32_t seq, uint32_t elapsed_ms) {
  ipc::FirstFramePayload payload{static_cast<uint32_t>(seq), elapsed_ms};
  return Enqueue(ipc::MessageType::FirstFrame, seq, &payload, sizeof(payload));
}

bool PipeClient::SendError(uint32_t seq, ErrorCode code, std::wstring detail) {
  ipc::ErrorPayload payload{};
  payload.seq = static_cast<uint32_t>(seq);
  payload.code = static_cast<int32_t>(code);
  payload.detail_bytes = static_cast<uint32_t>(detail.size() * sizeof(wchar_t));
  return Enqueue(ipc::MessageType::Error, seq, &payload, sizeof(payload), detail);
}

bool PipeClient::SendClose(ipc::CloseReason reason) {
  ipc::ClosePayload payload{static_cast<uint32_t>(reason), 0};
  return Enqueue(ipc::MessageType::Close, 0, &payload, sizeof(payload));
}

bool PipeClient::SendHeartbeat(uint32_t frame, uint32_t memory_mb) {
  ipc::HeartbeatPayload payload{frame, memory_mb};
  return Enqueue(ipc::MessageType::Heartbeat, 0, &payload, sizeof(payload));
}

void PipeClient::DrainOutgoing() {
  std::deque<QueuedMessage> local;
  {
    std::lock_guard<std::mutex> lock(queue_mu_);
    local.swap(out_queue_);
  }
  while (!local.empty()) {
    QueuedMessage msg = std::move(local.front());
    local.pop_front();
    const bool ok = ipc::WriteMessage(pipe_, msg.type, msg.seq, msg.payload.data(),
                                      static_cast<uint32_t>(msg.payload.size()), msg.text);
    if (!ok) {
      qpk::Log::Instance().Write(qpk::LogLevel::Warning, "host", "pipe write failed",
                                 qpk::ErrorCode::Ok, {}, {}, 0, MessageTypeName(msg.type));
    }
  }
}

void PipeClient::ReaderMain() {
  while (Connected()) {
    ResetEvent(wake_event_);
    HANDLE handles[2] = {pipe_, wake_event_};
    WaitForMultipleObjects(2, handles, FALSE, 100);

    DrainOutgoing();

    DWORD available = 0;
    if (!PeekNamedPipe(pipe_, nullptr, 0, nullptr, &available, nullptr)) break;
    if (available == 0) continue;

    ipc::Message message;
    if (!ipc::ReadMessage(pipe_, message)) {
      QPK_LOG_WARN("host", "pipe read failed, reader exiting");
      break;
    }
    qpk::Log::Instance().Write(qpk::LogLevel::Info, "host", "message received",
                               qpk::ErrorCode::Ok, {}, {}, 0,
                               MessageTypeName(message.type));
    if (sink_ != nullptr) sink_->OnMessage(message);
  }
  if (sink_ != nullptr) sink_->OnPipeBroken();
}

}  // namespace qpk::host
