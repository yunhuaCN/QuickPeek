// qpk-1 frame codec round trip and structural rejection paths. Frames flow
// through an anonymous pipe pair; each rejection case uses a fresh pair so a
// partially read frame cannot leak into the next case.

#include <catch2/catch_test_macros.hpp>

#include <windows.h>

#include <cstring>
#include <vector>

#include "qpk/common/error_code.h"
#include "qpk/common/ipc.h"

namespace {

struct PipePair {
  HANDLE read = nullptr;
  HANDLE write = nullptr;

  PipePair() {
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    CreatePipe(&read, &write, &sa, 0);
  }

  ~PipePair() {
    if (read) CloseHandle(read);
    if (write) CloseHandle(write);
  }

  PipePair(const PipePair&) = delete;
  PipePair& operator=(const PipePair&) = delete;
};

bool WriteRawFrame(HANDLE write, const qpk::ipc::IpcHeader& header,
                   const std::vector<std::byte>& body) {
  DWORD written = 0;
  if (!WriteFile(write, &header, sizeof(header), &written, nullptr)) return false;
  if (!body.empty() &&
      !WriteFile(write, body.data(), static_cast<DWORD>(body.size()), &written,
                 nullptr)) {
    return false;
  }
  return true;
}

}  // namespace

TEST_CASE("Hello message round-trips pid and capabilities", "[ipc]") {
  PipePair pipe;

  qpk::ipc::HelloPayload payload{};
  payload.pid = 1234;
  payload.capabilities = 1u << 0;

  REQUIRE(qpk::ipc::WriteMessage(pipe.write, qpk::ipc::MessageType::Hello, 7,
                                 &payload, sizeof(payload)));

  qpk::ipc::Message message;
  REQUIRE(qpk::ipc::ReadMessage(pipe.read, message));
  CHECK(message.type == qpk::ipc::MessageType::Hello);
  CHECK(message.seq == 7);

  const auto* decoded = message.As<qpk::ipc::HelloPayload>();
  REQUIRE(decoded != nullptr);
  CHECK(decoded->pid == 1234);
  CHECK(decoded->capabilities == 1u << 0);
}

TEST_CASE("OpenFile message round-trips handle, metadata and UTF-16 display name",
          "[ipc]") {
  PipePair pipe;

  qpk::ipc::OpenFilePayload payload{};
  payload.handle = 0x123456789ull;
  payload.size = 4096;
  payload.mtime = 170000000000000000ull;
  payload.seq = 5;
  payload.flags = qpk::ipc::kFlagNetworkPath;

  const std::wstring display_name = L"C:\\path\\to\\sample.jpg";
  payload.name_bytes = static_cast<uint32_t>(display_name.size() * sizeof(wchar_t));

  REQUIRE(qpk::ipc::WriteMessage(pipe.write, qpk::ipc::MessageType::OpenFile, 5,
                                 &payload, sizeof(payload), display_name));

  qpk::ipc::Message message;
  REQUIRE(qpk::ipc::ReadMessage(pipe.read, message));
  CHECK(message.type == qpk::ipc::MessageType::OpenFile);
  CHECK(message.seq == 5);

  qpk::ipc::OpenFilePayload parsed{};
  std::wstring parsed_name;
  REQUIRE(qpk::ipc::ParseOpenFileMessage(message, parsed, parsed_name));

  CHECK(parsed.handle == 0x123456789ull);
  CHECK(parsed.size == 4096);
  CHECK(parsed.mtime == 170000000000000000ull);
  CHECK(parsed.seq == 5);
  CHECK(parsed.flags == qpk::ipc::kFlagNetworkPath);
  CHECK(parsed_name == display_name);
}

TEST_CASE("Error message round-trips code, seq and UTF-16 detail", "[ipc]") {
  PipePair pipe;

  qpk::ipc::ErrorPayload payload{};
  payload.seq = 9;
  payload.code = static_cast<int32_t>(qpk::ErrorCode::AccessDenied);
  const std::wstring detail = L"detail text";
  payload.detail_bytes = static_cast<uint32_t>(detail.size() * sizeof(wchar_t));

  REQUIRE(qpk::ipc::WriteMessage(pipe.write, qpk::ipc::MessageType::Error, 9,
                                 &payload, sizeof(payload), detail));

  qpk::ipc::Message message;
  REQUIRE(qpk::ipc::ReadMessage(pipe.read, message));
  CHECK(message.type == qpk::ipc::MessageType::Error);
  CHECK(message.seq == 9);

  qpk::ipc::ErrorPayload parsed{};
  std::wstring parsed_detail;
  REQUIRE(qpk::ipc::ParseErrorMessage(message, parsed, parsed_detail));
  CHECK(parsed.seq == 9);
  CHECK(parsed.code == static_cast<int32_t>(qpk::ErrorCode::AccessDenied));
  CHECK(parsed_detail == detail);
}

