// Chrome extensions: installing, updating, and their toolbar pop-ups.
//
// The engine runs the extensions themselves. It has no buttons or pop-ups for them, so those are here.
#include "app.h"

#include <windowsx.h>
#include <algorithm>

#include "crx.h"

// ---------------------------------------------------------------- what's installed

ExtInfo* Profile::Ext(const std::wstring& id) {
  for (auto& e : exts) if (e.id == id) return &e;
  return nullptr;
}
static void LoadIcon(ExtInfo& e) {
  if (e.bmp) { DeleteObject(e.bmp); e.bmp = nullptr; }
  std::string png;
  if (!e.icon.empty() && ReadAll(Join(e.dir, Replace(e.icon, L"/", L"\\")), png)) e.bmp = PngToBitmap(png, 36);
}
void Profile::LoadExts() {
  Json a;
  LoadJson(Join(dir, L"extensions.json"), a);
  for (auto& j : a.a) {
    ExtInfo e;
    std::wstring err;
    e.dir = j[L"dir"].Str();
    if (e.dir.empty() || !ReadManifest(e.dir, e, err)) continue;
    e.id = j[L"id"].Str();
    e.enabled = j[L"enabled"].Truth(true);
    e.pinned = j[L"pinned"].Truth();
    e.fromStore = j[L"store"].Truth();
    LoadIcon(e);
    exts.push_back(std::move(e));
  }
}
void Profile::SaveExts() {
  Json a = Json::Arr();
  for (auto& e : exts) {
    Json j = Json::Obj();
    j.Set(L"id", e.id);
    j.Set(L"dir", e.dir);
    j.Set(L"name", e.name);
    j.Set(L"enabled", e.enabled);
    j.Set(L"pinned", e.pinned);
    j.Set(L"store", e.fromStore);
    a.Push(j);
  }
  SaveJson(Join(dir, L"extensions.json"), a);
}

// "__MSG_name__" stands for a translated text in _locales.
static std::wstring Translate(const std::wstring& dir, const std::wstring& deflt, const std::wstring& s) {
  if (!Starts(s, L"__MSG_") || !Ends(s, L"__") || s.size() < 9) return s;
  std::wstring key = Lower(s.substr(6, s.size() - 8));
  wchar_t lang[LOCALE_NAME_MAX_LENGTH] = {};
  GetUserDefaultLocaleName(lang, LOCALE_NAME_MAX_LENGTH);
  std::wstring l = Replace(lang, L"-", L"_");
  for (auto& loc : {l, l.substr(0, l.find(L'_')), deflt, std::wstring(L"en"), std::wstring(L"en_US")}) {
    if (loc.empty() || loc.find_first_of(L"\\/.") != std::wstring::npos) continue;
    Json m;
    if (!LoadJson(Join(dir, L"_locales\\" + loc + L"\\messages.json"), m)) continue;
    for (auto& kv : m.o) if (Lower(kv.first) == key) return kv.second[L"message"].Str(s);
  }
  return s;
}

static bool SafeRel(const std::wstring& p) { return p.find(L"..") == std::wstring::npos && p.find(L':') == std::wstring::npos && !Starts(p, L"//"); }

bool ReadManifest(const std::wstring& dir, ExtInfo& e, std::wstring& err) {
  Json m;
  if (!LoadJson(Join(dir, L"manifest.json"), m) || !m.IsObject()) { err = L"There's no readable manifest.json in that folder."; return false; }
  std::wstring dl = m[L"default_locale"].Str();
  e.dir = dir;
  e.name = Trim(Translate(dir, dl, m[L"name"].Str(L"Extension")));
  e.description = Trim(Translate(dir, dl, m[L"description"].Str()));
  e.version = m[L"version"].Str();
  if (m[L"theme"].IsObject()) { err = L"Chrome themes can't be used here."; return false; }
  if (m[L"app"].IsObject()) { err = L"This is an old Chrome app, not an extension."; return false; }
  if (m[L"manifest_version"].Int() < 3) { err = e.name + L" is made for an older kind of extension (Manifest V2) that Chrome has stopped running too."; return false; }
  auto clean = [](std::wstring s) { while (Starts(s, L"/") || Starts(s, L"./")) s = s.substr(s[0] == L'.' ? 2 : 1); return SafeRel(s) ? s : std::wstring(); };
  e.popup = clean(m[L"action"][L"default_popup"].Str());
  e.options = clean(m[L"options_ui"][L"page"].Str(m[L"options_page"].Str()));
  int best = 0;
  auto icons = [&](const Json& j) {
    if (j.IsString()) { if (!best) e.icon = clean(j.s); return; }
    for (auto& kv : j.o) {
      int n = _wtoi(kv.first.c_str());
      // The nearest size at or above 32.
      if (!best || (best < 32 ? n > best : n >= 32 && n < best)) { best = n; e.icon = clean(kv.second.Str()); }
    }
  };
  icons(m[L"icons"]);
  if (e.icon.empty()) icons(m[L"action"][L"default_icon"]);
  if (Ends(Lower(e.icon), L".svg")) e.icon.clear();
  return true;
}

