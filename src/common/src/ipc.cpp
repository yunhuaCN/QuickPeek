#include "qpk/common/ipc.h"

#include <cstring>
#include <vector>

namespace qpk::ipc {
namespace {

std::wstring FormatName(const wchar_t* prefix, uint32_t pid, uint32_t nonce) {
  wchar_t buffer[128]{};
  swprintf_s(buffer, std::size(buffer), L"%s%u.%08x", prefix, pid, nonce);
  return buffer;
}

// Message-mode pipes may hand back a frame in several ReadFile calls;
// ERROR_MORE_DATA means the remainder of the frame is still coming.
bool ReadExact(HANDLE pipe, void* data, size_t size) {
  auto* cursor = static_cast<std::byte*>(data);
  size_t remaining = size;
  while (remaining > 0) {
    DWORD read = 0;
    const BOOL ok = ReadFile(pipe, cursor, static_cast<DWORD>(remaining), &read, nullptr);
    if (!ok && GetLastError() != ERROR_MORE_DATA) return false;
    if (read == 0 && !ok) return false;
    cursor += read;
    remaining -= read;
  }
  return true;
}

template <typename T>
bool SplitTrailingText(Message& out, uint32_t trailing_bytes) {
  if (trailing_bytes % sizeof(wchar_t) != 0) return false;
  if (sizeof(T) + trailing_bytes != out.payload.size()) return false;
  const auto* text = reinterpret_cast<const wchar_t*>(out.payload.data() + sizeof(T));
  out.text.assign(text, trailing_bytes / sizeof(wchar_t));
  return true;
}

}  // namespace

std::wstring MakePipeName(uint32_t pid, uint32_t nonce) {
  return FormatName(kPipePrefix, pid, nonce);
}

std::wstring MakeSharedMemoryName(uint32_t pid, uint32_t nonce) {
  return FormatName(kSharedMemoryPrefix, pid, nonce);
}

bool WriteMessage(HANDLE pipe, MessageType type, uint64_t seq, const void* payload,
                  uint32_t payload_size, std::wstring_view text) {
  if (payload_size > kMaxMessageSize) return false;
  const uint32_t text_bytes = static_cast<uint32_t>(text.size() * sizeof(wchar_t));
  const uint32_t total = payload_size + text_bytes;
  if (total > kMaxMessageSize) return false;

  IpcHeader header{};
  header.magic = kMagic;
  header.version = kVersion;
  header.type = static_cast<uint16_t>(type);
  header.size = total;
  header.seq = seq;

  std::vector<std::byte> frame(sizeof(IpcHeader) + total);
  std::memcpy(frame.data(), &header, sizeof(header));
  std::byte* cursor = frame.data() + sizeof(header);
  if (payload_size > 0 && payload != nullptr) {
    std::memcpy(cursor, payload, payload_size);
    cursor += payload_size;
  }
  if (text_bytes > 0 && text.data() != nullptr) {
    std::memcpy(cursor, text.data(), text_bytes);
  }

  DWORD written = 0;
  if (!WriteFile(pipe, frame.data(), static_cast<DWORD>(frame.size()), &written, nullptr)) {
    return false;
  }
  return written == frame.size();
}

bool ReadMessage(HANDLE pipe, Message& out) {
  IpcHeader header{};
  if (!ReadExact(pipe, &header, sizeof(header))) return false;
  if (header.magic != kMagic || header.version != kVersion) return false;
  if (header.size > kMaxMessageSize) return false;

  out = Message{};
  out.type = static_cast<MessageType>(header.type);
  out.seq = header.seq;
  if (header.size > 0) {
    out.payload.assign(header.size, std::byte{0});
    if (!ReadExact(pipe, out.payload.data(), header.size)) return false;
  }

  if (out.type == MessageType::OpenFile) {
    const OpenFilePayload* payload = out.As<OpenFilePayload>();
    if (payload == nullptr) return false;
    return SplitTrailingText<OpenFilePayload>(out, payload->name_bytes);
  }
  if (out.type == MessageType::Error) {
    const ErrorPayload* payload = out.As<ErrorPayload>();
    if (payload == nullptr) return false;
    return SplitTrailingText<ErrorPayload>(out, payload->detail_bytes);
  }
  return true;
}

bool BuildOpenFileMessage(const OpenFilePayload& payload, std::wstring_view display_name,
                          Message& out) {
  OpenFilePayload copy = payload;
  copy.name_bytes = static_cast<uint32_t>(display_name.size() * sizeof(wchar_t));
  if (sizeof(OpenFilePayload) + copy.name_bytes > kMaxMessageSize) return false;

  out.type = MessageType::OpenFile;
  out.seq = payload.seq;
  out.text.assign(display_name);
  out.payload.resize(sizeof(OpenFilePayload) + copy.name_bytes);
  std::memcpy(out.payload.data(), &copy, sizeof(copy));
  if (copy.name_bytes > 0) {
    std::memcpy(out.payload.data() + sizeof(copy), display_name.data(), copy.name_bytes);
  }
  return true;
}

bool ParseOpenFileMessage(const Message& in, OpenFilePayload& payload,
                          std::wstring& display_name) {
  if (in.type != MessageType::OpenFile) return false;
  if (in.payload.size() < sizeof(OpenFilePayload)) return false;
  const auto* raw = in.As<OpenFilePayload>();
  if (raw->name_bytes % sizeof(wchar_t) != 0) return false;
  if (sizeof(OpenFilePayload) + raw->name_bytes != in.payload.size()) return false;

  payload = *raw;
  display_name.assign(reinterpret_cast<const wchar_t*>(in.payload.data() + sizeof(OpenFilePayload)),
                      raw->name_bytes / sizeof(wchar_t));
  return true;
}

bool BuildErrorMessage(const ErrorPayload& payload, std::wstring_view detail, Message& out) {
  ErrorPayload copy = payload;
  copy.detail_bytes = static_cast<uint32_t>(detail.size() * sizeof(wchar_t));
  if (sizeof(ErrorPayload) + copy.detail_bytes > kMaxMessageSize) return false;

  out.type = MessageType::Error;
  out.seq = payload.seq;
  out.text.assign(detail);
  out.payload.resize(sizeof(ErrorPayload) + copy.detail_bytes);
  std::memcpy(out.payload.data(), &copy, sizeof(copy));
  if (copy.detail_bytes > 0) {
    std::memcpy(out.payload.data() + sizeof(copy), detail.data(), copy.detail_bytes);
  }
  return true;
}

bool ParseErrorMessage(const Message& in, ErrorPayload& payload, std::wstring& detail) {
  if (in.type != MessageType::Error) return false;
  if (in.payload.size() < sizeof(ErrorPayload)) return false;
  const auto* raw = in.As<ErrorPayload>();
  if (raw->detail_bytes % sizeof(wchar_t) != 0) return false;
  if (sizeof(ErrorPayload) + raw->detail_bytes != in.payload.size()) return false;

  payload = *raw;
  detail.assign(reinterpret_cast<const wchar_t*>(in.payload.data() + sizeof(ErrorPayload)),
                raw->detail_bytes / sizeof(wchar_t));
  return true;
}

}  // namespace qpk::ipc
