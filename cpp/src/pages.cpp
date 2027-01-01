// The browser's own pages (feather://settings and so on) and the orders they send back.
#include "app.h"

#include <commdlg.h>
#include <shellapi.h>
#include <shlobj.h>
#include <algorithm>

// People see feather://settings. The engine is given https://feather.internal/settings instead: an ordinary
// secure address, which every engine version handles the same way. ".internal" is reserved for private use,
// and the app answers these requests itself, so nothing is looked up or sent.
static const std::wstring kOwn = L"https://feather.internal/";
bool IsOwnPage(const std::wstring& url) { return Starts(url, L"feather://"); }
std::wstring ToEngine(const std::wstring& u) { return IsOwnPage(u) ? kOwn + u.substr(10) : u; }
std::wstring FromEngine(const std::wstring& u) {
  if (!Starts(u, kOwn)) return u;
  std::wstring r = L"feather://" + u.substr(kOwn.size());
  while (r.size() > 10 && r.back() == L'/') r.pop_back();
  return r;
}

// A website's icon is at /icon/<host>, an extension's at /extension/<id>.
static std::string IconOf(Profile* p, const std::wstring& what, const std::wstring& of) {
  std::string png;
  if (what == L"icon") ReadAll(IconFile(p->dir, of), png);
  else if (ExtInfo* e = p->Ext(of); e && !e->icon.empty()) ReadAll(Join(e->dir, Replace(e->icon, L"/", L"\\")), png);
  return png;
}

std::string PageFor(Profile* p, const std::wstring& url, std::wstring& type) {
  std::wstring h = UrlHost(url);
  if (h == L"icon" || h == L"extension") {
    type = L"image/png";
    return p ? IconOf(p, h, url.substr(std::min(url.size(), 11 + h.size()))) : "";
  }
  type = L"text/html; charset=utf-8";
  for (auto k : {L"settings", L"profiles", L"memory", L"extensions", L"import", L"passwords", L"bookmarks", L"history", L"clear", L"help"})
    if (h == k) return Asset(L"PAGES");  // one file holds all of them
  type = L"text/plain";
  return "";
}

void OpenOwn(Window* w, const std::wstring& name) {
  std::wstring url = L"feather://" + name;
  if (w->incognito) {  // the browser's own pages belong to the ordinary window
    Window* o = nullptr;
    for (auto& x : g.windows) if (!x->incognito && !x->popup && x->profile == w->profile) o = x.get();
    w = o ? o : NewWindow(w->profile, false);
    SetForegroundWindow(w->hwnd);
  }
  for (auto& t : w->tabs) if (Starts(t->url, url)) { Activate(w, t.get()); return; }
  if (w->active && w->active->state == TabState::Empty) Go(w->active, url, false);
  else NewTab(w, url, true);
}

// ---------------------------------------------------------------- orders from our pages

static void Reply(int tab, const Json& j) {
  Tab* t = TabById(tab);
  if (t && t->web && IsOwnPage(t->url)) t->web->PostWebMessageAsJson(j.Dump().c_str());
}
static Json Msg(const wchar_t* c) { Json j = Json::Obj(); j.Set(L"c", c); return j; }
static void Say(int tab, const std::wstring& text, bool bad) { Json j = Msg(L"say"); j.Set(L"t", text); j.Set(L"bad", bad); Reply(tab, j); }
static void AllWindows() { for (auto& w : g.windows) { w->Layout(); w->Redraw(true); } }

