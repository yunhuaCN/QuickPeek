#pragma once

#include <imgui.h>
#include <windows.h>

#include <memory>
#include <string>

#include "qpk/common/error_code.h"

namespace qpk::preview {

struct Rect {
  float x = 0, y = 0, w = 0, h = 0;
};

enum class ContentKind : uint32_t {
  None = 0,
  Image = 1,
  Text = 2,
  Pdf = 3,
  Video = 4,
  Audio = 5,
  Archive = 6,
  Font = 7,
  Folder = 8,
  Office = 9,
  MetadataOnly = 10,
};

struct PreviewRequest {
  std::wstring display_name;
  std::wstring extension;  // lower-case, no dot
  uint64_t size = 0;
  uint64_t mtime = 0;       // FILETIME as uint64
  HANDLE file = nullptr;    // read-only, duplicated from Core, owned by Host
  uint32_t seq = 0;
  bool cloud_placeholder = false;
  bool network_path = false;
};

struct InputEvent {
  enum class Type { KeyDown, KeyUp, Char, MouseMove, MouseWheel, MouseButton } type = Type::KeyDown;
  int key = 0;          // ImGuiKey-compatible value set by the Host
  float wheel = 0.0f;
  float x = 0.0f;
  float y = 0.0f;
  bool down = false;
};

// Host services a provider may call. Implemented by the Host renderer.
//
// Textures: the Host owns the D3D11 device, so providers upload pixels through
// this service instead of touching the device. `CreateTextureFromBgra` returns
// an ImTextureID (ID3D11ShaderResourceView*) valid until DestroyTexture or
// replacement by another CreateTextureFromBgra call for the same provider slot.
class IPreviewHost {
 public:
  virtual void RequestRepaint() = 0;
  virtual void SetStatus(const std::wstring& text, float progress) = 0;
  virtual void ReportError(ErrorCode code, const std::wstring& detail) = 0;
  virtual void SetContentSize(float width, float height) = 0;

  virtual ImTextureID CreateTextureFromBgra(const void* pixels, int width, int height) = 0;
  virtual void DestroyTexture(ImTextureID texture) = 0;

 protected:
  ~IPreviewHost() = default;
};

// Contract rules:
//  - CanHandle is pure: no file I/O, no allocation.
//  - Open runs on the Host IO thread; it must not touch D3D11 or ImGui.
//  - Render runs on the Host UI thread; it must not perform file I/O.
//  - Every async task observes `seq` and drops stale results.
class IPreviewProvider {
 public:
  virtual bool CanHandle(const PreviewRequest& request) = 0;
  virtual void Open(const PreviewRequest& request, IPreviewHost& host) = 0;
  virtual void Render(ImDrawList* draw_list, const Rect& content) = 0;
  virtual bool OnInput(const InputEvent& event) = 0;
  virtual void Suspend() = 0;
  virtual void Close() = 0;
  virtual ContentKind Kind() const = 0;

  virtual ~IPreviewProvider() = default;
};

using ProviderPtr = std::unique_ptr<IPreviewProvider>;

}  // namespace qpk::preview