TEST_CASE("Heartbeat with an empty payload round-trips", "[ipc]") {
  PipePair pipe;

  qpk::ipc::HeartbeatPayload payload{};
  payload.frame = 3;
  payload.memory_mb = 42;

  REQUIRE(qpk::ipc::WriteMessage(pipe.write, qpk::ipc::MessageType::Heartbeat,
                                 11, &payload, sizeof(payload)));

  qpk::ipc::Message message;
  REQUIRE(qpk::ipc::ReadMessage(pipe.read, message));
  CHECK(message.type == qpk::ipc::MessageType::Heartbeat);
  CHECK(message.seq == 11);

  const auto* decoded = message.As<qpk::ipc::HeartbeatPayload>();
  REQUIRE(decoded != nullptr);
  CHECK(decoded->frame == 3);
  CHECK(decoded->memory_mb == 42);
}

TEST_CASE("frames with a bad magic are rejected", "[ipc]") {
  PipePair pipe;

  qpk::ipc::IpcHeader header{};
  header.magic = 0xDEADBEEF;
  header.version = qpk::ipc::kVersion;
  header.type = static_cast<uint16_t>(qpk::ipc::MessageType::Hello);
  header.size = 0;
  header.seq = 1;

  REQUIRE(WriteRawFrame(pipe.write, header, {}));

  qpk::ipc::Message message;
  CHECK_FALSE(qpk::ipc::ReadMessage(pipe.read, message));
}

TEST_CASE("frames with a version mismatch are rejected", "[ipc]") {
  PipePair pipe;

  qpk::ipc::IpcHeader header{};
  header.magic = qpk::ipc::kMagic;
  header.version = 9;
  header.type = static_cast<uint16_t>(qpk::ipc::MessageType::Hello);
  header.size = 0;
  header.seq = 1;

  REQUIRE(WriteRawFrame(pipe.write, header, {}));

  qpk::ipc::Message message;
  CHECK_FALSE(qpk::ipc::ReadMessage(pipe.read, message));
}

TEST_CASE("frames oversized against kMaxMessageSize are rejected", "[ipc]") {
  PipePair pipe;

  qpk::ipc::IpcHeader header{};
  header.magic = qpk::ipc::kMagic;
  header.version = qpk::ipc::kVersion;
  header.type = static_cast<uint16_t>(qpk::ipc::MessageType::Hello);
  header.size = qpk::ipc::kMaxMessageSize + 1;
  header.seq = 1;

  REQUIRE(WriteRawFrame(pipe.write, header, {}));

  qpk::ipc::Message message;
  CHECK_FALSE(qpk::ipc::ReadMessage(pipe.read, message));
}

TEST_CASE("OpenFile payload shorter than the struct is rejected", "[ipc]") {
  PipePair pipe;

  qpk::ipc::IpcHeader header{};
  header.magic = qpk::ipc::kMagic;
  header.version = qpk::ipc::kVersion;
  header.type = static_cast<uint16_t>(qpk::ipc::MessageType::OpenFile);
  header.size = 4;
  header.seq = 1;

  std::vector<std::byte> body(4, std::byte{0});
  REQUIRE(WriteRawFrame(pipe.write, header, body));

  qpk::ipc::Message message;
  CHECK_FALSE(qpk::ipc::ReadMessage(pipe.read, message));
}

TEST_CASE("OpenFile name_bytes inconsistent with the trailing length is rejected",
          "[ipc]") {
  PipePair pipe;

  qpk::ipc::OpenFilePayload payload{};
  payload.name_bytes = 4;  // claims two UTF-16 units follow
  const std::wstring trailing = L"a";  // actually one unit (2 bytes)

  std::vector<std::byte> body(sizeof(payload) + trailing.size() * sizeof(wchar_t));
  std::memcpy(body.data(), &payload, sizeof(payload));
  std::memcpy(body.data() + sizeof(payload), trailing.data(),
              trailing.size() * sizeof(wchar_t));

  qpk::ipc::IpcHeader header{};
  header.magic = qpk::ipc::kMagic;
  header.version = qpk::ipc::kVersion;
  header.type = static_cast<uint16_t>(qpk::ipc::MessageType::OpenFile);
  header.size = static_cast<uint32_t>(body.size());
  header.seq = 1;

  REQUIRE(WriteRawFrame(pipe.write, header, body));

  qpk::ipc::Message message;
  CHECK_FALSE(qpk::ipc::ReadMessage(pipe.read, message));
}
