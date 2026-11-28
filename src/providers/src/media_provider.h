#pragma once

#include <windows.h>

#include <string>
#include <vector>

#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <wrl/client.h>

#include "qpk/preview/ipreview_provider.h"

namespace qpk::providers {

// Audio / video preview on Media Foundation. MF itself ships with Windows, so
// there is no compile-time switch; missing decoders are detected at runtime and
// surface as a metadata card instead of a crash. The provider only touches the
// duplicated handle through an IMFByteStream adapter — no path string is used.
class MediaProvider final : public preview::IPreviewProvider {
 public:
  MediaProvider();
  ~MediaProvider() override;

  bool CanHandle(const preview::PreviewRequest& request) override;
  void Open(const preview::PreviewRequest& request, preview::IPreviewHost& host) override;
  void Render(ImDrawList* draw_list, const preview::Rect& content) override;
  bool OnInput(const preview::InputEvent& event) override;
  void Suspend() override;
  void Close() override;
  preview::ContentKind Kind() const override {
    return is_audio_ ? preview::ContentKind::Audio : preview::ContentKind::Video;
  }

 private:
  class HandleByteStream;

  void OpenMedia(HANDLE file);
  void DecodeFirstVideoFrame();
  void DecodeAudioEnvelope();
  void ReleaseTexture();
  void ResetState();
  void ShowDegradedCard(const wchar_t* status_line);

  preview::IPreviewHost* host_ = nullptr;
  uint32_t seq_ = 0;
  std::wstring name_;
  std::wstring extension_;
  uint64_t size_ = 0;
  uint64_t mtime_ = 0;

  bool mf_started_ = false;
  bool is_audio_ = false;
  bool degraded_ = false;
  bool playing_ = false;

  Microsoft::WRL::ComPtr<IMFSourceReader> reader_;
  Microsoft::WRL::ComPtr<HandleByteStream> stream_;

  std::vector<uint8_t> pixels_;  // BGRA, first video frame
  int width_ = 0;
  int height_ = 0;
  ImTextureID texture_ = 0;

  std::vector<float> waveform_;  // audio peak envelope, 0..1
  uint64_t duration_100ns_ = 0;
};

}  // namespace qpk::providers