// ---------------------------------------------------------------- installing

static bool CopyTree(const std::wstring& from, const std::wstring& to, bool top, int depth = 0) {
  if (depth > 30 || !MakeDirs(to)) return false;
  for (auto& f : ListDir(from, false)) {
    if (top && f[0] == L'_') continue;
    if (!CopyFileW(Join(from, f).c_str(), Join(to, f).c_str(), FALSE)) return false;
    SetFileAttributesW(Join(to, f).c_str(), FILE_ATTRIBUTE_NORMAL);
  }
  for (auto& d : ListDir(from, true)) {
    // Names that start with "_" are Chrome's own (_metadata); the engine refuses folders that have them.
    if (top && d[0] == L'_' && d != L"_locales" && d != L"_platform_specific") continue;
    if (!CopyTree(Join(from, d), Join(to, d), false, depth + 1)) return false;
  }
  return true;
}

static const int kPatience = 60000;  // for one extension, in milliseconds

// Hands an unpacked extension to the engine. `dir` is already inside the profile.
static void AddToEngine(Profile* p, const std::wstring& dir, bool fromStore, const std::wstring& want,
                        std::function<void(std::wstring, std::wstring)> then) {
  // The engine may not answer. Whoever waits goes on after a while, and the extension still counts if it comes later.
  auto told = std::make_shared<bool>(false);
  auto done = [told, then](std::wstring err, std::wstring name) { if (!*told) { *told = true; then(err, name); } };
  ExtInfo e;
  std::wstring err;
  if (!ReadManifest(dir, e, err)) { RemoveTree(dir); done(err, L""); return; }
  std::wstring pid = p->id;
  WithHiddenView(p, [=](ICoreWebView2Profile* engine) {
  ComPtr<ICoreWebView2Profile7> p7;
  if (!engine || FAILED(engine->QueryInterface(IID_PPV_ARGS(&p7)))) {
    RemoveTree(dir);
    done(engine ? L"This PC's WebView2 Runtime is too old for extensions. Run Windows Update and try again." : L"The web engine isn't running. Try again.", L"");
    return;
  }
  auto over = HoldHiddenView(FindProfile(pid));
  Later(kPatience, [=] {
    if (*told) return;
    Log(L"the engine hasn't answered about an extension yet");
    done(e.name + L" wasn't finished after a minute. If it doesn't show up under Extensions, add it from its page in the Chrome Web Store.", L"");
  });
  HRESULT hr = p7->AddBrowserExtension(dir.c_str(), Cb<ICoreWebView2ProfileAddBrowserExtensionCompletedHandler>(
      [=](HRESULT hr, ICoreWebView2BrowserExtension* x) {
        over();
        Profile* p = FindProfile(pid);
        if (FAILED(hr) || !x || !p) {
          Log(L"adding an extension failed: 0x%08lx", (unsigned long)hr);
          RemoveTree(dir);
          done(e.name + L" couldn't be added. The engine didn't accept it (" + Fmt(L"0x%08lX", (unsigned long)hr) + L").", L"");
          return;
        }
        LPWSTR s = nullptr;
        x->get_Id(&s);
        ExtInfo n = e;
        n.id = Take(s);
        if (!want.empty() && n.id != want) Log(L"extension id differs from the one asked for");
        n.fromStore = fromStore;
        std::wstring old;
        if (ExtInfo* o = p->Ext(n.id)) {
          n.pinned = o->pinned;
          old = o->dir;
          if (o->bmp) DeleteObject(o->bmp);
          *o = n;
        } else {
          int pins = 0;
          for (auto& k : p->exts) pins += k.pinned;
          n.pinned = pins < 4 && !n.popup.empty();
          p->exts.push_back(n);
        }
        LoadIcon(*p->Ext(n.id));
        p->SaveExts();
        if (!old.empty() && old != dir) RemoveTree(old);
        for (auto& w : g.windows) { w->Redraw(true); w->Layout(); }
        ShowExts(p);
        done(L"", n.name);
      }).Get());
  if (FAILED(hr)) { over(); RemoveTree(dir); done(e.name + L" couldn't be added.", L""); }
  });
}