static void SendSettings(int tab) {
  Json j = Msg(L"settings");
  j.Set(L"v", g.set.ToJson());
  j.Set(L"version", APP_VERSION);
  j.Set(L"engine", g.engineVersion);
  Reply(tab, j);
}
static void SendProfiles(int tab, Profile* me) {
  Json j = Msg(L"profiles"), a = Json::Arr();
  for (auto& p : g.profiles) {
    Json k = Json::Obj();
    k.Set(L"id", p->id);
    k.Set(L"name", p->name);
    k.Set(L"current", p.get() == me);
    a.Push(k);
  }
  j.Set(L"v", a);
  Reply(tab, j);
}
static void SendExts(int tab, Profile* p) {
  Json j = Msg(L"exts"), a = Json::Arr();
  for (auto& e : p->exts) {
    Json k = Json::Obj();
    k.Set(L"id", e.id);
    k.Set(L"name", e.name);
    k.Set(L"version", e.version);
    k.Set(L"description", e.description);
    k.Set(L"enabled", e.enabled);
    k.Set(L"pinned", e.pinned);
    k.Set(L"options", !e.options.empty());
    a.Push(k);
  }
  j.Set(L"v", a);
  Reply(tab, j);
}
void ShowExts(Profile* p) {
  for (auto& w : g.windows) if (w->profile == p) for (auto& t : w->tabs) if (t->own && t->url == L"feather://extensions") SendExts(t->id, p);
}
static void SendMemory(int tab) {
  Json j = Msg(L"memory"), a = Json::Arr(), c = Json::Obj();
  int n = 0;
  g.memoryMb = MeasureMb();
  size_t mb = ChromeMb(&n);
  c.Set(L"n", n);
  c.Set(L"mb", mb);
  j.Set(L"mb", g.memoryMb);
  j.Set(L"chrome", c);
  static const wchar_t* st[] = {L"Empty", L"Loading", L"Live", L"Asleep", L"Freed"};
  for (auto& w : g.windows) for (auto& t : w->tabs) {
    if (w->incognito) continue;  // not listed in an ordinary window
    Json k = Json::Obj();
    k.Set(L"title", t->title.empty() ? PrettyUrl(t->url) : t->title);
    k.Set(L"host", UrlHost(t->url));
    k.Set(L"state", st[(int)t->state]);
    k.Set(L"front", w->active == t.get());
    k.Set(L"audible", t->audible);
    k.Set(L"dirty", t->checked && t->dirty);
    a.Push(k);
  }
  j.Set(L"tabs", a);
  Reply(tab, j);
}
static void SendHistory(int tab, Profile* p, const std::wstring& q, int from) {
  Json j = Msg(L"history"), a = Json::Arr();
  std::vector<const Visit*> v;
  if (q.empty()) for (auto& x : p->history.All()) v.push_back(&x);
  else v = p->history.Search(q, 2000);
  std::sort(v.begin(), v.end(), [](auto* a, auto* b) { return a->last > b->last; });
  const int page = 150;
  for (int i = from; i < (int)v.size() && i < from + page; ++i) {
    Json k = Json::Obj();
    k.Set(L"url", v[i]->url);
    k.Set(L"title", v[i]->title);
    k.Set(L"host", UrlHost(v[i]->url));
    k.Set(L"t", v[i]->last);
    a.Push(k);
  }
  j.Set(L"q", q);
  j.Set(L"from", from);
  j.Set(L"more", (int)v.size() > from + page);
  j.Set(L"v", a);
  Reply(tab, j);
}
static void SendBookmarks(int tab, Profile* p) { Json j = Msg(L"bm"); j.Set(L"v", p->bookmarks.ToJson()); Reply(tab, j); }

static void Clear(int tab, Profile* p, const Json& m) {
  int since = m[L"since"].Int(3600), kinds = 0;
  double from = since ? Now() - since : 0;
  for (auto& k : m[L"kinds"].a) {
    std::wstring s = k.Str();
    if (s == L"history") {
      p->history.Clear(from);
      g.closed.erase(std::remove_if(g.closed.begin(), g.closed.end(), [&](const ClosedTab& c) { return c.profile == p->id; }), g.closed.end());
      ForgetLast(p);
      kinds |= COREWEBVIEW2_BROWSING_DATA_KINDS_BROWSING_HISTORY | COREWEBVIEW2_BROWSING_DATA_KINDS_DOWNLOAD_HISTORY;
      if (!since) { RemoveTree(Join(p->dir, L"Icons")); for (auto& i : p->icons) if (i.second) DeleteObject(i.second); p->icons.clear(); }
    }
    if (s == L"cookies") { kinds |= COREWEBVIEW2_BROWSING_DATA_KINDS_ALL_SITE; ForgetCookies(p); }
    if (s == L"cache") kinds |= COREWEBVIEW2_BROWSING_DATA_KINDS_DISK_CACHE;
    if (s == L"passwords") ClearLogins(p, from);
    if (s == L"passwords") kinds |= COREWEBVIEW2_BROWSING_DATA_KINDS_PASSWORD_AUTOSAVE;
    if (s == L"autofill") kinds |= COREWEBVIEW2_BROWSING_DATA_KINDS_GENERAL_AUTOFILL;
  }
  if (!kinds) { Reply(tab, Msg(L"cleared")); return; }
  WithProfile(p, [=](ICoreWebView2Profile* e) {
    auto done = Cb<ICoreWebView2ClearBrowsingDataCompletedHandler>([tab](HRESULT) { Reply(tab, Msg(L"cleared")); });
    ComPtr<ICoreWebView2Profile2> p2;
    HRESULT hr = E_FAIL;
    if (e && SUCCEEDED(e->QueryInterface(IID_PPV_ARGS(&p2))))
      hr = since ? p2->ClearBrowsingDataInTimeRange((COREWEBVIEW2_BROWSING_DATA_KINDS)kinds, from, Now() + 60, done.Get())
                 : p2->ClearBrowsingData((COREWEBVIEW2_BROWSING_DATA_KINDS)kinds, done.Get());
    if (FAILED(hr)) Reply(tab, Msg(L"cleared"));
  });
  AllWindows();
}

