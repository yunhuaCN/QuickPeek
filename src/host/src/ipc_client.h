#pragma once

#include <windows.h>

#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "qpk/common/error_code.h"
#include "qpk/common/ipc.h"
#include "qpk/preview/ipreview_provider.h"

namespace qpk::host {

// Named-pipe IPC client. The single reader thread owns all pipe I/O: inbound
// messages are parsed there, and outbound messages are queued by the UI thread
// and drained on the reader thread. A blocked blocking-mode ReadFile would
// otherwise serialize against a concurrent WriteFile on the same pipe object,
// so writes must never run on a second thread.
class PipeClient {
 public:
  class Sink {
   public:
    virtual ~Sink() = default;
    virtual void OnMessage(const ipc::Message& message) = 0;
    virtual void OnPipeBroken() = 0;
  };

  ~PipeClient();

  // Retries for up to 500ms at 10ms intervals; false when no pipe appeared.
  bool Connect(const std::wstring& pipe_name, Sink& sink);
  void Disconnect();

  bool Connected() const { return pipe_ != INVALID_HANDLE_VALUE; }

  bool SendHello(uint32_t pid, uint32_t capabilities);
  bool SendReady(uint32_t seq, preview::ContentKind kind);
  bool SendFirstFrame(uint32_t seq, uint32_t elapsed_ms);
  bool SendError(uint32_t seq, ErrorCode code, std::wstring detail);
  bool SendClose(ipc::CloseReason reason);
  bool SendHeartbeat(uint32_t frame, uint32_t memory_mb);

 private:
  struct QueuedMessage {
    ipc::MessageType type;
    uint64_t seq = 0;
    std::vector<std::byte> payload;
    std::wstring text;
  };

  bool Enqueue(ipc::MessageType type, uint64_t seq, const void* payload,
               uint32_t payload_size, std::wstring_view text = {});
  void ReaderMain();
  void DrainOutgoing();

  HANDLE pipe_ = INVALID_HANDLE_VALUE;
  HANDLE wake_event_ = INVALID_HANDLE_VALUE;
  std::mutex queue_mu_;
  std::deque<QueuedMessage> out_queue_;
  std::thread reader_;
  Sink* sink_ = nullptr;
};

}  // namespace qpk::host
