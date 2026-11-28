#include "media_provider.h"

#include <windows.h>

#include <algorithm>
#include <cstring>

#include <mferror.h>

#include "provider_shared.h"
#include "qpk/common/strings.h"
#include "qpk/providers/factories.h"

using Microsoft::WRL::ComPtr;

namespace qpk::providers {
namespace {

constexpr const wchar_t* kVideoExtensions[] = {
    L"mp4", L"m4v", L"mov", L"avi", L"mkv", L"webm", L"wmv", L"asf",
    L"mpg", L"mpeg", L"ts",  L"flv",
};
constexpr const wchar_t* kAudioExtensions[] = {
    L"mp3", L"m4a", L"aac", L"wav", L"flac", L"ogg", L"opus", L"wma",
};

bool MatchesAny(const std::wstring& extension, const wchar_t* const* list, size_t count) {
  for (size_t i = 0; i < count; ++i) {
    if (IEquals(extension, list[i])) return true;
  }
  return false;
}

bool IsCodecMissing(HRESULT hr) {
  return hr == MF_E_TOPO_CODEC_NOT_FOUND || hr == MF_E_TRANSFORM_TYPE_NOT_SET ||
         hr == MF_E_UNSUPPORTED_FORMAT || hr == MF_E_INVALIDMEDIATYPE;
}

std::string FormatDuration(uint64_t duration_100ns) {
  if (duration_100ns == 0) return {};
  const uint64_t total_seconds = duration_100ns / 10'000'000ull;
  const uint64_t h = total_seconds / 3600;
  const uint64_t m = (total_seconds % 3600) / 60;
  const uint64_t s = total_seconds % 60;
  char buffer[32];
  if (h > 0) {
    _snprintf_s(buffer, sizeof(buffer), _TRUNCATE, "%llu:%02llu:%02llu",
                static_cast<unsigned long long>(h), static_cast<unsigned long long>(m),
                static_cast<unsigned long long>(s));
  } else {
    _snprintf_s(buffer, sizeof(buffer), _TRUNCATE, "%llu:%02llu",
                static_cast<unsigned long long>(m), static_cast<unsigned long long>(s));
  }
  return buffer;
}

// Clamp an 8-bit YUV-derived channel value.
inline uint8_t ClampChannel(int value) {
  return static_cast<uint8_t>(std::clamp(value, 0, 255));
}

constexpr DWORD kVideoStream = static_cast<DWORD>(MF_SOURCE_READER_FIRST_VIDEO_STREAM);
constexpr DWORD kAudioStream = static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM);

}  // namespace

