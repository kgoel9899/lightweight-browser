#include "wv2.h"

#include <vector>

#include "../third_party/webview2/WebView2Loader.h"

namespace {
LPWSTR Dup(const std::wstring& s) {
  auto* p = (LPWSTR)CoTaskMemAlloc((s.size() + 1) * sizeof(wchar_t));
  if (p) memcpy(p, s.c_str(), (s.size() + 1) * sizeof(wchar_t));
  return p;
}
HRESULT Give(const std::wstring& s, LPWSTR* v) {
  if (!v) return E_POINTER;
  *v = Dup(s);
  return *v ? S_OK : E_OUTOFMEMORY;
}
HRESULT Give(BOOL b, BOOL* v) {
  if (!v) return E_POINTER;
  *v = b;
  return S_OK;
}
#define REFCOUNT                                                                         \
  ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&ref_); }      \
  ULONG STDMETHODCALLTYPE Release() override {                                           \
    ULONG r = InterlockedDecrement(&ref_);                                               \
    if (!r) delete this;                                                                 \
    return r;                                                                            \
  }                                                                                      \
  LONG ref_ = 1;

class Options final : public ICoreWebView2EnvironmentOptions,
                      public ICoreWebView2EnvironmentOptions5,
                      public ICoreWebView2EnvironmentOptions6 {
 public:
  explicit Options(std::wstring args) : args_(std::move(args)) {}
  virtual ~Options() = default;
  HRESULT STDMETHODCALLTYPE QueryInterface(REFIID r, void** p) override {
    if (!p) return E_POINTER;
    if (r == __uuidof(IUnknown) || r == __uuidof(ICoreWebView2EnvironmentOptions)) *p = static_cast<ICoreWebView2EnvironmentOptions*>(this);
    else if (r == __uuidof(ICoreWebView2EnvironmentOptions5)) *p = static_cast<ICoreWebView2EnvironmentOptions5*>(this);
    else if (r == __uuidof(ICoreWebView2EnvironmentOptions6)) *p = static_cast<ICoreWebView2EnvironmentOptions6*>(this);
    else { *p = nullptr; return E_NOINTERFACE; }
    AddRef();
    return S_OK;
  }
  REFCOUNT
  HRESULT STDMETHODCALLTYPE get_AdditionalBrowserArguments(LPWSTR* v) override { return Give(args_, v); }
  HRESULT STDMETHODCALLTYPE put_AdditionalBrowserArguments(LPCWSTR) override { return S_OK; }
  HRESULT STDMETHODCALLTYPE get_Language(LPWSTR* v) override { return Give(std::wstring(), v); }
  HRESULT STDMETHODCALLTYPE put_Language(LPCWSTR) override { return S_OK; }
  HRESULT STDMETHODCALLTYPE get_TargetCompatibleBrowserVersion(LPWSTR* v) override { return Give(std::wstring(L"118.0.2088.41"), v); }
  HRESULT STDMETHODCALLTYPE put_TargetCompatibleBrowserVersion(LPCWSTR) override { return S_OK; }
  HRESULT STDMETHODCALLTYPE get_AllowSingleSignOnUsingOSPrimaryAccount(BOOL* v) override { return Give(FALSE, v); }
  HRESULT STDMETHODCALLTYPE put_AllowSingleSignOnUsingOSPrimaryAccount(BOOL) override { return S_OK; }

  HRESULT STDMETHODCALLTYPE get_EnableTrackingPrevention(BOOL* v) override { return Give(TRUE, v); }
  HRESULT STDMETHODCALLTYPE put_EnableTrackingPrevention(BOOL) override { return S_OK; }
  HRESULT STDMETHODCALLTYPE get_AreBrowserExtensionsEnabled(BOOL* v) override { return Give(TRUE, v); }
  HRESULT STDMETHODCALLTYPE put_AreBrowserExtensionsEnabled(BOOL) override { return S_OK; }

 private:
  std::wstring args_;
};
}  // namespace

HRESULT CreateEngine(const EngineOptions& o, ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler* done) {
  ComPtr<Options> opt;
  opt.Attach(new Options(o.args));
  return CreateCoreWebView2EnvironmentWithOptions(nullptr, o.dataDir.c_str(), static_cast<ICoreWebView2EnvironmentOptions*>(opt.Get()), done);
}

std::wstring EngineVersion() {
  LPWSTR v = nullptr;
  if (FAILED(GetAvailableCoreWebView2BrowserVersionString(nullptr, &v))) return L"";
  return Take(v);
}
