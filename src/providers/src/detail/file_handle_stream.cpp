#include "detail/file_handle_stream.h"

namespace qpk::providers {

HRESULT STDMETHODCALLTYPE FileHandleStream::QueryInterface(REFIID riid, void** object) {
  if (object == nullptr) return E_POINTER;
  if (riid == IID_IUnknown || riid == IID_ISequentialStream || riid == IID_IStream) {
    *object = static_cast<IStream*>(this);
    AddRef();
    return S_OK;
  }
  *object = nullptr;
  return E_NOINTERFACE;
}

ULONG STDMETHODCALLTYPE FileHandleStream::AddRef() {
  return ++ref_count_;
}

ULONG STDMETHODCALLTYPE FileHandleStream::Release() {
  const ULONG count = --ref_count_;
  if (count == 0) delete this;
  return count;
}

HRESULT STDMETHODCALLTYPE FileHandleStream::Read(void* buffer, ULONG size, ULONG* read) {
  if (handle_ == nullptr) return E_HANDLE;
  DWORD bytes_read = 0;
  const BOOL ok = ReadFile(handle_, buffer, size, &bytes_read, nullptr);
  if (!ok) {
    const DWORD gle = GetLastError();
    // End-of-file is a normal short read: report zero bytes with S_OK instead
    // of surfacing the Win32 EOF error to the decoder.
    if (gle != ERROR_HANDLE_EOF && gle != ERROR_BROKEN_PIPE) {
      if (read != nullptr) *read = 0;
      return HRESULT_FROM_WIN32(gle);
    }
    bytes_read = 0;
  }
  if (read != nullptr) *read = bytes_read;
  return S_OK;
}

HRESULT STDMETHODCALLTYPE FileHandleStream::Seek(LARGE_INTEGER move, DWORD origin,
                                                  ULARGE_INTEGER* new_position) {
  if (handle_ == nullptr) return E_HANDLE;
  if (origin < STREAM_SEEK_SET || origin > STREAM_SEEK_END) return E_INVALIDARG;
  LARGE_INTEGER result{};
  if (!SetFilePointerEx(handle_, move, &result, origin)) {
    return HRESULT_FROM_WIN32(GetLastError());
  }
  if (new_position != nullptr) {
    new_position->QuadPart = result.QuadPart;
  }
  return S_OK;
}

HRESULT STDMETHODCALLTYPE FileHandleStream::Stat(STATSTG* statistics, DWORD flag) {
  if (statistics == nullptr) return E_POINTER;
  ZeroMemory(statistics, sizeof(STATSTG));
  // The name field is never allocated; STATFLAG_NONAME only suppresses that.
  // Type, size and times must stay valid on every flag, otherwise decoders
  // (WIC in particular) read a zero-size stream and reject it as a bad image.
  statistics->type = STGTY_STREAM;
  statistics->grfMode = STGM_READ;

  if (handle_ != nullptr) {
    BY_HANDLE_FILE_INFORMATION info{};
    if (GetFileInformationByHandle(handle_, &info)) {
      statistics->cbSize.QuadPart =
          (static_cast<ULONG64>(info.nFileSizeHigh) << 32) | info.nFileSizeLow;
      statistics->mtime = info.ftLastWriteTime;
      statistics->ctime = info.ftCreationTime;
      statistics->atime = info.ftLastAccessTime;
    }
  }
  (void)flag;
  return S_OK;
}

HRESULT STDMETHODCALLTYPE FileHandleStream::Clone(IStream** clone) {
  if (clone == nullptr) return E_POINTER;
  *clone = nullptr;
  if (handle_ == nullptr) return E_HANDLE;

  HANDLE duplicate = nullptr;
  if (!DuplicateHandle(GetCurrentProcess(), handle_, GetCurrentProcess(), &duplicate, 0,
                       FALSE, DUPLICATE_SAME_ACCESS)) {
    return HRESULT_FROM_WIN32(GetLastError());
  }

  auto* copy = new FileHandleStream(duplicate, true);
  // Keep the clone at the same offset as this stream.
  LARGE_INTEGER current{};
  if (SetFilePointerEx(handle_, {}, &current, FILE_CURRENT)) {
    copy->Seek(current, STREAM_SEEK_SET, nullptr);
  }
  *clone = copy;
  return S_OK;
}

}  // namespace qpk::providers
