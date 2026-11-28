#pragma once

#include <windows.h>

#include <cstdint>
#include <memory>
#include <string>

#include "qpk/common/error_code.h"
#include "qpk/common/ipc.h"
#include "unique_handle.h"

namespace qpk::core {

// Owns the Core -> Host pipe topology: standby prewarm instance, one active
// preview instance, duplicated read-only file handles, crash isolation and
// job-object cleanup. All calls run on the Core UI thread; pipe I/O uses
// short timeouts and never throws.
class Broker {
 public:
  Broker();
  ~Broker();

  Broker(const Broker&) = delete;
  Broker& operator=(const Broker&) = delete;

  // Make sure one standby host is connected and waiting.
  void EnsurePrewarm();

  // Hand `path` to a host for preview. Reuses a ready host, starts one if
  // needed. Returns false when the file cannot be handed over; `code_out`
  // carries the mapped reason and `seq_out` the assigned sequence number.
  bool OpenPreview(const std::wstring& path, uint32_t& seq_out, ErrorCode& code_out);

  // Ask the current host to dismiss its window.
  void ClosePreview(ipc::CloseReason reason);

  // Drain host pipe messages and detect exited hosts. Call on every UI loop.
  void Pump();

  bool HasActivePreview() const;
  bool IsHostAlive() const;
  ErrorCode LastError() const { return last_error_; }

  // Blocking waits used only by the --diag* self-test entry points.
  bool WaitForHello(uint32_t timeout_ms);
  bool WaitForOutcome(uint32_t timeout_ms, uint32_t& elapsed_ms, ErrorCode& code_out);

  // Drop every host through the job object and release all handles.
  void Shutdown();

  // Test seam: terminate every host as if it crashed, for restart checks.
  void KillHostsForDiagnostics();

 private:
  struct HostInstance;

  std::unique_ptr<HostInstance> Spawn(bool prewarm, ErrorCode& code_out);
  bool CreatePipe(HostInstance& host, ErrorCode& code_out);
  bool LaunchProcess(HostInstance& host, bool prewarm, ErrorCode& code_out);
  bool AwaitConnection(HostInstance& host, uint32_t timeout_ms);
  bool AwaitHello(HostInstance& host, uint32_t timeout_ms, ErrorCode& code_out);
  void DiscardActive();
  void ReapIfDead(HostInstance& host);
  void PumpInstance(HostInstance& host);
  std::wstring ResolveHostExe() const;

  std::unique_ptr<HostInstance> active_;
  std::unique_ptr<HostInstance> prewarm_;
  UniqueHandle job_;
  uint32_t nonce_ = 0;
  uint32_t next_seq_ = 0;
  ErrorCode last_error_ = ErrorCode::Ok;
};

}  // namespace qpk::core