static std::wstring FreshDir(Profile* p) {
  static LONG n = 0;
  return Join(Join(p->dir, L"Extensions"), Fmt(L"%llx%lx", (unsigned long long)(Now() * 1000), InterlockedIncrement(&n)));
}

void InstallFolder(Profile* p, const std::wstring& src, bool fromStore, std::function<void(std::wstring, std::wstring)> done) {
  std::wstring to = FreshDir(p), pid = p->id;
  Background([=] {
    ExtInfo e;
    std::wstring err;
    bool ok = ReadManifest(src, e, err);
    if (ok && !CopyTree(src, to, true)) { ok = false; err = L"Couldn't copy " + e.name + L"."; RemoveTree(to); }
    Post([=] {
      Profile* p = FindProfile(pid);
      if (!ok || !p) { done(err.empty() ? L"That profile was removed." : err, L""); return; }
      AddToEngine(p, to, fromStore, L"", done);
    });
  });
}

void InstallCrx(Profile* p, const std::string& crx, const std::string& want, bool fromStore, std::function<void(std::wstring, std::wstring)> done) {
  std::wstring to = FreshDir(p), pid = p->id;
  auto data = std::make_shared<std::string>(crx);
  Background([=] {
    std::string id = want, zip, key;
    std::wstring err;
    bool ok = CrxVerify(*data, id, zip, key, err) && Unzip(zip, to, err);
    Json m;
    if (ok) {
      // Chrome also writes the key into the manifest: it keeps the extension's id, and its saved data, the same.
      ok = LoadJson(Join(to, L"manifest.json"), m) && m.IsObject();
      if (ok) { m.Set(L"key", Wide(key)); m.Erase(L"update_url"); ok = SaveJson(Join(to, L"manifest.json"), m); }
      if (!ok) err = L"The extension's manifest can't be read.";
    }
    if (!ok) RemoveTree(to);
    Post([=] {
      Profile* p = FindProfile(pid);
      if (!ok || !p) { done(err, L""); return; }
      AddToEngine(p, to, fromStore, Wide(id), done);
    });
  });
}

static std::wstring StoreCall(const std::wstring& response, const std::wstring& x) {
  std::wstring v = g.engineVersion.empty() ? L"140.0.0.0" : g.engineVersion.substr(0, g.engineVersion.find(L' '));
  return L"https://clients2.google.com/service/update2/crx?response=" + response + L"&os=win&arch=x64&prod=chromiumcrx&prodversion=" + v + L"&acceptformat=crx3&x=" + x;
}

void InstallFromStore(Profile* p, const std::wstring& id, std::function<void(std::wstring, std::wstring)> done) {
  std::wstring pid = p->id, url = StoreCall(L"redirect", L"id%3D" + id + L"%26uc");
  Background([=] {
    auto body = std::make_shared<std::string>();
    bool ok = HttpGet(url, *body, 200u << 20) && !body->empty();
    Post([=] {
      Profile* p = FindProfile(pid);
      if (!ok || !p) { done(L"The Chrome Web Store didn't send this extension. Check the connection and try again.", L""); return; }
      InstallCrx(p, *body, Utf8(id), true, done);
    });
  });
}