// ---------------------------------------------------------------------------
// IMFByteStream adapter over the duplicated read-only handle. The Host gives
// this provider a handle only; there is no path to resolve, and the adapter
// never opens one either.
// ---------------------------------------------------------------------------
class MediaProvider::HandleByteStream : public IMFByteStream {
 public:
  explicit HandleByteStream(HANDLE handle) : handle_(handle) {}

  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** object) override {
    if (object == nullptr) return E_POINTER;
    if (riid == IID_IUnknown || riid == IID_IMFByteStream) {
      *object = this;
      AddRef();
      return S_OK;
    }
    *object = nullptr;
    return E_NOINTERFACE;
  }

  ULONG STDMETHODCALLTYPE AddRef() override { return ++ref_count_; }

  ULONG STDMETHODCALLTYPE Release() override {
    const ULONG remaining = --ref_count_;
    if (remaining == 0) delete this;
    return remaining;
  }

  HRESULT STDMETHODCALLTYPE GetCapabilities(DWORD* capabilities) override {
    if (capabilities == nullptr) return E_POINTER;
    *capabilities = MFBYTESTREAM_IS_READABLE | MFBYTESTREAM_IS_SEEKABLE;
    return S_OK;
  }

  HRESULT STDMETHODCALLTYPE GetLength(ULONG64* length) override {
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(handle_, &size)) return HRESULT_FROM_WIN32(GetLastError());
    *length = static_cast<ULONG64>(size.QuadPart);
    return S_OK;
  }

  HRESULT STDMETHODCALLTYPE SetLength(ULONG64) override { return E_NOTIMPL; }

  HRESULT STDMETHODCALLTYPE GetCurrentPosition(ULONG64* position) override {
    if (position == nullptr) return E_POINTER;
    LONG high = 0;
    const DWORD low = SetFilePointer(handle_, 0, &high, FILE_CURRENT);
    if (low == INVALID_SET_FILE_POINTER && GetLastError() != NO_ERROR) {
      return HRESULT_FROM_WIN32(GetLastError());
    }
    LARGE_INTEGER now{};
    now.LowPart = low;
    now.HighPart = high;
    *position = static_cast<ULONG64>(now.QuadPart);
    return S_OK;
  }

  HRESULT STDMETHODCALLTYPE SetCurrentPosition(ULONG64 position) override {
    LARGE_INTEGER move{};
    move.QuadPart = static_cast<LONGLONG>(position);
    return Seek(msoBegin, move.QuadPart, 0, nullptr);
  }

  HRESULT STDMETHODCALLTYPE IsEndOfStream(BOOL* end_of_stream) override {
    if (end_of_stream == nullptr) return E_POINTER;
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(handle_, &size)) {
      *end_of_stream = FALSE;
      return S_OK;
    }
    ULONG64 position = 0;
    if (FAILED(GetCurrentPosition(&position))) {
      *end_of_stream = FALSE;
      return S_OK;
    }
    *end_of_stream = position >= static_cast<ULONG64>(size.QuadPart) ? TRUE : FALSE;
    return S_OK;
  }

  HRESULT STDMETHODCALLTYPE Read(BYTE* buffer, ULONG count, ULONG* bytes_read) override {
    if (handle_ == INVALID_HANDLE_VALUE) return E_HANDLE;
    DWORD read = 0;
    if (!ReadFile(handle_, buffer, count, &read, nullptr)) {
      return HRESULT_FROM_WIN32(GetLastError());
    }
    *bytes_read = read;
    return S_OK;
  }

  HRESULT STDMETHODCALLTYPE BeginRead(BYTE*, ULONG, IMFAsyncCallback*, IUnknown*) override {
    return E_NOTIMPL;
  }

  HRESULT STDMETHODCALLTYPE EndRead(IMFAsyncResult*, ULONG*) override { return E_NOTIMPL; }

  HRESULT STDMETHODCALLTYPE Write(const BYTE*, ULONG, ULONG*) override { return E_NOTIMPL; }

  HRESULT STDMETHODCALLTYPE BeginWrite(const BYTE*, ULONG, IMFAsyncCallback*, IUnknown*) override {
    return E_NOTIMPL;
  }

  HRESULT STDMETHODCALLTYPE EndWrite(IMFAsyncResult*, ULONG*) override { return E_NOTIMPL; }

  HRESULT STDMETHODCALLTYPE Seek(MFBYTESTREAM_SEEK_ORIGIN origin, LONGLONG offset,
                                 DWORD flags, ULONG64* new_position) override {
    (void)flags;
    DWORD method = FILE_BEGIN;
    if (origin == msoCurrent) {
      method = FILE_CURRENT;
    }
    LARGE_INTEGER move{};
    move.QuadPart = offset;
    const DWORD low = SetFilePointer(handle_, move.LowPart, &move.HighPart, method);
    if (low == INVALID_SET_FILE_POINTER && GetLastError() != NO_ERROR) {
      return HRESULT_FROM_WIN32(GetLastError());
    }
    if (new_position != nullptr) {
      LARGE_INTEGER now{};
      now.LowPart = low;
      now.HighPart = move.HighPart;
      *new_position = static_cast<ULONG64>(now.QuadPart);
    }
    return S_OK;
  }

  HRESULT STDMETHODCALLTYPE Flush() override { return S_OK; }
  HRESULT STDMETHODCALLTYPE Close() override { return S_OK; }

 private:
  ~HandleByteStream() = default;
  HANDLE handle_;
  LONG ref_count_ = 1;
};

MediaProvider::MediaProvider() = default;

MediaProvider::~MediaProvider() { Close(); }

bool MediaProvider::CanHandle(const preview::PreviewRequest& request) {
  return MatchesAny(request.extension, kVideoExtensions, std::size(kVideoExtensions)) ||
         MatchesAny(request.extension, kAudioExtensions, std::size(kAudioExtensions));
}

