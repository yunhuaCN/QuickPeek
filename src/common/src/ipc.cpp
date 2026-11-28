#include "qpk/common/ipc.h"

#include <cstdio>
#include <cstring>

namespace qpk::ipc {
namespace {

std::wstring FormatName(const wchar_t* prefix, uint32_t pid, uint32_t nonce) {
  wchar_t buffer[128];
  swprintf_s(buffer, std::size(buffer), L"%s%u.%08x", prefix, pid, nonce);
  return buffer;
}

bool WriteFully(HANDLE pipe, const void* data, size_t size) {
  const std::byte* cursor = static_cast<const std::byte*>(data);
  size_t remaining = size;
  while (remaining > 0) {
    DWORD written = 0;
    if (!WriteFile(pipe, cursor, static_cast<DWORD>(remaining), &written, nullptr)) {
      return false;
    }
    if (written == 0) return false;
    cursor += written;
    remaining -= written;
  }
  return true;
}

bool ReadFully(HANDLE pipe, void* data, size_t size) {
  std::byte* cursor = static_cast<std::byte*>(data);
  size_t remaining = size;
  while (remaining > 0) {
    DWORD read = 0;
    if (!ReadFile(pipe, cursor, static_cast<DWORD>(remaining), &read, nullptr)) {
      return false;
    }
    if (read == 0) return false;
    cursor += read;
    remaining -= read;
  }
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
  IpcHeader header{};
  header.magic = kMagic;
  header.version = kVersion;
  header.type = static_cast<uint16_t>(type);
  header.seq = seq;
  header.size = payload_size + static_cast<uint32_t>(text.size() * sizeof(wchar_t));
  if (header.size > kMaxMessageSize) return false;

  if (!WriteFully(pipe, &header, sizeof(header))) return false;
  if (payload_size > 0 && payload != nullptr) {
    if (!WriteFully(pipe, payload, payload_size)) return false;
  }
  if (!text.empty()) {
    if (!WriteFully(pipe, text.data(), text.size() * sizeof(wchar_t))) return false;
  }
  return true;
}

bool ReadMessage(HANDLE pipe, Message& out) {
  IpcHeader header{};
  if (!ReadFully(pipe, &header, sizeof(header))) return false;
  if (header.magic != kMagic || header.version != kVersion) return false;
  if (header.size > kMaxMessageSize) return false;

  out.type = static_cast<MessageType>(header.type);
  out.seq = header.seq;
  out.payload.assign(header.size, std::byte{0});
  out.text.clear();
  if (header.size > 0 && !ReadFully(pipe, out.payload.data(), header.size)) return false;

  if (out.type == MessageType::OpenFile) {
    const OpenFilePayload* payload = out.As<OpenFilePayload>();
    if (payload == nullptr) return false;
    const uint32_t name_bytes = payload->name_bytes;
    const size_t header_bytes = sizeof(OpenFilePayload);
    if (name_bytes % sizeof(wchar_t) != 0 || header_bytes + name_bytes > out.payload.size()) {
      return false;
    }
    const wchar_t* text = reinterpret_cast<const wchar_t*>(out.payload.data() + header_bytes);
    out.text.assign(text, name_bytes / sizeof(wchar_t));
  } else if (out.type == MessageType::Error) {
    const ErrorPayload* payload = out.As<ErrorPayload>();
    if (payload == nullptr) return false;
    const uint32_t detail_bytes = payload->detail_bytes;
    const size_t header_bytes = sizeof(ErrorPayload);
    if (detail_bytes % sizeof(wchar_t) != 0 || header_bytes + detail_bytes > out.payload.size()) {
      return false;
    }
    const wchar_t* text = reinterpret_cast<const wchar_t*>(out.payload.data() + header_bytes);
    out.text.assign(text, detail_bytes / sizeof(wchar_t));
  }
  return true;
}

bool BuildOpenFileMessage(const OpenFilePayload& payload, std::wstring_view display_name,
                          Message& out) {
  OpenFilePayload copy = payload;
  copy.name_bytes = static_cast<uint32_t>(display_name.size() * sizeof(wchar_t));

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

bool ParseOpenFileMessage(const Message& in, OpenFilePayload& payload, std::wstring& display_name) {
  if (in.type != MessageType::OpenFile) return false;
  const OpenFilePayload* raw = in.As<OpenFilePayload>();
  if (raw == nullptr) return false;
  payload = *raw;
  display_name = in.text;
  return true;
}

bool BuildErrorMessage(const ErrorPayload& payload, std::wstring_view detail, Message& out) {
  ErrorPayload copy = payload;
  copy.detail_bytes = static_cast<uint32_t>(detail.size() * sizeof(wchar_t));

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
  const ErrorPayload* raw = in.As<ErrorPayload>();
  if (raw == nullptr) return false;
  payload = *raw;
  detail = in.text;
  return true;
}

}  // namespace qpk::ipc