void UpdateExtensions(Profile* p, std::function<void(int, std::wstring)> done) {
  std::vector<std::pair<std::wstring, std::wstring>> v;
  for (auto& e : p->exts) if (e.fromStore) v.emplace_back(e.id, e.version);
  if (v.empty()) { done(0, L""); return; }
  std::vector<std::wstring> urls;
  for (auto& k : v) urls.push_back(StoreCall(L"updatecheck", L"id%3D" + k.first + L"%26v%3D" + k.second + L"%26uc"));
  std::wstring pid = p->id;
  Background([=] {
    std::vector<std::wstring> stale;
    int failed = 0;
    for (size_t i = 0; i < v.size(); ++i) {
      std::string x;
      if (!HttpGet(urls[i], x, 1 << 20)) { ++failed; continue; }
      size_t u = x.find("<updatecheck");
      size_t e = u == std::string::npos ? u : x.find('>', u);
      if (e == std::string::npos) continue;
      std::string tag = x.substr(u, e - u);
      if (tag.find("status=\"ok\"") != std::string::npos && tag.find("version=\"" + Utf8(v[i].second) + "\"") == std::string::npos) stale.push_back(v[i].first);
    }
    Post([=] {
      Profile* p = FindProfile(pid);
      if (!p) return;
      if (stale.empty()) { done(0, failed ? L"Couldn't reach the Chrome Web Store." : L""); return; }
      auto left = std::make_shared<int>((int)stale.size());
      auto good = std::make_shared<int>(0);
      for (auto& id : stale) InstallFromStore(p, id, [=](std::wstring err, std::wstring) { if (err.empty()) ++*good; if (!--*left) done(*good, L""); });
    });
  });
}

void WithEngineExt(Profile* p, const std::wstring& id, std::function<void(ICoreWebView2BrowserExtension*)> f) {
  WithProfile(p, [=](ICoreWebView2Profile* engine) {
  ComPtr<ICoreWebView2Profile7> p7;
  if (!engine || FAILED(engine->QueryInterface(IID_PPV_ARGS(&p7)))) { f(nullptr); return; }
  p7->GetBrowserExtensions(Cb<ICoreWebView2ProfileGetBrowserExtensionsCompletedHandler>([=](HRESULT hr, ICoreWebView2BrowserExtensionList* l) {
    UINT n = 0;
    if (SUCCEEDED(hr) && l) l->get_Count(&n);
    for (UINT i = 0; i < n; ++i) {
      ComPtr<ICoreWebView2BrowserExtension> x;
      LPWSTR s = nullptr;
      if (FAILED(l->GetValueAtIndex(i, &x)) || FAILED(x->get_Id(&s)) || Take(s) != id) continue;
      f(x.Get());
      return;
    }
    f(nullptr);
  }).Get());
  });
}

void RemoveExtension(Profile* p, const std::wstring& id) {
  ExtInfo* e = p->Ext(id);
  if (!e) return;
  std::wstring dir = e->dir;
  if (e->bmp) DeleteObject(e->bmp);
  p->exts.erase(p->exts.begin() + (e - p->exts.data()));
  p->SaveExts();
  HideExtension();
  WithEngineExt(p, id, [dir](ICoreWebView2BrowserExtension* x) {
    if (x) x->Remove(Cb<ICoreWebView2BrowserExtensionRemoveCompletedHandler>([dir](HRESULT) { RemoveTree(dir); }).Get());
    else RemoveTree(dir);
  });
  for (auto& w : g.windows) { w->Redraw(true); w->Layout(); }
}

void EnableExtension(Profile* p, const std::wstring& id, bool on) {
  ExtInfo* e = p->Ext(id);
  if (!e) return;
  e->enabled = on;
  p->SaveExts();
  WithEngineExt(p, id, [on](ICoreWebView2BrowserExtension* x) { if (x) x->Enable(on, Cb<ICoreWebView2BrowserExtensionEnableCompletedHandler>([](HRESULT) {}).Get()); });
  for (auto& w : g.windows) { w->Redraw(true); w->Layout(); }
}

std::wstring StoreId(const std::wstring& url) {
  static const std::wstring a = L"https://chromewebstore.google.com/detail/", b = L"https://chrome.google.com/webstore/detail/";
  if (!Starts(url, a) && !Starts(url, b)) return L"";
  std::wstring u = url.substr(0, url.find_first_of(L"?#"));
  while (!u.empty() && u.back() == L'/') u.pop_back();
  std::wstring id = u.substr(u.find_last_of(L'/') + 1);
  if (id.size() != 32) return L"";
  for (wchar_t c : id) if (c < L'a' || c > L'p') return L"";
  return id;
}

