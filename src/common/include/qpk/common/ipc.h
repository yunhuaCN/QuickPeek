#pragma once

#include <windows.h>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace qpk::ipc {

// Wire protocol qpk-1. Version mismatch is a hard failure: Host refuses to run
// against a Core from another build.
inline constexpr uint32_t kMagic = 0x51504B31u;  // 'QPK1'
inline constexpr uint16_t kVersion = 1;
inline constexpr uint32_t kMaxMessageSize = 64u * 1024u;

inline constexpr const wchar_t* kPipePrefix = L"\\\\.\\pipe\\QuickPeek.Host.";
inline constexpr const wchar_t* kSharedMemoryPrefix = L"QuickPeek.SM.";

enum class MessageType : uint16_t {
  Hello = 1,
  OpenFile = 2,
  Cancel = 3,
  Resize = 4,
  Input = 5,
  Ready = 6,
  FirstFrame = 7,
  Error = 8,
  Close = 9,
  Heartbeat = 10,
  Shutdown = 11,
};

#pragma pack(push, 1)
struct IpcHeader {
  uint32_t magic;
  uint16_t version;
  uint16_t type;   // MessageType
  uint32_t size;   // payload bytes, excluding header
  uint64_t seq;    // request/response correlation
};
static_assert(sizeof(IpcHeader) == 20, "IpcHeader must stay 20 bytes on the wire");

// Host -> Core, first message after connect.
struct HelloPayload {
  uint32_t pid;
  uint32_t capabilities;  // Capability flags
};

// Core -> Host. A read-only handle duplicated into the Host process. Paths are
// never used as read credentials; `text` only carries the display name.
struct OpenFilePayload {
  uint64_t handle;      // HANDLE value valid in Host
  uint64_t size;
  uint64_t mtime;       // FILETIME as uint64
  uint32_t seq;
  uint32_t flags;       // OpenFileFlags
  uint32_t name_bytes;  // UTF-16 bytes appended after this struct
  uint32_t reserved;
};

enum OpenFileFlags : uint32_t {
  kFlagCloudPlaceholder = 1u << 0,
  kFlagNetworkPath = 1u << 1,
};

struct CancelPayload {
  uint32_t seq;
  uint32_t reserved;
};

struct ResizePayload {
  uint32_t width;   // physical pixels of the client area
  uint32_t height;
  uint32_t dpi;
  uint32_t flags;   // 1 = window visible
};

struct InputPayload {
  int32_t key;       // virtual key or -1
  float wheel;
  float x;           // client coordinates, DIPs
  float y;
  uint32_t kind;     // InputKind
  uint32_t down;
};

enum class InputKind : uint32_t {
  KeyDown = 0,
  KeyUp = 1,
  Char = 2,
  MouseMove = 3,
  MouseWheel = 4,
  MouseButton = 5,
};

struct ReadyPayload {
  uint32_t seq;
  uint32_t kind;   // ContentKind, for telemetry and title hints
};

struct FirstFramePayload {
  uint32_t seq;
  uint32_t elapsed_ms;
};

// Host -> Core. `text` appended after struct is a redacted diagnostic detail.
struct ErrorPayload {
  uint32_t seq;
  int32_t code;           // qpk::ErrorCode
  uint32_t detail_bytes;  // UTF-16 bytes appended after this struct
  uint32_t reserved;
};

struct ClosePayload {
  uint32_t reason;
  uint32_t reserved;
};

enum class CloseReason : uint32_t {
  UserRequest = 0,
  FocusLost = 1,
  Replaced = 2,
  HostIdle = 3,
  CoreShutdown = 4,
};

struct HeartbeatPayload {
  uint32_t frame;
  uint32_t memory_mb;
};
#pragma pack(pop)

struct Message {
  MessageType type{};
  uint64_t seq = 0;
  std::vector<std::byte> payload;  // raw struct bytes
  std::wstring text;               // trailing UTF-16 string, when present

  template <typename T>
  const T* As() const {
    if (payload.size() < sizeof(T)) return nullptr;
    return reinterpret_cast<const T*>(payload.data());
  }
};

std::wstring MakePipeName(uint32_t pid, uint32_t nonce);
std::wstring MakeSharedMemoryName(uint32_t pid, uint32_t nonce);

// Payload bytes of a struct followed by an optional UTF-16 string.
template <typename T>
uint32_t PayloadSizeWith(const std::wstring_view text) {
  return static_cast<uint32_t>(sizeof(T) + text.size() * sizeof(wchar_t));
}

bool WriteMessage(HANDLE pipe, MessageType type, uint64_t seq, const void* payload,
                  uint32_t payload_size, std::wstring_view text = {});
bool ReadMessage(HANDLE pipe, Message& out);

// Structural helpers shared by Core and Host.
bool BuildOpenFileMessage(const OpenFilePayload& payload, std::wstring_view display_name,
                          Message& out);
bool ParseOpenFileMessage(const Message& in, OpenFilePayload& payload, std::wstring& display_name);

bool BuildErrorMessage(const ErrorPayload& payload, std::wstring_view detail, Message& out);
bool ParseErrorMessage(const Message& in, ErrorPayload& payload, std::wstring& detail);

}  // namespace qpk::ipc