static std::wstring PickFile(HWND w, const wchar_t* filter, const wchar_t* title) {
  wchar_t f[2048] = {};
  OPENFILENAMEW o = {};
  o.lStructSize = sizeof o;
  o.hwndOwner = w;
  o.lpstrFile = f;
  o.nMaxFile = 2048;
  o.lpstrFilter = filter;
  o.lpstrTitle = title;
  o.Flags = OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR | OFN_DONTADDTORECENT;
  return GetOpenFileNameW(&o) ? f : L"";
}
static std::wstring exported;  // Chrome's file of passwords, so that the page can offer to delete it
static void SendLogins(int tab, Profile* p) {
  Json j = Msg(L"logins"), a = Json::Arr();
  for (auto& l : Logins(p)) { Json k = Json::Obj(); k.Set(L"origin", l.origin); k.Set(L"user", l.user); a.Push(k); }
  j.Set(L"v", a);
  Reply(tab, j);
}

void ChangeSettings(Json v) {
  const int theme = g.set.theme, track = g.set.tracking;
  const bool ads = g.set.adblock;
  const auto allowed = g.set.adsAllowed;
  if (Json* h = v.Find(L"home")) if (!Trim(h->s).empty()) { std::wstring u = FixUrl(h->s); if (!u.empty()) h->s = u; }
  g.set.FromJson(v);
  g.set.Save();
  if (theme != g.set.theme || track != g.set.tracking) ApplyProfileSettings();
  if (ads != g.set.adblock || allowed != g.set.adsAllowed) SyncAdblock();
  for (auto& x : g.windows) {
    x->Colors();
    for (auto& k : x->tabs) {
      ComPtr<ICoreWebView2Settings> s;
      ComPtr<ICoreWebView2Settings4> s4;
      if (k->web && SUCCEEDED(k->web->get_Settings(&s)) && SUCCEEDED(s.As(&s4))) s4->put_IsPasswordAutosaveEnabled(g.set.passwords && !x->incognito);
    }
  }
  AllWindows();
}

static std::wstring PickFolder(HWND w) {
  ComPtr<IFileOpenDialog> d;
  if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&d)))) return L"";
  d->SetOptions(FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
  d->SetTitle(L"Pick the folder that has the extension's manifest.json");
  ComPtr<IShellItem> i;
  LPWSTR s = nullptr;
  if (FAILED(d->Show(w)) || FAILED(d->GetResult(&i)) || FAILED(i->GetDisplayName(SIGDN_FILESYSPATH, &s))) return L"";
  return Take(s);
}