// The engine hands out its profile object only through a web view. Any page of that profile will do. When there is none, a
// hidden one is made for the job and closed a little later, but not before the engine is done with an extension: its answer
// would never come. What's asked for in the next few seconds shares it.
static ComPtr<ICoreWebView2Profile> ProfileOf(ICoreWebView2* web) {
  ComPtr<ICoreWebView2_13> w13;
  ComPtr<ICoreWebView2Profile> e;
  if (web && SUCCEEDED(web->QueryInterface(IID_PPV_ARGS(&w13)))) w13->get_Profile(&e);
  return e;
}
static ComPtr<ICoreWebView2Profile> ProfileOf(ICoreWebView2Controller* c) {
  ComPtr<ICoreWebView2> web;
  if (c) c->get_CoreWebView2(&web);
  return ProfileOf(web.Get());
}
static void CloseHelper(const std::wstring& pid, ComPtr<ICoreWebView2Controller> c, int ms) {
  Later(ms, [=] {
    Profile* p = FindProfile(pid);
    if (p && p->helperBusy) { CloseHelper(pid, c, 2000); return; }
    if (p && p->helper == c) p->helper = nullptr;
    c->Close();
  });
}
// Many extensions open a welcome page when they're added. The engine would show it in a window of its own, outside Feather and
// awake for good. Here it becomes a tab that loads when it's picked.
static void CatchPages(const std::wstring& pid, ICoreWebView2Controller* c) {
  ComPtr<ICoreWebView2> web;
  c->get_CoreWebView2(&web);
  EventRegistrationToken k;
  if (web) web->add_NewWindowRequested(Cb<ICoreWebView2NewWindowRequestedEventHandler>([pid](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* a) {
    LPWSTR u = nullptr;
    a->get_Uri(&u);
    a->put_Handled(TRUE);
    const std::wstring url = Take(u);
    const bool own = Starts(url, L"chrome-extension://");
    if (!own && !Starts(url, L"http")) return;
    Post([=] {
      Profile* p = FindProfile(pid);
      Window* w = nullptr;
      for (auto& x : g.windows) if (x->profile == p && !x->incognito && !x->popup && (!w || x.get() == g.front)) w = x.get();
      if (!w) return;
      for (auto& t : w->tabs) if (t->url == url) return;
      const ExtInfo* e = own ? p->Ext(UrlHost(url)) : nullptr;
      AddResting(w, {{url, e ? e->name : own ? L"Extension" : UrlHost(url)}});
    });
  }).Get(), &k);
}
static void HelperCame(const std::wstring& pid, ICoreWebView2Controller* c) {
  Profile* p = FindProfile(pid);
  if (!p) { if (c) c->Close(); return; }
  if (c) {
    c->put_IsVisible(FALSE);
    CatchPages(pid, c);
    p->helper = c;
    p->helperMade = GetTickCount64();
    CloseHelper(pid, c, 20000);
  } else Log(L"no view for a profile");
  p->helperComing = false;
  auto e = ProfileOf(c);
  auto q = std::move(p->whenHelper);
  p->whenHelper.clear();
  for (auto& f : q) f(e.Get());
}
void WithProfile(Profile* p, std::function<void(ICoreWebView2Profile*)> f) {
  for (auto& w : g.windows) for (auto& t : w->tabs)
    if (t->web && !t->own && !w->incognito && w->profile == p) { f(ProfileOf(t->web.Get()).Get()); return; }
  WithHiddenView(p, std::move(f));
}
std::function<void()> HoldHiddenView(Profile* p) {
  if (!p) return [] {};
  ++p->helperBusy;
  std::function<void()> over = [pid = p->id, still = std::make_shared<bool>(true)] {
    if (Profile* p = FindProfile(pid); p && *still) --p->helperBusy;
    *still = false;
  };
  Later(5 * kPatience, over);  // not for ever
  return over;
}
void WithHiddenView(Profile* p, std::function<void(ICoreWebView2Profile*)> f) {
  if (p->helper && GetTickCount64() - p->helperMade < 5000) { f(ProfileOf(p->helper.Get()).Get()); return; }
  p->whenHelper.push_back(std::move(f));
  if (p->helperComing) return;
  p->helperComing = true;
  const std::wstring pid = p->id;
  auto answered = std::make_shared<bool>(false);
  auto came = [=](ICoreWebView2Controller* c) {
    if (*answered) { if (c) c->Close(); return; }
    *answered = true;
    HelperCame(pid, c);
  };
  Later(30000, [=] { came(nullptr); });  // whoever waits is told either way
  WithEngine([=] {
    ComPtr<ICoreWebView2Environment10> e10;
    ComPtr<ICoreWebView2ControllerOptions> opt;
    if (!g.env || FAILED(g.env.As(&e10)) || FAILED(e10->CreateCoreWebView2ControllerOptions(&opt))) { came(nullptr); return; }
    opt->put_ProfileName(pid.c_str());
    if (FAILED(e10->CreateCoreWebView2ControllerWithOptions(g.msg, opt.Get(), Cb<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
          [=](HRESULT, ICoreWebView2Controller* c) { came(c); }).Get()))) came(nullptr);
  });
}

