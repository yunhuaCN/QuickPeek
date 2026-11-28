#pragma once

#include <atomic>
#include <cstdint>
#include <string>
#include <vector>

#include <wrl/client.h>
#include <dwrite.h>

#include "qpk/preview/ipreview_provider.h"

namespace qpk::providers {

// DirectWrite font preview. The file bytes are held in memory and exposed to
// DWrite through a custom font file loader; no path is opened. Shows face
// metrics, glyph count and a sample row with missing-glyph placeholders.
class FontProvider final : public preview::IPreviewProvider {
 public:
  FontProvider() = default;
  ~FontProvider() override;

  bool CanHandle(const preview::PreviewRequest& request) override;
  void Open(const preview::PreviewRequest& request, preview::IPreviewHost& host) override;
  void Render(ImDrawList* draw_list, const preview::Rect& content) override;
  bool OnInput(const preview::InputEvent& event) override;
  void Suspend() override;
  void Close() override;
  preview::ContentKind Kind() const override { return preview::ContentKind::Font; }

 private:
  preview::IPreviewHost* host_ = nullptr;
  uint32_t seq_ = 0;
  bool loaded_ = false;
  bool is_collection_ = false;

  std::vector<uint8_t> blob_;
  Microsoft::WRL::ComPtr<IDWriteFontFileLoader> loader_;
  Microsoft::WRL::ComPtr<IDWriteFontFace> face_;

  std::wstring display_name_;
  uint32_t glyph_count_ = 0;
  uint32_t units_per_em_ = 0;
  std::vector<bool> missing_sample_;
  std::wstring sample_text_;
};

}  // namespace qpk::providers
