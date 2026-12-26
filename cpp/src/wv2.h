// Glue for calling WebView2 from plain C++ (no WRL implements.h, so it also builds with MinGW).
#pragma once
#include <windows.h>
#include <wrl/client.h>

#include <string>
#include <utility>

#include "../third_party/webview2/WebView2.h"
#ifdef __MINGW32__
#include "../third_party/webview2/WebView2Uuids.h"
#endif

using Microsoft::WRL::ComPtr;

namespace wv2 {
template <class M>
struct Sig;
template <class C, class... A>
struct Sig<HRESULT (STDMETHODCALLTYPE C::*)(A...)> {
  template <class I, class F>
  class Impl final : public I {
   public:
    explicit Impl(F f) : f_(std::move(f)) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** p) override {
      if (!p) return E_POINTER;
      if (riid == __uuidof(IUnknown) || riid == __uuidof(I)) { *p = static_cast<I*>(this); AddRef(); return S_OK; }
      *p = nullptr;
      return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&ref_); }
    ULONG STDMETHODCALLTYPE Release() override {
      ULONG r = InterlockedDecrement(&ref_);
      if (!r) delete this;
      return r;
    }
    HRESULT STDMETHODCALLTYPE Invoke(A... a) override { f_(a...); return S_OK; }

   private:
    virtual ~Impl() = default;
    LONG ref_ = 1;
    F f_;
  };
};
}  // namespace wv2

// Cb<Interface>([](args) { ... }): a completion or event handler made from a lambda.
template <class I, class F>
ComPtr<I> Cb(F f) {
  ComPtr<I> p;
  p.Attach(new typename wv2::Sig<decltype(&I::Invoke)>::template Impl<I, F>(std::move(f)));
  return p;
}

inline std::wstring Take(LPWSTR s) {
  std::wstring r = s ? s : L"";
  if (s) CoTaskMemFree(s);
  return r;
}

// Creates the engine's shared environment; `done` runs on this thread later.
struct EngineOptions {
  std::wstring dataDir, args;
};
HRESULT CreateEngine(const EngineOptions& o, ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler* done);
std::wstring EngineVersion();  // "" when the runtime isn't installed