static void ApplyTo(ICoreWebView2Profile* e) {
  e->put_PreferredColorScheme(g.set.theme == 1 ? COREWEBVIEW2_PREFERRED_COLOR_SCHEME_LIGHT : g.set.theme == 2 ? COREWEBVIEW2_PREFERRED_COLOR_SCHEME_DARK : COREWEBVIEW2_PREFERRED_COLOR_SCHEME_AUTO);
  ComPtr<ICoreWebView2Profile3> p3;
  if (SUCCEEDED(e->QueryInterface(IID_PPV_ARGS(&p3)))) p3->put_PreferredTrackingPreventionLevel((COREWEBVIEW2_TRACKING_PREVENTION_LEVEL)g.set.tracking);
}

void ApplyProfileSettings() {
  for (auto& w : g.windows) for (auto& t : w->tabs) {  // every profile with a page open; the rest get it when they start
    ComPtr<ICoreWebView2_13> w13;
    ComPtr<ICoreWebView2Profile> e;
    if (t->web && SUCCEEDED(t->web.As(&w13)) && SUCCEEDED(w13->get_Profile(&e))) ApplyTo(e.Get());
  }
}

void SyncProfile(Profile* p) {
  if (p->synced) return;
  p->synced = true;
  std::wstring pid = p->id;
  WithProfile(p, [pid](ICoreWebView2Profile* e) {
    Profile* p = FindProfile(pid);
    ComPtr<ICoreWebView2Profile7> p7;
    if (!e || !p) return;
    ApplyTo(e);
    SyncAdblock(p, [] {});
    if (p->exts.empty() || FAILED(e->QueryInterface(IID_PPV_ARGS(&p7)))) return;
    // The engine remembers extensions by itself. Put back any it has lost (it drops one whose files changed).
    p7->GetBrowserExtensions(Cb<ICoreWebView2ProfileGetBrowserExtensionsCompletedHandler>([pid, p7](HRESULT hr, ICoreWebView2BrowserExtensionList* l) {
      Profile* p = FindProfile(pid);
      if (!p || FAILED(hr) || !l) return;
      std::map<std::wstring, bool> have;
      UINT n = 0;
      l->get_Count(&n);
      for (UINT i = 0; i < n; ++i) {
        ComPtr<ICoreWebView2BrowserExtension> x;
        LPWSTR s = nullptr;
        if (SUCCEEDED(l->GetValueAtIndex(i, &x)) && SUCCEEDED(x->get_Id(&s))) have[Take(s)] = true;
      }
      for (auto& e : p->exts) {
        if (have.count(e.id)) continue;
        bool on = e.enabled;
        p7->AddBrowserExtension(e.dir.c_str(), Cb<ICoreWebView2ProfileAddBrowserExtensionCompletedHandler>([on](HRESULT hr, ICoreWebView2BrowserExtension* x) {
          if (SUCCEEDED(hr) && x && !on) x->Enable(FALSE, Cb<ICoreWebView2BrowserExtensionEnableCompletedHandler>([](HRESULT) {}).Get());
        }).Get());
      }
    }).Get());
  });
}

// ---------------------------------------------------------------- the pop-up under a toolbar button

