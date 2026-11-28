#include "font_provider.h"

#include <windows.h>

#include <algorithm>

#include "qpk/common/error_code.h"
#include "qpk/common/strings.h"

namespace qpk::providers {
namespace {

constexpr const wchar_t* kExtensions[] = {L"ttf", L"otf", L"ttc", L"woff", L"woff2"};

struct MemoryKey {
  const uint8_t* data;
  size_t size;
};

// Exposes the copied font bytes as a read-only DWrite stream. Fragments point
// straight into the provider-owned blob; no copy is made per fragment.
class MemoryStream final : public IDWriteFontFileStream {
 public:
  explicit MemoryStream(const MemoryKey* key) : key_(key) {}

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** object) override;
  ULONG STDMETHODCALLTYPE AddRef() override;
  ULONG STDMETHODCALLTYPE Release() override;

  HRESULT STDMETHODCALLTYPE ReadFileFragment(const void** start, UINT64 offset,
                                              UINT64 size, void** context) override;
  void STDMETHODCALLTYPE ReleaseFileFragment(void*) override {}
  HRESULT STDMETHODCALLTYPE GetFileSize(UINT64* size) override;
  HRESULT STDMETHODCALLTYPE GetLastWriteTime(UINT64* time) override;

 private:
  std::atomic<ULONG> ref_{1};
  const MemoryKey* key_;
};

class MemoryLoader final : public IDWriteFontFileLoader {
 public:
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** object) override;
  ULONG STDMETHODCALLTYPE AddRef() override;
  ULONG STDMETHODCALLTYPE Release() override;
  HRESULT STDMETHODCALLTYPE CreateStreamFromKey(const void* key, UINT32 key_size,
                                                 IDWriteFontFileStream** stream) override;

 private:
  std::atomic<ULONG> ref_{1};
};

HRESULT MemoryStream::QueryInterface(REFIID riid, void** object) {
  if (object == nullptr) return E_POINTER;
  if (riid == IID_IUnknown || riid == __uuidof(IDWriteFontFileStream)) {
    *object = this;
    AddRef();
    return S_OK;
  }
  *object = nullptr;
  return E_NOINTERFACE;
}
ULONG MemoryStream::AddRef() { return ++ref_; }
ULONG MemoryStream::Release() {
  const ULONG count = --ref_;
  if (count == 0) delete this;
  return count;
}
HRESULT MemoryStream::ReadFileFragment(const void** start, UINT64 offset, UINT64 size,
                                        void** context) {
  if (key_ == nullptr || offset + size > key_->size) return E_INVALIDARG;
  *start = key_->data + offset;
  *context = nullptr;
  return S_OK;
}
HRESULT MemoryStream::GetFileSize(UINT64* size) {
  if (key_ == nullptr) return E_INVALIDARG;
  *size = static_cast<UINT64>(key_->size);
  return S_OK;
}
HRESULT MemoryStream::GetLastWriteTime(UINT64* time) {
  *time = 0;
  return S_OK;
}

HRESULT MemoryLoader::QueryInterface(REFIID riid, void** object) {
  if (object == nullptr) return E_POINTER;
  if (riid == IID_IUnknown || riid == __uuidof(IDWriteFontFileLoader)) {
    *object = this;
    AddRef();
    return S_OK;
  }
  *object = nullptr;
  return E_NOINTERFACE;
}
ULONG MemoryLoader::AddRef() { return ++ref_; }
ULONG MemoryLoader::Release() {
  const ULONG count = --ref_;
  if (count == 0) delete this;
  return count;
}
HRESULT MemoryLoader::CreateStreamFromKey(const void* key, UINT32 key_size,
                                           IDWriteFontFileStream** stream) {
  if (stream == nullptr) return E_POINTER;
  *stream = nullptr;
  if (key == nullptr || key_size != sizeof(MemoryKey)) return E_INVALIDARG;
  auto* wrapped = new MemoryStream(static_cast<const MemoryKey*>(key));
  *stream = wrapped;
  return S_OK;
}

