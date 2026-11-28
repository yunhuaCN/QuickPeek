#pragma once

#include <windows.h>
#include <objidl.h>

#include <atomic>

namespace qpk::providers {

// Read-only IStream over a Win32 file handle. The Host only hands down a handle,
// never a path, so decoders that require IStream (WIC) get this adapter.
// Read/Seek go straight to the handle; Write/CopyTo are not supported.
//
// Clones duplicate the underlying handle so each copy keeps an independent
// seek position. A clone owns its duplicate and closes it on release.
class FileHandleStream final : public IStream {
 public:
  // `own` means the stream closes `handle` when released. Non-owning wraps a
  // handle the Host keeps alive for the request lifetime.
  FileHandleStream(HANDLE handle, bool own) : handle_(handle), own_(own) {}

  FileHandleStream(const FileHandleStream&) = delete;
  FileHandleStream& operator=(const FileHandleStream&) = delete;

  ~FileHandleStream() {
    if (own_ && handle_ != nullptr) ::CloseHandle(handle_);
  }

  // IUnknown
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** object) override;
  ULONG STDMETHODCALLTYPE AddRef() override;
  ULONG STDMETHODCALLTYPE Release() override;

  // ISequentialStream
  HRESULT STDMETHODCALLTYPE Read(void* buffer, ULONG size, ULONG* read) override;
  HRESULT STDMETHODCALLTYPE Write(const void*, ULONG, ULONG*) override {
    return STG_E_CANTSAVE;
  }

  // IStream
  HRESULT STDMETHODCALLTYPE Seek(LARGE_INTEGER move, DWORD origin,
                                 ULARGE_INTEGER* new_position) override;
  HRESULT STDMETHODCALLTYPE SetSize(ULARGE_INTEGER) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE CopyTo(IStream*, ULARGE_INTEGER, ULARGE_INTEGER*,
                                    ULARGE_INTEGER*) override {
    return E_NOTIMPL;
  }
  HRESULT STDMETHODCALLTYPE Commit(DWORD) override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE Revert() override { return E_NOTIMPL; }
  HRESULT STDMETHODCALLTYPE LockRegion(ULARGE_INTEGER, ULARGE_INTEGER, DWORD) override {
    return E_NOTIMPL;
  }
  HRESULT STDMETHODCALLTYPE UnlockRegion(ULARGE_INTEGER, ULARGE_INTEGER, DWORD) override {
    return E_NOTIMPL;
  }
  HRESULT STDMETHODCALLTYPE Stat(STATSTG* statistics, DWORD flag) override;
  HRESULT STDMETHODCALLTYPE Clone(IStream** clone) override;

 private:
  std::atomic<ULONG> ref_count_{1};
  HANDLE handle_;
  bool own_;
};

}  // namespace qpk::providers