static struct {
  HWND hwnd = nullptr, owner = nullptr;
  std::wstring id;
  POINT corner = {};  // its top right corner, on the screen
  int dpi = 96;
  ComPtr<ICoreWebView2Controller> ctrl;
  ComPtr<ICoreWebView2> web;
  ULONGLONG closed = 0;
} pop;

bool ExtensionPopupOpen() { return pop.hwnd != nullptr; }

void HideExtension() {
  if (!pop.hwnd) return;
  HWND h = pop.hwnd;
  pop.hwnd = nullptr;
  pop.closed = GetTickCount64();
  auto c = pop.ctrl;
  pop.ctrl.Reset();
  pop.web.Reset();
  ShowWindow(h, SW_HIDE);
  Post([c, h] { if (c) c->Close(); DestroyWindow(h); });
}

static void SizePop(int cssW, int cssH) {
  if (!pop.hwnd) return;
  auto S = [](int v) { return MulDiv(v, pop.dpi, 96); };
  int w = S(std::clamp(cssW, 25, 800)) + 2, h = S(std::clamp(cssH, 25, 600)) + 2;  // Chrome's own limits
  MONITORINFO mi = {};
  mi.cbSize = sizeof mi;
  GetMonitorInfoW(MonitorFromPoint(pop.corner, MONITOR_DEFAULTTONEAREST), &mi);
  h = std::min<int>(h, mi.rcWork.bottom - pop.corner.y - 4);
  int x = std::max<int>(mi.rcWork.left + 4, pop.corner.x - w);
  SetWindowPos(pop.hwnd, HWND_TOP, x, pop.corner.y, w, h, SWP_NOACTIVATE);
  if (pop.ctrl) pop.ctrl->put_Bounds({1, 1, w - 1, h - 1});
}

static LRESULT CALLBACK PopProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  switch (m) {
    case WM_ACTIVATE:
      if (LOWORD(wp) == WA_INACTIVE && pop.hwnd == h) {
        HWND to = (HWND)lp;
        if (!to || GetAncestor(to, GA_ROOTOWNER) != h) Post([h] { if (pop.hwnd == h && GetForegroundWindow() != h) HideExtension(); });
      }
      return 0;
    case WM_SETFOCUS: if (pop.ctrl) pop.ctrl->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC); return 0;
    case WM_ERASEBKGND: { RECT r; GetClientRect(h, &r); FillRect((HDC)wp, &r, (HBRUSH)GetStockObject(GRAY_BRUSH)); return 1; }
    case WM_CLOSE: HideExtension(); return 0;
  }
  return DefWindowProcW(h, m, wp, lp);
}

static std::wstring PopupScript(const std::wstring& pageUrl, const std::wstring& options) {
  return Replace(Replace(Wide(Asset(L"POPUPJS")), L"__PAGE__", Json(pageUrl).Dump()), L"__OPTIONS__", Json(options).Dump());
}