std::string FormatSize(uint64_t bytes) {
  wchar_t buffer[64]{};
  if (bytes < 1024) {
    swprintf_s(buffer, L"%llu B", static_cast<unsigned long long>(bytes));
  } else if (bytes < 1024ull * 1024) {
    swprintf_s(buffer, L"%.1f KB", static_cast<double>(bytes) / 1024.0);
  } else {
    swprintf_s(buffer, L"%.1f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
  }
  return qpk::WideToUtf8(buffer);
}

}  // namespace

FontProvider::~FontProvider() = default;

bool FontProvider::CanHandle(const preview::PreviewRequest& request) {
  for (const wchar_t* candidate : kExtensions) {
    if (IEquals(request.extension, candidate)) return true;
  }
  return false;
}

void FontProvider::Open(const preview::PreviewRequest& request,
                         preview::IPreviewHost& host) {
  Close();
  host_ = &host;
  seq_ = request.seq;

  if (request.file == nullptr) {
    host.ReportError(qpk::ErrorCode::CorruptFile, L"缺少文件句柄");
    return;
  }

  const uint64_t cap = 32ull * 1024 * 1024;
  blob_.resize(static_cast<size_t>(std::min(request.size, cap)));
  SetFilePointerEx(request.file, {}, nullptr, FILE_BEGIN);
  DWORD done = 0;
  if (!ReadFile(request.file, blob_.data(), static_cast<DWORD>(blob_.size()), &done,
                nullptr)) {
    blob_.clear();
    host.ReportError(qpk::ErrorCode::AccessDenied, L"读取失败");
    return;
  }
  blob_.resize(done);
  if (blob_.empty()) {
    host.ReportError(qpk::ErrorCode::CorruptFile, L"空字体文件");
    return;
  }

  CoInitializeEx(nullptr, COINIT_MULTITHREADED);

  Microsoft::WRL::ComPtr<IDWriteFactory> factory;
  HRESULT hr = DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                                   reinterpret_cast<IUnknown**>(factory.GetAddressOf()));
  if (FAILED(hr)) {
    host.ReportError(qpk::ErrorCode::Unknown, L"DirectWrite 不可用");
    return;
  }

  loader_ = Microsoft::WRL::ComPtr<IDWriteFontFileLoader>(new MemoryLoader());
  factory->RegisterFontFileLoader(loader_.Get());

  MemoryKey key{blob_.data(), blob_.size()};
  Microsoft::WRL::ComPtr<IDWriteFontFile> font_file;
  hr = factory->CreateCustomFontFileReference(&key, sizeof(key), loader_.Get(),
                                              &font_file);
  if (FAILED(hr)) {
    host.ReportError(qpk::ErrorCode::UnsupportedFormat, L"字体格式不受支持");
    return;
  }

  BOOL supported = FALSE;
  DWRITE_FONT_FILE_TYPE file_type = DWRITE_FONT_FILE_TYPE_UNKNOWN;
  DWRITE_FONT_FACE_TYPE face_type = DWRITE_FONT_FACE_TYPE_UNKNOWN;
  UINT32 face_count = 0;
  font_file->Analyze(&supported, &file_type, &face_type, &face_count);
  is_collection_ = face_count > 1;
  if (!supported) {
    host.ReportError(qpk::ErrorCode::UnsupportedFormat, L"字体格式不受支持");
    return;
  }

  IDWriteFontFile* files[1] = {font_file.Get()};
  hr = factory->CreateFontFace(face_type, 1, files, 0,
                               DWRITE_FONT_SIMULATIONS_NONE, &face_);
  if (FAILED(hr)) {
    host.ReportError(qpk::ErrorCode::UnsupportedFormat, L"无法加载字体字形");
    return;
  }

  DWRITE_FONT_METRICS metrics{};
  face_->GetMetrics(&metrics);
  glyph_count_ = face_->GetGlyphCount();
  units_per_em_ = metrics.designUnitsPerEm;
  display_name_ = request.display_name;

  sample_text_ = L"ABCDEFGHIJKLMNOPQRSTUVWXYZ abcdefghijklmnopqrstuvwxyz 0123456789 "
                  L"!\"#$%&'()*+,-./:;";
  std::vector<UINT32> codepoints(sample_text_.size());
  for (size_t i = 0; i < sample_text_.size(); ++i) {
    codepoints[i] = static_cast<UINT32>(sample_text_[i]);
  }
  std::vector<UINT16> glyphs(sample_text_.size(), 0);
  face_->GetGlyphIndices(codepoints.data(), static_cast<UINT32>(codepoints.size()),
                         glyphs.data());
  missing_sample_.resize(sample_text_.size(), false);
  for (size_t i = 0; i < glyphs.size(); ++i) {
    missing_sample_[i] = glyphs[i] == 0;
  }

  loaded_ = true;
  host.SetStatus(std::to_wstring(glyph_count_) + L" 字形", 1.0f);
  host.RequestRepaint();
}