void MediaProvider::ResetState() {
  host_ = nullptr;
  seq_ = 0;
  name_.clear();
  extension_.clear();
  size_ = 0;
  mtime_ = 0;
  mf_started_ = false;
  is_audio_ = false;
  degraded_ = false;
  playing_ = false;
  reader_.Reset();
  stream_.Reset();
  pixels_.clear();
  width_ = height_ = 0;
  texture_ = 0;
  waveform_.clear();
  duration_100ns_ = 0;
}

void MediaProvider::Open(const preview::PreviewRequest& request, preview::IPreviewHost& host) {
  Close();
  host_ = &host;
  seq_ = request.seq;
  name_ = request.display_name;
  extension_ = request.extension;
  size_ = request.size;
  mtime_ = request.mtime;
  OpenMedia(request.file);
}

void MediaProvider::ShowDegradedCard(const wchar_t* status_line) {
  degraded_ = true;
  if (host_ != nullptr) {
    host_->SetStatus(status_line, 0.0f);
    host_->RequestRepaint();
  }
}

void MediaProvider::OpenMedia(HANDLE file) {
  HRESULT hr = MFStartup(MF_VERSION);
  if (FAILED(hr)) {
    ShowDegradedCard(L"缺少解码器");
    return;
  }
  mf_started_ = true;

  // WIC/MF objects on the IO thread; ignore "already initialized" results.
  CoInitializeEx(nullptr, COINIT_MULTITHREADED);

  ComPtr<HandleByteStream> stream(new HandleByteStream(file));
  stream_ = stream;
  hr = MFCreateSourceReaderFromByteStream(stream_.Get(), nullptr, &reader_);
  if (FAILED(hr)) {
    if (IsCodecMissing(hr)) {
      ShowDegradedCard(L"缺少解码器");
    } else {
      host_->ReportError(ErrorCode::CorruptFile, L"媒体打开失败");
    }
    return;
  }

  PROPVARIANT duration_var{};
  if (SUCCEEDED(reader_->GetPresentationAttribute(static_cast<DWORD>(MF_SOURCE_READER_MEDIASOURCE),
                                                  MF_PD_DURATION, &duration_var))) {
    duration_100ns_ = duration_var.uhVal.QuadPart;
    PropVariantClear(&duration_var);
  }

  ComPtr<IMFMediaType> video_type;
  if (SUCCEEDED(reader_->GetCurrentMediaType(kVideoStream, &video_type)) &&
      video_type != nullptr) {
    is_audio_ = false;
    DecodeFirstVideoFrame();
  } else {
    is_audio_ = true;
    DecodeAudioEnvelope();
  }

  if (!degraded_ && host_ != nullptr) {
    const std::string duration = FormatDuration(duration_100ns_);
    host_->SetStatus(qpk::Utf8ToWide(duration), 1.0f);
  }
}