void ShowExtension(Window* w, const std::wstring& id, RECT a) {
  if (pop.hwnd) { bool same = pop.id == id; HideExtension(); if (same) return; }
  ExtInfo* e = w->profile->Ext(id);
  if (!e || !e->enabled) return;
  if (e->popup.empty()) {
    if (!e->options.empty()) NewTab(w, L"chrome-extension://" + id + L"/" + e->options, true);
    else Toast(w, e->name + L" works by itself. It has no window to open.");
    return;
  }
  if (!g.env) { Toast(w, L"Open a web page first."); return; }
  static bool reg = false;
  if (!reg) {
    WNDCLASSW c = {};
    c.style = CS_DROPSHADOW;
    c.lpfnWndProc = PopProc;
    c.hInstance = GetModuleHandleW(nullptr);
    c.lpszClassName = L"FeatherPopup";
    c.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    reg = RegisterClassW(&c);
  }
  pop.id = id;
  pop.owner = w->hwnd;
  pop.dpi = w->dpi;
  pop.corner = {a.right, a.bottom + w->S(4)};
  ClientToScreen(w->hwnd, &pop.corner);
  pop.hwnd = CreateWindowExW(WS_EX_TOOLWINDOW, L"FeatherPopup", nullptr, WS_POPUP | WS_CLIPCHILDREN, 0, 0, 10, 10, w->hwnd, nullptr, GetModuleHandleW(nullptr), nullptr);
  SizePop(320, 200);
  ShowWindow(pop.hwnd, SW_SHOW);
  HWND h = pop.hwnd, ow = w->hwnd;
  std::wstring url = L"chrome-extension://" + id + L"/" + e->popup, script = PopupScript(w->active ? w->active->url : L"", e->options);
  ComPtr<ICoreWebView2Environment10> e10;
  ComPtr<ICoreWebView2ControllerOptions> opt;
  if (FAILED(g.env.As(&e10)) || FAILED(e10->CreateCoreWebView2ControllerOptions(&opt))) return;
  opt->put_ProfileName(w->profile->id.c_str());
  opt->put_IsInPrivateModeEnabled(FALSE);
  e10->CreateCoreWebView2ControllerWithOptions(h, opt.Get(), Cb<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>([=](HRESULT hr, ICoreWebView2Controller* c) {
    if (pop.hwnd != h) { if (c) c->Close(); return; }
    if (FAILED(hr) || !c) { HideExtension(); return; }
    pop.ctrl = c;
    c->get_CoreWebView2(&pop.web);
    RECT r;
    GetClientRect(h, &r);
    c->put_Bounds({1, 1, r.right - 1, r.bottom - 1});
    EventRegistrationToken k;
    pop.web->add_WebMessageReceived(Cb<ICoreWebView2WebMessageReceivedEventHandler>([h](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* a) {
      LPWSTR js = nullptr;
      Json j;
      if (pop.hwnd != h || FAILED(a->get_WebMessageAsJson(&js)) || !Json::Parse(Take(js), j)) return;
      const Json& s = j[L"popupSize"];
      if (s.a.size() == 2) SizePop(s.a[0].Int(), s.a[1].Int());
    }).Get(), &k);
    pop.web->add_NewWindowRequested(Cb<ICoreWebView2NewWindowRequestedEventHandler>([ow](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* a) {
      LPWSTR u = nullptr;
      a->get_Uri(&u);
      a->put_Handled(TRUE);
      std::wstring url = Take(u);
      Post([ow, url] { HideExtension(); Window* w = FindWindowOf(ow); if (w && UrlScheme(url) != L"feather") NewTab(w, url, true, -1, w->active); });
    }).Get(), &k);
    pop.web->add_WindowCloseRequested(Cb<ICoreWebView2WindowCloseRequestedEventHandler>([h](ICoreWebView2*, IUnknown*) { Post([h] { if (pop.hwnd == h) HideExtension(); }); }).Get(), &k);
    // The pop-up stays inside its own extension.
    std::wstring origin = url.substr(0, url.find(L'/', 19) + 1);
    pop.web->add_NavigationStarting(Cb<ICoreWebView2NavigationStartingEventHandler>([origin, ow](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* a) {
      LPWSTR u = nullptr;
      a->get_Uri(&u);
      std::wstring to = Take(u);
      if (Starts(to, origin)) return;
      a->put_Cancel(TRUE);
      if (Starts(to, L"http")) Post([ow, to] { HideExtension(); if (Window* w = FindWindowOf(ow)) NewTab(w, to, true, -1, w->active); });
    }).Get(), &k);
    c->add_AcceleratorKeyPressed(Cb<ICoreWebView2AcceleratorKeyPressedEventHandler>([h](ICoreWebView2Controller*, ICoreWebView2AcceleratorKeyPressedEventArgs* a) {
      UINT vk = 0;
      COREWEBVIEW2_KEY_EVENT_KIND kind;
      a->get_VirtualKey(&vk);
      a->get_KeyEventKind(&kind);
      if (vk == VK_ESCAPE && kind == COREWEBVIEW2_KEY_EVENT_KIND_KEY_DOWN) { a->put_Handled(TRUE); Post([h] { if (pop.hwnd == h) HideExtension(); }); }
    }).Get(), &k);
    pop.web->AddScriptToExecuteOnDocumentCreated(script.c_str(), Cb<ICoreWebView2AddScriptToExecuteOnDocumentCreatedCompletedHandler>([h, url](HRESULT, LPCWSTR) {
      if (pop.hwnd != h) return;
      pop.web->Navigate(url.c_str());
      pop.ctrl->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
    }).Get());
  }).Get());
}