void FontProvider::Render(ImDrawList* draw_list, const preview::Rect& content) {
  if (host_ == nullptr) return;
  ImFont* font = ImGui::GetFont();

  if (!loaded_) {
    const std::string hint = "无法预览该字体";
    draw_list->AddText(font, 16.0f, ImVec2(content.x + 16.0f, content.y + 16.0f),
                       IM_COL32(180, 184, 196, 255), hint.c_str());
    return;
  }

  float y = content.y + 20.0f;
  const float x = content.x + 20.0f;

  draw_list->AddText(font, 22.0f, ImVec2(x, y), IM_COL32(240, 242, 248, 255),
                     qpk::WideToUtf8(display_name_).c_str());
  y += 36.0f;

  const std::string meta =
      "字形数 " + std::to_string(glyph_count_) + "  ·  单位/em " +
      std::to_string(units_per_em_) + (is_collection_ ? "  ·  集合字体" : "") +
      "  ·  " + FormatSize(blob_.size());
  draw_list->AddText(font, 14.0f, ImVec2(x, y), IM_COL32(160, 164, 176, 255),
                     meta.c_str());
  y += 34.0f;

  draw_list->AddRectFilled(ImVec2(x, y), ImVec2(content.x + content.w - 20.0f, y + 44.0f),
                           IM_COL32(30, 32, 40, 180), 8.0f);
  float cursor = x + 12.0f;
  for (size_t i = 0; i < sample_text_.size(); ++i) {
    const wchar_t ch = sample_text_[i];
    if (ch == L' ') {
      cursor += 8.0f;
      continue;
    }
    const std::string utf8 = qpk::WideToUtf8(std::wstring(1, ch));
    if (missing_sample_[i]) {
      draw_list->AddRect(ImVec2(cursor, y + 10.0f), ImVec2(cursor + 12.0f, y + 30.0f),
                         IM_COL32(120, 124, 136, 180), 2.0f);
    } else {
      draw_list->AddText(font, 18.0f, ImVec2(cursor, y + 8.0f),
                         IM_COL32(230, 232, 236, 255), utf8.c_str());
    }
    cursor += font->CalcTextSizeA(18.0f, FLT_MAX, 0.0f, utf8.c_str()).x + 2.0f;
  }
}

bool FontProvider::OnInput(const preview::InputEvent&) { return false; }

void FontProvider::Suspend() {
  face_.Reset();
}

void FontProvider::Close() {
  face_.Reset();
  loader_.Reset();
  blob_.clear();
  missing_sample_.clear();
  host_ = nullptr;
  loaded_ = false;
  is_collection_ = false;
  glyph_count_ = 0;
  units_per_em_ = 0;
}

preview::ProviderPtr CreateFontProvider() {
  return std::make_unique<FontProvider>();
}

}  // namespace qpk::providers
