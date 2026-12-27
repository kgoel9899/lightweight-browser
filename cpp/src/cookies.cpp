// Cookies that end with a session. The engine deletes them whenever it closes, and it closes with the last page. Chrome
// keeps them when it opens last time's tabs again, and so does Feather: without them, websites forget sign-ins and
// "I'm not a robot" checks at every start. They're kept per profile, encrypted for the Windows account like the engine's own.
#include "app.h"

#include <wincrypt.h>

static std::wstring File(Profile* p) { return Join(p->dir, L"session-cookies"); }

static bool Crypt(std::string in, std::string& out, bool protect) {
  DATA_BLOB i = {(DWORD)in.size(), (BYTE*)in.data()}, o = {};
  if (!(protect ? CryptProtectData(&i, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &o)
                : CryptUnprotectData(&i, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &o))) return false;
  out.assign((char*)o.pbData, o.cbData);
  LocalFree(o.pbData);
  return true;
}

static ComPtr<ICoreWebView2CookieManager> Manager(ICoreWebView2* web) {
  ComPtr<ICoreWebView2_2> w2;
  ComPtr<ICoreWebView2CookieManager> m;
  if (web && SUCCEEDED(web->QueryInterface(IID_PPV_ARGS(&w2)))) w2->get_CookieManager(&m);
  return m;
}

static bool Counts(Tab* t, Profile* p) { return t->web && !t->own && !t->win->incognito && t->win->profile == p; }

// A page of this profile that can be asked, an awake one if there is one.
static ICoreWebView2* PageOf(Profile* p, const Tab* but = nullptr) {
  ICoreWebView2* r = nullptr;
  for (auto& w : g.windows) for (auto& t : w->tabs) if (t.get() != but && Counts(t.get(), p)) {
    if (t->state == TabState::Live) return t->web.Get();
    r = t->web.Get();
  }
  return r;
}
bool LastPage(Tab* t) { return Counts(t, t->win->profile) && !PageOf(t->win->profile, t); }

void KeepCookies(Profile* p, ICoreWebView2* web, std::function<void()> then) {
  if (!g.set.restore) DeleteFileW(File(p).c_str());
  auto m = Manager(web);
  if (!g.set.restore || p->cookies != Profile::Ready || !m) { then(); return; }
  std::wstring pid = p->id;
  HRESULT hr = m->GetCookies(L"", Cb<ICoreWebView2GetCookiesCompletedHandler>([pid, then](HRESULT hr, ICoreWebView2CookieList* l) {
    Profile* p = FindProfile(pid);
    UINT n = 0;
    if (p && SUCCEEDED(hr) && l && SUCCEEDED(l->get_Count(&n))) {
      Json a = Json::Arr();
      for (UINT i = 0; i < n; ++i) {
        ComPtr<ICoreWebView2Cookie> c;
        BOOL session = FALSE, secure = FALSE, http = FALSE;
        COREWEBVIEW2_COOKIE_SAME_SITE_KIND same = COREWEBVIEW2_COOKIE_SAME_SITE_KIND_LAX;
        if (FAILED(l->GetValueAtIndex(i, &c)) || FAILED(c->get_IsSession(&session)) || !session) continue;
        LPWSTR name = nullptr, value = nullptr, domain = nullptr, path = nullptr;
        c->get_Name(&name); c->get_Value(&value); c->get_Domain(&domain); c->get_Path(&path);
        c->get_IsSecure(&secure); c->get_IsHttpOnly(&http); c->get_SameSite(&same);
        Json j = Json::Arr();
        j.Push(Take(name)); j.Push(Take(value)); j.Push(Take(domain)); j.Push(Take(path));
        j.Push(secure != FALSE); j.Push(http != FALSE); j.Push((int)same);
        a.Push(j);
      }
      std::string text = Utf8(a.Dump()), sealed;
      if (text != p->cookieText && Crypt(text, sealed, true) && WriteAll(File(p), sealed)) p->cookieText = text;
    }
    then();
  }).Get());
  if (FAILED(hr)) then();
}

// Hands the kept cookies to the engine before the profile's first page goes anywhere.
void RestoreCookies(Tab* t, std::function<void()> then) {
  Profile* p = t->win->profile;
  if (!Counts(t, p)) { then(); return; }
  if (p->cookies != Profile::Restoring && LastPage(t)) p->cookies = Profile::Gone;  // with no page open the engine had closed
  if (p->cookies == Profile::Ready) { then(); return; }
  p->whenCookies.push_back(std::move(then));
  if (p->cookies == Profile::Restoring) return;
  p->cookies = Profile::Restoring;
  std::wstring pid = p->id;
  auto done = [pid] {
    Profile* p = FindProfile(pid);
    if (!p) return;
    p->cookies = Profile::Ready;
    auto q = std::move(p->whenCookies);
    p->whenCookies.clear();
    for (auto& f : q) f();
  };
  std::string sealed, text;
  Json a;
  auto m = Manager(t->web.Get());
  if (!g.set.restore || !m || !ReadAll(File(p), sealed) || !Crypt(sealed, text, false) || !Json::Parse(Wide(text), a)) { done(); return; }
  for (auto& j : a.a) {
    ComPtr<ICoreWebView2Cookie> c;
    if (j.a.size() != 7 || FAILED(m->CreateCookie(j.a[0].s.c_str(), j.a[1].s.c_str(), j.a[2].s.c_str(), j.a[3].s.c_str(), &c))) continue;
    c->put_IsSecure(j.a[4].b);
    c->put_IsHttpOnly(j.a[5].b);
    c->put_SameSite((COREWEBVIEW2_COOKIE_SAME_SITE_KIND)j.a[6].Int());
    m->AddOrUpdateCookie(c.Get());
  }
  // The engine doesn't say when it has them, but it answers in order.
  if (FAILED(m->GetCookies(L"", Cb<ICoreWebView2GetCookiesCompletedHandler>([done](HRESULT, ICoreWebView2CookieList*) { done(); }).Get()))) done();
}

void ForgetCookies(Profile* p) {
  DeleteFileW(File(p).c_str());
  p->cookieText.clear();
}

void KeepAllCookies() {
  for (auto& p : g.profiles) if (auto* web = PageOf(p.get())) KeepCookies(p.get(), web, [] {});
}

// Before Feather closes. `then` runs once, after a second at the latest.
void KeepAllCookies(std::function<void()> then) {
  auto left = std::make_shared<int>(1);
  auto once = std::make_shared<std::function<void()>>(std::move(then));
  auto end = [once] { if (*once) { auto f = std::move(*once); *once = nullptr; f(); } };
  auto one = [left, end] { if (!--*left) Post(end); };
  for (auto& p : g.profiles) if (auto* web = PageOf(p.get())) { ++*left; KeepCookies(p.get(), web, one); }
  one();
  Background([end] { Sleep(1000); Post(end); });
}