void PageMessage(Tab* t, const Json& m) {
  if (!IsOwnPage(t->url)) return;
  const std::wstring c = m[L"c"].Str();
  const int id = t->id;
  Window* w = t->win;
  Profile* p = w->profile;
  const std::wstring pid = p->id;
  auto after = [id, pid](std::wstring err, std::wstring name) {
    if (Profile* p = FindProfile(pid)) SendExts(id, p);
    Say(id, err.empty() ? name + L" was added." : err, !err.empty());
  };
  if (c == L"settings.get") SendSettings(id);
  else if (c == L"settings.set") ChangeSettings(m[L"v"]);
  else if (c == L"default") ShellExecuteW(w->hwnd, L"open", L"ms-settings:defaultapps", nullptr, nullptr, SW_SHOWNORMAL);
  else if (c == L"open") {
    std::wstring u = m[L"url"].Str(), s = UrlScheme(u);
    if (s == L"http" || s == L"https" || s == L"file") NewTab(w, u, !m[L"bg"].Truth(), -1, t);
  }
  else if (c == L"profiles.get") SendProfiles(id, p);
  else if (c == L"profiles.add") {
    std::wstring n = Trim(m[L"name"].Str()).substr(0, 40);
    if (n.empty() || g.profiles.size() >= 30) return;
    int k = 1;
    while (FindProfile(Fmt(L"Profile%d", k)) || IsDir(Join(Join(g.dataDir, L"Profiles"), Fmt(L"Profile%d", k)))) ++k;
    Profile* q = AddProfile(Fmt(L"Profile%d", k), n, (int)g.profiles.size());
    SaveProfiles();
    SendProfiles(id, p);
    NewTab(NewWindow(q, false), L"", true);
  }
  else if (c == L"profiles.rename") { Profile* q = FindProfile(m[L"id"].Str()); std::wstring n = Trim(m[L"name"].Str()).substr(0, 40); if (q && !n.empty()) { q->name = n; SaveProfiles(); AllWindows(); } SendProfiles(id, p); }
  else if (c == L"profiles.open") {
    if (Profile* q = FindProfile(m[L"id"].Str())) {
      for (auto& x : g.windows) if (x->profile == q && !x->incognito && !x->popup) { SetForegroundWindow(x->hwnd); return; }
      NewTab(NewWindow(q, false), L"", true);
    }
  }
  else if (c == L"profiles.remove") {
    Profile* q = FindProfile(m[L"id"].Str());
    if (!q || q == p || g.profiles.size() < 2) return;
    std::vector<HWND> hs;
    for (auto& x : g.windows) if (x->profile == q) hs.push_back(x->hwnd);
    for (HWND h : hs) DestroyWindow(h);
    std::wstring gone = Join(Join(Join(g.dataDir, L"Engine"), L"EBWebView"), L"WV2Profile_" + Lower(q->id));
    WithProfile(q, [gone](ICoreWebView2Profile* e) {  // the engine deletes its own folder for the profile
      ComPtr<ICoreWebView2Profile8> p8;
      if (!e || FAILED(e->QueryInterface(IID_PPV_ARGS(&p8))) || FAILED(p8->Delete())) RemoveTree(gone);
    });
    RemoveTree(q->dir);
    g.closed.erase(std::remove_if(g.closed.begin(), g.closed.end(), [&](const ClosedTab& k) { return k.profile == q->id; }), g.closed.end());
    ForgetLast(q);
    for (size_t i = 0; i < g.profiles.size(); ++i) if (g.profiles[i].get() == q) { g.profiles.erase(g.profiles.begin() + i); break; }
    SaveProfiles();
    SendProfiles(id, p);
  }
  else if (c == L"memory.get") SendMemory(id);
  else if (c == L"memory.free") { for (auto& x : g.windows) for (auto& k : x->tabs) if (k->web && k.get() != x->active) FreeTab(k.get()); }
  else if (c == L"history.get") SendHistory(id, p, m[L"q"].Str(), std::max(0, m[L"from"].Int()));
  else if (c == L"history.remove") p->history.Remove(m[L"url"].Str());
  else if (c == L"clear") Clear(id, p, m);
  else if (c == L"bm.get") SendBookmarks(id, p);
  else if (c == L"bm.remove") { if (m[L"id"].Int() > 2) { p->bookmarks.Remove(m[L"id"].Int()); p->bookmarks.Save(); } SendBookmarks(id, p); AllWindows(); }
  else if (c == L"bm.folder") {
    if (Bookmark* to = p->bookmarks.Find(m[L"to"].Int()); to && to->folder) { Bookmark f; f.folder = true; f.id = p->bookmarks.NewId(); f.title = m[L"title"].Str(); to->kids.push_back(f); p->bookmarks.Save(); }
    SendBookmarks(id, p);
    AllWindows();
  }
  else if (c == L"bm.edit") {
    const int bid = m[L"id"].Int(), to = m[L"to"].Int();
    Bookmark* b = bid > 2 ? p->bookmarks.Find(bid) : nullptr;
    if (b) {
      b->title = Trim(m[L"title"].Str());
      std::wstring u = FixUrl(m[L"url"].Str());
      if (!b->folder && !u.empty()) b->url = u;
      bool inside = false;  // a folder can't go into itself
      std::function<void(const Bookmark&)> walk = [&](const Bookmark& k) { inside = inside || k.id == to; for (auto& x : k.kids) walk(x); };
      walk(*b);
      Bookmark* dest = p->bookmarks.Find(to);
      bool there = false;
      if (dest) for (auto& k : dest->kids) there = there || k.id == bid;
      if (dest && dest->folder && !inside && !there) { Bookmark mv; p->bookmarks.Remove(bid, &mv); p->bookmarks.Find(to)->kids.push_back(std::move(mv)); }
      p->bookmarks.Save();
    }
    SendBookmarks(id, p);
    AllWindows();
  }
  else if (c == L"ext.get") SendExts(id, p);
  else if (c == L"ext.enable") { EnableExtension(p, m[L"id"].Str(), m[L"on"].Truth()); SendExts(id, p); }
  else if (c == L"ext.pin") { if (ExtInfo* e = p->Ext(m[L"id"].Str())) { e->pinned = m[L"on"].Truth(); p->SaveExts(); AllWindows(); } }
  else if (c == L"ext.remove") { RemoveExtension(p, m[L"id"].Str()); SendExts(id, p); }
  else if (c == L"ext.options") { if (ExtInfo* e = p->Ext(m[L"id"].Str())) NewTab(w, L"chrome-extension://" + e->id + L"/" + e->options, true, -1, t); }
  else if (c == L"ext.folder") { std::wstring d = PickFolder(w->hwnd); if (!d.empty() && FindProfile(pid)) { Say(id, L"Adding\x2026", false); InstallFolder(p, d, false, after); } }
  else if (c == L"ext.file") {
    std::wstring f = PickFile(w->hwnd, L"Chrome extensions (*.crx)\0*.crx\0", nullptr);
    std::string data;
    if (!f.empty() && FindProfile(pid)) {
      if (ReadAll(f, data)) { Say(id, L"Adding\x2026", false); InstallCrx(p, data, "", false, after); }
      else Say(id, L"That file can't be read.", true);
    }
  }
  else if (c == L"ext.update") UpdateExtensions(p, [id, pid](int n, std::wstring err) {
      if (Profile* p = FindProfile(pid)) SendExts(id, p);
      Say(id, !err.empty() ? err : n ? Fmt(L"%d updated.", n) : L"Everything is up to date.", !err.empty());
    });
  else if (c == L"pw.get") SendLogins(id, p);
  else if (c == L"pw.remove") { RemoveLogin(p, m[L"origin"].Str(), m[L"user"].Str()); SendLogins(id, p); AllWindows(); }
  else if (c == L"pw.file") {
    std::wstring f = PickFile(w->hwnd, L"Passwords from Chrome (*.csv)\0*.csv\0", L"Pick the file that Chrome saved your passwords to");
    if (f.empty() || !FindProfile(pid)) return;
    Json j = Msg(L"pw.done");
    const int n = ImportPasswords(p, f);
    j.Set(L"n", n);
    exported = n < 0 ? L"" : f;
    Reply(id, j);
    SendLogins(id, p);
    AllWindows();
  }
  else if (c == L"pw.delete") {
    Json j = Msg(L"pw.deleted");
    j.Set(L"ok", !exported.empty() && DeleteFileW(exported.c_str()));
    exported.clear();
    Reply(id, j);
  }
  else if (c == L"import.scan") { Background([id] { Json v = ScanChrome(); Post([id, v] { Json j = Msg(L"chrome"); j.Set(L"v", v); Reply(id, j); }); }); }
  else if (c == L"import.run") ImportChrome(p, m, [id](std::wstring name, int at, int of) { Json j = Msg(L"importing"); j.Set(L"name", name); j.Set(L"at", at); j.Set(L"of", of); Reply(id, j); }, [id](Json r) { Json j = Msg(L"imported"); j.Set(L"v", r); Reply(id, j); });
}