void MediaProvider::DecodeFirstVideoFrame() {
  ComPtr<IMFSample> sample;
  DWORD stream_index = 0;
  DWORD flags = 0;
  LONGLONG timestamp = 0;
  HRESULT hr = reader_->ReadSample(kVideoStream, 0, &stream_index, &flags, &timestamp, &sample);
  if (FAILED(hr) || sample == nullptr) {
    if (IsCodecMissing(hr)) {
      ShowDegradedCard(L"缺少解码器");
    } else {
      host_->ReportError(ErrorCode::CorruptFile, L"视频首帧解码失败");
      degraded_ = true;
    }
    return;
  }

  ComPtr<IMFMediaType> media_type;
  if (FAILED(reader_->GetCurrentMediaType(kVideoStream, &media_type))) {
    ShowDegradedCard(L"缺少解码器");
    return;
  }
  GUID subtype = GUID_NULL;
  media_type->GetGUID(MF_MT_SUBTYPE, &subtype);
  UINT32 frame_width = 0;
  UINT32 frame_height = 0;
  MFGetAttributeSize(media_type.Get(), MF_MT_FRAME_SIZE, &frame_width, &frame_height);
  if (frame_width == 0 || frame_height == 0) {
    ShowDegradedCard(L"缺少解码器");
    return;
  }

  ComPtr<IMFMediaBuffer> buffer;
  if (FAILED(sample->ConvertToContiguousBuffer(&buffer))) {
    ShowDegradedCard(L"缺少解码器");
    return;
  }
  ComPtr<IMF2DBuffer> buffer2d;
  if (FAILED(buffer->QueryInterface(IID_PPV_ARGS(&buffer2d)))) {
    ShowDegradedCard(L"缺少解码器");
    return;
  }

  BYTE* source = nullptr;
  LONG source_stride = 0;
  if (FAILED(buffer2d->Lock2D(&source, &source_stride))) {
    buffer2d->Unlock2D();
    ShowDegradedCard(L"缺少解码器");
    return;
  }

  const int width = static_cast<int>(frame_width);
  const int height = static_cast<int>(frame_height);
  pixels_.resize(static_cast<size_t>(width) * height * 4);

  if (subtype == MFVideoFormat_RGB32) {
    for (int row = 0; row < height; ++row) {
      MFCopyImage(pixels_.data() + static_cast<size_t>(row) * width * 4, width * 4,
                  source + static_cast<size_t>(row) * source_stride, source_stride, width * 4, 1);
    }
  } else if (subtype == MFVideoFormat_NV12) {
    const BYTE* y_plane = source;
    const BYTE* uv_plane = source + static_cast<size_t>(height) * source_stride;
    for (int row = 0; row < height; ++row) {
      const BYTE* uv_row = uv_plane + static_cast<size_t>(row / 2) * source_stride;
      for (int col = 0; col < width; ++col) {
        const int y = y_plane[static_cast<size_t>(row) * source_stride + col];
        const int u = uv_row[(col / 2) * 2];
        const int v = uv_row[(col / 2) * 2 + 1];
        const int r = y + ((9188 * (v - 128) + 32768) >> 16);
        const int g = y - ((2279 * (u - 128) + 4473 * (v - 128) + 32768) >> 16);
        const int b = y + ((11582 * (u - 128) + 32768) >> 16);
        uint8_t* dst = pixels_.data() + (static_cast<size_t>(row) * width + col) * 4;
        dst[0] = ClampChannel(b);
        dst[1] = ClampChannel(g);
        dst[2] = ClampChannel(r);
        dst[3] = 255;
      }
    }
  } else {
    // Other packed/YUV layouts are not converted in this milestone; the card
    // keeps the container metadata visible instead of showing broken pixels.
    buffer2d->Unlock2D();
    pixels_.clear();
    ShowDegradedCard(L"缺少解码器");
    return;
  }

  buffer2d->Unlock2D();
  width_ = width;
  height_ = height;
}

void MediaProvider::DecodeAudioEnvelope() {
  ComPtr<IMFMediaType> pcm_type;
  if (FAILED(MFCreateMediaType(&pcm_type))) {
    ShowDegradedCard(L"缺少解码器");
    return;
  }
  pcm_type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
  pcm_type->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
  const HRESULT hr = reader_->SetCurrentMediaType(kAudioStream, nullptr, pcm_type.Get());
  if (FAILED(hr)) {
    ShowDegradedCard(IsCodecMissing(hr) ? L"缺少解码器" : L"音频解码失败");
    return;
  }

  constexpr size_t kMaxBuckets = 2000;
  waveform_.reserve(kMaxBuckets);

  while (waveform_.size() < kMaxBuckets) {
    ComPtr<IMFSample> sample;
    DWORD stream_index = 0;
    DWORD flags = 0;
    LONGLONG timestamp = 0;
    HRESULT read_hr = reader_->ReadSample(kAudioStream, 0, &stream_index, &flags, &timestamp,
                                          &sample);
    if (FAILED(read_hr) || sample == nullptr) break;

    ComPtr<IMFMediaBuffer> buffer;
    if (FAILED(sample->ConvertToContiguousBuffer(&buffer))) break;
    BYTE* audio_data = nullptr;
    DWORD max_length = 0;
    DWORD current_length = 0;
    if (FAILED(buffer->Lock(&audio_data, &max_length, &current_length))) break;

    // PCM 16-bit assumed after the PCM media type negotiation; peak per sample.
    float peak = 0.0f;
    const int16_t* samples = reinterpret_cast<const int16_t*>(audio_data);
    const size_t sample_count = current_length / sizeof(int16_t);
    for (size_t i = 0; i < sample_count; ++i) {
      peak = std::max(peak, std::abs(static_cast<float>(samples[i])) / 32768.0f);
    }
    buffer->Unlock();
    waveform_.push_back(peak);
  }

  if (waveform_.empty()) {
    ShowDegradedCard(L"缺少解码器");
  }
}

void MediaProvider::ReleaseTexture() {
  if (texture_ != 0 && host_ != nullptr) host_->DestroyTexture(texture_);
  texture_ = 0;
}

void MediaProvider::Render(ImDrawList* draw_list, const preview::Rect& content) {
  if (degraded_) {
    shared::InfoCard card;
    card.name = name_;
    card.extension = extension_;
    card.size = size_;
    card.mtime = mtime_;
    card.status_line = "缺少可用解码器";
    card.hint = "暂不支持预览该格式 · 可用默认应用打开";
    shared::DrawInfoCard(draw_list, content, card);
    return;
  }

  if (is_audio_) {
    const float base = content.y + content.h * 0.5f;
    const ImU32 bar_color = IM_COL32(120, 170, 230, 220);
    if (waveform_.empty()) return;
    const float bar_width = std::max(1.0f, content.w / static_cast<float>(waveform_.size()));
    for (size_t i = 0; i < waveform_.size(); ++i) {
      const float peak = std::clamp(waveform_[i], 0.0f, 1.0f);
      const float half = peak * content.h * 0.35f;
      const float x = content.x + static_cast<float>(i) * bar_width;
      draw_list->AddRectFilled(ImVec2(x, base - half), ImVec2(x + bar_width - 1.0f, base + half),
                               bar_color);
    }
    const std::string duration = FormatDuration(duration_100ns_);
    if (!duration.empty()) {
      ImFont* font = ImGui::GetFont();
      const ImVec2 size = font->CalcTextSizeA(14.0f, FLT_MAX, 0.0f, duration.c_str());
      draw_list->AddText(font, 14.0f,
                         ImVec2(content.x + content.w - size.x - 16.0f, content.y + 12.0f),
                         IM_COL32(160, 164, 176, 255), duration.c_str());
    }
    return;
  }

  if (pixels_.empty() || width_ <= 0 || height_ <= 0) return;
  if (texture_ == 0) {
    texture_ = host_->CreateTextureFromBgra(pixels_.data(), width_, height_);
    if (texture_ != 0) {
      pixels_.clear();
      pixels_.shrink_to_fit();
    }
  }
  if (texture_ == 0) return;

  const float fit = std::min(content.w / width_, content.h / height_);
  const float draw_w = width_ * fit;
  const float draw_h = height_ * fit;
  const float x = content.x + (content.w - draw_w) * 0.5f;
  const float y = content.y + (content.h - draw_h) * 0.5f;

  draw_list->PushClipRect(ImVec2(content.x, content.y),
                          ImVec2(content.x + content.w, content.y + content.h), true);
  draw_list->AddImage(texture_, ImVec2(x, y), ImVec2(x + draw_w, y + draw_h));
  draw_list->PopClipRect();
}

bool MediaProvider::OnInput(const preview::InputEvent& event) {
  if (degraded_) return false;
  if (event.type == preview::InputEvent::Type::KeyDown && event.key == ImGuiKey_Space) {
    playing_ = !playing_;
    if (host_ != nullptr) host_->RequestRepaint();
    return true;
  }
  return false;
}

void MediaProvider::Suspend() { ReleaseTexture(); }

void MediaProvider::Close() {
  reader_.Reset();
  stream_.Reset();
  ReleaseTexture();
  pixels_.clear();
  waveform_.clear();
  if (mf_started_) {
    MFShutdown();
    mf_started_ = false;
  }
  host_ = nullptr;
}

preview::ProviderPtr CreateMediaProvider() { return std::make_unique<MediaProvider>(); }

}  // namespace qpk::providers
