// Brings bookmarks, history, settings, open tabs and extensions over from Google Chrome. Only reads Chrome's files, never changes them.
#include "app.h"

#include <algorithm>
#include <cmath>

static std::wstring ChromeDir() { return !g.chromeDir.empty() ? g.chromeDir : Join(LocalAppData(), L"Google\\Chrome\\User Data"); }

static bool PlainName(const std::wstring& s) { return !s.empty() && s.find_first_of(L"\\/:") == std::wstring::npos && s.find(L"..") == std::wstring::npos; }

struct Found { std::wstring id, dir; ExtInfo info; std::wstring problem; bool enabled = true; };

static std::vector<Found> FindExtensions(const std::wstring& prof) {
  std::vector<Found> r;
  Json sec, pref;
  LoadJson(Join(prof, L"Secure Preferences"), sec);
  LoadJson(Join(prof, L"Preferences"), pref);
  auto state = [&](const std::wstring& id) -> const Json& {
    const Json& a = sec[L"extensions"][L"settings"][id.c_str()];
    return a.IsObject() ? a : pref[L"extensions"][L"settings"][id.c_str()];
  };
  auto on = [](const Json& s) {
    const Json& why = s[L"disable_reasons"];
    if (why.IsArray()) return why.a.empty();
    return why.Int() == 0 && s[L"state"].Int(1) != 0;
  };
  std::wstring root = Join(prof, L"Extensions");
  for (auto& id : ListDir(root, true)) {
    if (id.size() != 32) continue;
    const Json& s = state(id);
    int loc = s[L"location"].Int(1);
    if (loc == 5 || loc == 10) continue;  // parts of Chrome itself
    auto vers = ListDir(Join(root, id), true);
    if (vers.empty()) continue;
    // The newest version folder ("1.10.0_0" is newer than "1.9.0_0").
    std::sort(vers.begin(), vers.end(), [](const std::wstring& a, const std::wstring& b) {
      const wchar_t *p = a.c_str(), *q = b.c_str();
      while (*p && *q) {
        wchar_t *e, *f;
        unsigned long x = wcstoul(p, &e, 10), y = wcstoul(q, &f, 10);
        if (x != y) return x < y;
        if (e == p || f == q) return wcscmp(p, q) < 0;
        p = *e ? e + 1 : e;
        q = *f ? f + 1 : f;
      }
      return *q != 0;
    });
    Found f;
    f.id = id;
    f.dir = Join(Join(root, id), vers.back());
    if (!ReadManifest(f.dir, f.info, f.problem) && f.info.name.empty()) continue;
    f.enabled = on(s);
    r.push_back(std::move(f));
  }
  // Ones loaded by hand from a folder ("Load unpacked").
  for (const Json* src : {&sec, &pref})
    for (auto& kv : (*src)[L"extensions"][L"settings"].o) {
      if (kv.second[L"location"].Int() != 4) continue;
      std::wstring d = kv.second[L"path"].Str();
      if (d.size() < 3 || d[1] != L':' || !Exists(Join(d, L"manifest.json"))) continue;
      bool dup = false;
      for (auto& f : r) dup = dup || f.id == kv.first;
      Found f;
      f.id = kv.first;
      f.dir = d;
      if (dup || (!ReadManifest(d, f.info, f.problem) && f.info.name.empty())) continue;
      f.enabled = on(kv.second);
      r.push_back(std::move(f));
    }
  std::sort(r.begin(), r.end(), [](const Found& a, const Found& b) { return Lower(a.info.name) < Lower(b.info.name); });
  return r;
}

// ---------------------------------------------------------------- settings

// Chrome keeps some settings in one file and some in the other.
struct Prefs {
  Json sec, pref;
  explicit Prefs(const std::wstring& prof) { LoadJson(Join(prof, L"Secure Preferences"), sec); LoadJson(Join(prof, L"Preferences"), pref); }
  const Json& At(std::initializer_list<const wchar_t*> path) const {
    const Json* r = nullptr;
    for (const Json* j : {&sec, &pref}) {
      for (auto k : path) j = &(*j)[k];
      if (j->type != Json::Null) return *j;
      r = j;
    }
    return *r;
  }
};

static std::wstring Count(size_t n, const wchar_t* what) { return Fmt(L"%d %s%s", (int)n, what, n == 1 ? L"" : L"s"); }

static std::wstring SearchUrl(std::wstring u) {
  u = Replace(Replace(u, L"{google:baseURL}", L"https://www.google.com/"), L"{searchTerms}", L"%s");
  for (size_t i; (i = u.find(L'{')) != std::wstring::npos;) {  // Chrome's own extras, such as {google:RLZ}
    size_t e = u.find(L'}', i);
    if (e == std::wstring::npos) return L"";
    u.erase(i, e - i + 1);
  }
  if (Starts(u, L"https://www.google.com/search?")) return L"https://www.google.com/search?q=%s";
  return Starts(u, L"http") && u.find(L"%s") != std::wstring::npos ? u : L"";
}

// "https://meet.example.com:443,*" -> "https://meet.example.com"; "" for a pattern that covers more than one site
static std::wstring SiteOf(const std::wstring& pattern) {
  std::wstring s = pattern.substr(0, pattern.find(L','));
  if (!Starts(s, L"http") || s.find(L'*') != std::wstring::npos) return L"";
  if (Starts(s, L"https:") && Ends(s, L":443")) s.resize(s.size() - 4);
  if (Starts(s, L"http:") && Ends(s, L":80")) s.resize(s.size() - 3);
  return s;
}

// What of Chrome's settings has a counterpart here: "set" for Feather's own, the rest for the engine, and "say" for the person.
static Json FindSettings(const std::wstring& prof) {
  Prefs p(prof);
  Json out = Json::Obj(), set = Json::Obj(), say = Json::Arr();
  auto flag = [&](const Json& v, const wchar_t* k) { if (v.type == Json::Bool) set.Set(k, v.b); };
  const Json& start = p.At({L"session", L"restore_on_startup"});
  if (start.type == Json::Number) {
    set.Set(L"reopen", start.Int() == 1);
    Json pages = Json::Arr();
    if (start.Int() == 4) for (auto& u : p.At({L"session", L"startup_urls"}).a) if (Starts(u.Str(), L"http")) pages.Push(u);
    say.Push(start.Int() == 1 ? L"last time\x2019s tabs at the start" : pages.a.empty() ? L"a new tab at the start" : Count(pages.a.size(), L"page") + L" opened at the start");
    set.Set(L"startPages", pages);
  }
  const std::wstring home = p.At({L"homepage"}).Str();
  const bool ntp = p.At({L"homepage_is_newtabpage"}).Truth(true);
  if (!ntp && Starts(home, L"http")) { set.Set(L"home", home); say.Push(L"home page"); }
  flag(p.At({L"browser", L"show_home_button"}), L"homeButton");
  flag(p.At({L"bookmark_bar", L"show_on_all_tabs"}), L"bookmarksBar");
  flag(p.At({L"search", L"suggest_enabled"}), L"suggest");
  flag(p.At({L"credentials_enable_service"}), L"passwords");
  const Json& se = p.At({L"default_search_provider_data", L"template_url_data"});
  const std::wstring su = SearchUrl(se[L"url"].Str());
  if (!su.empty()) { set.Set(L"search", su); set.Set(L"searchName", se[L"short_name"].Str(L"Search")); say.Push(L"search with " + se[L"short_name"].Str(L"your engine")); }
  const Json& t2 = p.At({L"browser", L"theme", L"color_scheme2"});
  const Json& theme = t2.type == Json::Number ? t2 : p.At({L"browser", L"theme", L"color_scheme"});
  if (theme.type == Json::Number && theme.Int() >= 0 && theme.Int() <= 2) { set.Set(L"theme", theme.Int()); say.Push(theme.Int() == 0 ? L"theme like Windows" : theme.Int() == 1 ? L"light theme" : L"dark theme"); }
  Json awake = Json::Arr();
  for (auto& kv : p.At({L"performance_tuning", L"tab_discarding", L"exceptions_with_time"}).o) {
    std::wstring h = Replace(kv.first, L"[*.]", L"");
    if (h.find(L"://") != std::wstring::npos) h = UrlHost(h);
    h = h.substr(0, h.find_first_of(L"/:*"));
    if (!h.empty()) awake.Push(h);
  }
  if (!awake.a.empty()) { set.Set(L"neverSleep", awake); say.Push(L"sites that stay awake"); }

  const std::wstring dl = p.At({L"download", L"default_directory"}).Str();
  if (IsDir(dl)) { out.Set(L"downloads", dl); say.Push(L"download folder"); }

  Json zooms = Json::Obj();
  for (auto& part : p.At({L"partition", L"per_host_zoom_levels"}).o)
    for (auto& kv : part.second.o) {
      double z = std::pow(1.2, kv.second.type == Json::Number ? kv.second.Num() : kv.second[L"zoom_level"].Num());
      if (!kv.first.empty() && z >= .25 && z <= 5 && std::fabs(z - 1) > .005) zooms.Set(Lower(kv.first), std::round(z * 100) / 100);
    }
  if (!zooms.o.empty()) { say.Push(L"zoom on " + Count(zooms.o.size(), L"site")); out.Set(L"zooms", zooms); }

  static const struct { const wchar_t* name; COREWEBVIEW2_PERMISSION_KIND kind; } kinds[] = {
      {L"notifications", COREWEBVIEW2_PERMISSION_KIND_NOTIFICATIONS}, {L"geolocation", COREWEBVIEW2_PERMISSION_KIND_GEOLOCATION},
      {L"media_stream_camera", COREWEBVIEW2_PERMISSION_KIND_CAMERA}, {L"media_stream_mic", COREWEBVIEW2_PERMISSION_KIND_MICROPHONE},
      {L"clipboard", COREWEBVIEW2_PERMISSION_KIND_CLIPBOARD_READ}, {L"automatic_downloads", COREWEBVIEW2_PERMISSION_KIND_MULTIPLE_AUTOMATIC_DOWNLOADS},
      {L"local_fonts", COREWEBVIEW2_PERMISSION_KIND_LOCAL_FONTS}, {L"midi_sysex", COREWEBVIEW2_PERMISSION_KIND_MIDI_SYSTEM_EXCLUSIVE_MESSAGES},
      {L"window_placement", COREWEBVIEW2_PERMISSION_KIND_WINDOW_MANAGEMENT}};
  Json perms = Json::Arr();
  for (auto& k : kinds)
    for (auto& kv : p.At({L"profile", L"content_settings", L"exceptions", k.name}).o) {
      const int v = kv.second[L"setting"].Int();
      const std::wstring site = SiteOf(kv.first);
      if ((v != 1 && v != 2) || site.empty()) continue;
      Json j = Json::Arr();
      j.Push((int)k.kind); j.Push(site); j.Push(v == 1);
      perms.Push(j);
    }
  if (!perms.a.empty()) say.Push(Count(perms.a.size(), L"site permission"));
  out.Set(L"permissions", perms);
  out.Set(L"set", set);
  out.Set(L"say", say);
  return out;
}

static void ApplySettings(Profile* p, const Json& f) {
  Json set = f[L"set"];
  if (Json* a = set.Find(L"neverSleep"))  // added to the ones already here
    for (auto& h : g.set.neverSleep) if (std::none_of(a->a.begin(), a->a.end(), [&](const Json& x) { return x.s == h; })) a->Push(h);
  ChangeSettings(set);
  for (auto& kv : f[L"zooms"].o) if (!p->zooms.Find(kv.first)) p->zooms.Set(kv.first, kv.second);
  SaveJson(Join(p->dir, L"zoom.json"), p->zooms);
  const Json perms = f[L"permissions"];
  const std::wstring dl = f[L"downloads"].Str();
  WithProfile(p, [perms, dl](ICoreWebView2Profile* e) {
    ComPtr<ICoreWebView2Profile4> p4;
    if (!e) return;
    if (!dl.empty()) e->put_DefaultDownloadFolderPath(dl.c_str());
    if (FAILED(e->QueryInterface(IID_PPV_ARGS(&p4)))) return;
    for (auto& j : perms.a)
      p4->SetPermissionState((COREWEBVIEW2_PERMISSION_KIND)j.a[0].Int(), j.a[1].s.c_str(), j.a[2].b ? COREWEBVIEW2_PERMISSION_STATE_ALLOW : COREWEBVIEW2_PERMISSION_STATE_DENY,
                             Cb<ICoreWebView2SetPermissionStateCompletedHandler>([](HRESULT) {}).Get());
  });
}

// ---------------------------------------------------------------- open tabs

// Chrome writes its open tabs as a list of changes: a size, a kind and its data. Playing them back gives the tabs.
static std::vector<NavEntry> ReadTabs(const std::wstring& prof, bool* busy = nullptr) {
  std::wstring dir = Join(prof, L"Sessions");
  auto files = ListDir(dir, false);
  files.erase(std::remove_if(files.begin(), files.end(), [](const std::wstring& f) { return !Starts(f, L"Session_"); }), files.end());
  std::sort(files.rbegin(), files.rend());  // the name holds the time
  for (auto& f : files) {
    std::string d;
    if (!ReadAll(Join(dir, f), d)) {  // Chrome lets nobody else read it while it runs, and the older ones aren't what's open now
      if (busy) *busy = true;
      return {};
    }
    if (d.size() < 8 || d.compare(0, 4, "SNSS")) continue;
    auto num = [&](size_t at) { int v = 0; if (at + 4 <= d.size()) memcpy(&v, &d[at], 4); return v; };
    if (num(4) != 1 && num(4) != 3) continue;  // the other versions are encrypted
    struct T { std::map<int, NavEntry> pages; int at = -1, window = 0, order = 0; };
    std::map<int, T> tabs;
    std::map<int, bool> gone;
    for (size_t i = 8; i + 3 <= d.size();) {
      const size_t n = (BYTE)d[i] | (BYTE)d[i + 1] << 8, b = i + 3, e = i + 2 + n;
      const int kind = (BYTE)d[i + 2];
      if (!n || e > d.size()) break;
      i = e;
      if (e - b < 8) continue;
      const int x = num(b), y = num(b + 4);
      if (kind == 0) tabs[y].window = x;        // which window a tab is in
      else if (kind == 2) tabs[x].order = y;    // and where
      else if (kind == 7) tabs[x].at = y;       // which of its pages is showing
      else if (kind == 16) tabs.erase(x);
      else if (kind == 17) gone[x] = true;
      else if (kind == 6) {                     // a page a tab went to
        const int tab = y, index = num(b + 8), len = num(b + 12);
        size_t q = b + 16;
        if (len < 0 || q + len > e) continue;
        NavEntry v;
        v.url = Wide(d.substr(q, len));
        q += (len + 3) & ~3;
        const int chars = num(q);
        if (q + 4 <= e && chars > 0 && q + 4 + (size_t)chars * 2 <= e) { v.title.resize(chars); memcpy(&v.title[0], &d[q + 4], (size_t)chars * 2); }
        tabs[tab].pages[index] = v;
      }
    }
    std::vector<const T*> l;
    for (auto& t : tabs) if (!t.second.pages.empty() && !gone.count(t.second.window)) l.push_back(&t.second);
    std::stable_sort(l.begin(), l.end(), [](const T* a, const T* b) { return a->window != b->window ? a->window < b->window : a->order < b->order; });
    std::vector<NavEntry> r;
    for (auto* t : l) {
      auto k = t->pages.find(t->at);
      const NavEntry& v = k != t->pages.end() ? k->second : t->pages.rbegin()->second;
      if (Starts(v.url, L"http") && r.size() < 200) r.push_back(v);
    }
    if (!r.empty()) return r;
  }
  return {};
}

// ---------------------------------------------------------------- what's there

static int CountUrls(const Json& n) {
  int c = n[L"type"].Str() == L"url";
  for (auto& k : n[L"children"].a) c += CountUrls(k);
  return c;
}

Json ScanChrome() {
  Json out = Json::Arr();
  std::wstring root = ChromeDir();
  Json ls;
  LoadJson(Join(root, L"Local State"), ls);
  for (auto& d : ListDir(root, true)) {
    if (d != L"Default" && !Starts(d, L"Profile ")) continue;
    std::wstring prof = Join(root, d);
    if (!Exists(Join(prof, L"Preferences"))) continue;
    Json p = Json::Obj();
    p.Set(L"dir", d);
    p.Set(L"name", ls[L"profile"][L"info_cache"][d.c_str()][L"name"].Str(d));
    Json bm;
    int n = 0;
    if (LoadJson(Join(prof, L"Bookmarks"), bm)) for (auto& kv : bm[L"roots"].o) n += CountUrls(kv.second);
    p.Set(L"bookmarks", n);
    p.Set(L"history", Exists(Join(prof, L"History")));
    p.Set(L"settings", FindSettings(prof)[L"say"]);
    bool busy = false;
    const int tabs = (int)ReadTabs(prof, &busy).size();
    p.Set(L"tabs", busy ? -1 : tabs);
    Json ex = Json::Arr();
    for (auto& f : FindExtensions(prof)) {
      Json e = Json::Obj();
      e.Set(L"id", f.id);
      e.Set(L"name", f.info.name);
      e.Set(L"version", f.info.version);
      e.Set(L"problem", f.problem);
      e.Set(L"enabled", f.enabled);
      ex.Push(e);
    }
    p.Set(L"extensions", ex);
    out.Push(p);
  }
  return out;
}

// ---------------------------------------------------------------- history, through the SQLite that comes with Windows

struct Row { std::wstring url, title; double last; int visits, typed; };

// One row of an answer.
struct Cells {
  std::function<std::wstring(int)> text;
  std::function<long long(int)> number;
  std::function<std::string(int)> bytes;
};
static bool Query(const std::wstring& file, const char* sql, const std::function<void(const Cells&)>& row) {
  HMODULE m = LoadLibraryExW(L"winsqlite3.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
  if (!m) return false;
  typedef struct sqlite3 sqlite3;
  typedef struct sqlite3_stmt sqlite3_stmt;
#define FN(ret, name, ...) auto name = (ret(WINAPI*)(__VA_ARGS__))(void*)GetProcAddress(m, "sqlite3_" #name)
  FN(int, open_v2, const char*, sqlite3**, int, const char*);
  FN(int, prepare_v2, sqlite3*, const char*, int, sqlite3_stmt**, const char**);
  FN(int, step, sqlite3_stmt*);
  FN(const unsigned char*, column_text, sqlite3_stmt*, int);
  FN(const void*, column_blob, sqlite3_stmt*, int);
  FN(int, column_bytes, sqlite3_stmt*, int);
  FN(long long, column_int64, sqlite3_stmt*, int);
  FN(int, finalize, sqlite3_stmt*);
  FN(int, close, sqlite3*);
#undef FN
  bool ok = false;
  if (open_v2 && prepare_v2 && step && column_text && column_blob && column_bytes && column_int64 && finalize && close) {
    // Chrome keeps the file locked while it runs, so read a copy.
    wchar_t tmp[MAX_PATH + 1], f[MAX_PATH + 1];
    GetTempPathW(MAX_PATH, tmp);
    GetTempFileNameW(tmp, L"fth", 0, f);
    if (CopyFileW(file.c_str(), f, FALSE)) {
      sqlite3* db = nullptr;
      sqlite3_stmt* st = nullptr;
      if (!open_v2(Utf8(f).c_str(), &db, 2 /* read and write: it may need to finish Chrome's last change in the copy */, nullptr) &&
          !prepare_v2(db, sql, -1, &st, nullptr)) {
        const Cells c = {[&](int i) { auto* t = column_text(st, i); return t ? Wide((const char*)t) : std::wstring(); }, [&](int i) { return column_int64(st, i); },
                         [&](int i) { auto* b = (const char*)column_blob(st, i); return b ? std::string(b, column_bytes(st, i)) : std::string(); }};
        while (step(st) == 100) row(c);
        ok = true;
      }
      if (st) finalize(st);
      if (db) close(db);
    }
    DeleteFileW(f);
    DeleteFileW((std::wstring(f) + L"-journal").c_str());
  }
  FreeLibrary(m);
  return ok;
}

static bool ReadHistory(const std::wstring& file, std::vector<Row>& rows) {
  return Query(file, "SELECT url,title,last_visit_time,visit_count,typed_count FROM urls WHERE hidden=0 ORDER BY last_visit_time DESC LIMIT 20000", [&](const Cells& c) {
    Row r = {c.text(0), c.text(1), c.number(2) / 1e6 - 11644473600.0, (int)c.number(3), (int)c.number(4)};
    if (Starts(r.url, L"http")) rows.push_back(std::move(r));
  });
}

// The websites' icons, by host: for each the one whose size is nearest to the 32 dots that Feather draws from.
static void ReadIcons(const std::wstring& file, const std::wstring& dir) {
  std::map<std::wstring, std::pair<int, std::string>> best;
  std::map<std::wstring, bool> have;
  Query(file, "SELECT m.page_url,b.width,b.image_data FROM icon_mapping m JOIN favicon_bitmaps b ON b.icon_id=m.icon_id WHERE b.width>=16 ORDER BY m.id DESC LIMIT 60000", [&](const Cells& c) {
    const std::wstring url = c.text(0), host = UrlHost(url);
    if (!Starts(url, L"http") || host.empty()) return;
    auto h = have.find(host);
    if (h == have.end()) h = have.emplace(host, Exists(IconFile(dir, host))).first;  // Feather has seen it since
    const int off = std::abs((int)c.number(1) - 32);
    auto b = best.find(host);
    if (h->second || (b == best.end() ? best.size() >= 4000 : b->second.first <= off)) return;
    if (std::string png = c.bytes(2); !png.compare(0, 4, "\x89PNG")) best[host] = {off, std::move(png)};
  });
  if (!best.empty()) MakeDirs(Join(dir, L"Icons"));
  for (auto& b : best) WriteAll(IconFile(dir, b.first), b.second.second);
}

// What an extension has saved, such as its options. The engine keeps it in the same way under the same id, so it can be
// put in place before the extension is added. What's already here is never touched.
static void CopyExtensionData(const std::wstring& prof, const std::wstring& engine, const std::wstring& id) {
  for (auto kind : {L"Local Extension Settings", L"Sync Extension Settings"}) {
    std::wstring from = Join(Join(prof, kind), id), to = Join(Join(engine, kind), id);
    if (!IsDir(from) || IsDir(to) || !MakeDirs(to)) continue;
    bool ok = true;
    for (auto& f : ListDir(from, false)) if (f != L"LOCK") ok = ok && CopyFileW(Join(from, f).c_str(), Join(to, f).c_str(), TRUE);
    if (!ok) RemoveTree(to);
  }
}

void ImportChrome(Profile* p, const Json& what, std::function<void(std::wstring, int, int)> step, std::function<void(Json)> done) {
  std::wstring d = what[L"dir"].Str(), pid = p->id;
  if (!PlainName(d)) { done(Json::Obj()); return; }
  std::wstring prof = Join(ChromeDir(), d);
  std::vector<std::wstring> want;
  for (auto& e : what[L"extensions"].a) want.push_back(e.Str());
  const bool wantB = what[L"bookmarks"].Truth(), wantH = what[L"history"].Truth(), wantS = what[L"settings"].Truth(), wantT = what[L"tabs"].Truth();
  const std::wstring home = p->dir;
  std::vector<std::wstring> had;
  for (auto& e : p->exts) had.push_back(e.id);
  WithProfile(p, [=](ICoreWebView2Profile* e) {
    LPWSTR path = nullptr;
    if (e) e->get_ProfilePath(&path);
    const std::wstring engine = Take(path);  // where the engine keeps what this profile's extensions save
    Background([=] {
      auto bm = std::make_shared<Json>();
      auto rows = std::make_shared<std::vector<Row>>();
      bool gotB = wantB && LoadJson(Join(prof, L"Bookmarks"), *bm);
      bool gotH = wantH && ReadHistory(Join(prof, L"History"), *rows);
      if (wantB || wantH || wantT) ReadIcons(Join(prof, L"Favicons"), home);
      auto exts = std::make_shared<std::vector<Found>>();
      if (!want.empty()) for (auto& f : FindExtensions(prof)) if (std::find(want.begin(), want.end(), f.id) != want.end()) exts->push_back(f);
      if (!engine.empty()) for (auto& f : *exts) if (std::find(had.begin(), had.end(), f.id) == had.end()) CopyExtensionData(prof, engine, f.id);
      auto set = std::make_shared<Json>(wantS ? FindSettings(prof) : Json::Obj());
      auto tabs = std::make_shared<std::vector<NavEntry>>(wantT ? ReadTabs(prof) : std::vector<NavEntry>());
      Post([=] {
        Profile* p = FindProfile(pid);
        if (!p) return;
        std::erase_if(p->icons, [](auto& k) { return !k.second; });  // they may be there now
        auto res = std::make_shared<Json>(Json::Obj());
        if (wantB) res->Set(L"bookmarks", gotB ? p->bookmarks.ImportChrome(*bm, L"From Chrome") : -1);
        if (wantH) {
          int n = 0;
          for (auto& r : *rows) {
            const Visit* v = p->history.Get(r.url);
            if (v && v->last >= r.last) continue;  // already brought over
            p->history.AddQuiet(r.url, r.title, r.last, std::max(1, r.visits), r.typed);
            ++n;
          }
          p->history.Compact();
          res->Set(L"history", gotH ? n : -1);
        }
        if (wantS) { ApplySettings(p, *set); res->Set(L"settings", (*set)[L"say"]); }
        if (wantT) {
          Window* w = nullptr;
          for (auto& x : g.windows) if (x->profile == p && !x->incognito && !x->popup && (!w || x.get() == g.front)) w = x.get();
          if (w) for (auto& t : w->tabs) tabs->erase(std::remove_if(tabs->begin(), tabs->end(), [&](const NavEntry& e) { return e.url == t->url; }), tabs->end());
          if (w) AddResting(w, *tabs);
          res->Set(L"tabs", (int)tabs->size());
        }
        res->Set(L"extensions", Json::Arr());
        for (auto& w : g.windows) { w->Layout(); w->Redraw(true); }
        // One extension after another, so a big one doesn't hold up the rest of the browser.
        auto next = std::make_shared<std::function<void(size_t)>>();
        *next = [=](size_t i) {
          Profile* p = FindProfile(pid);
          if (!p || i >= exts->size()) { done(*res); auto keep = next; Post([keep] { *keep = nullptr; }); return; }
          const Found& f = (*exts)[i];
          std::wstring name = f.info.name, id = f.id;
          const bool on = f.enabled;
          step(name, (int)i + 1, (int)exts->size());
          InstallFolder(p, f.dir, true, [=](std::wstring err, std::wstring) {
            Json e = Json::Obj();
            e.Set(L"name", name);
            e.Set(L"error", err);
            res->Find(L"extensions")->Push(e);
            Profile* p = FindProfile(pid);
            if (p && err.empty() && !on) EnableExtension(p, id, false);
            (*next)(i + 1);
          });
        };
        (*next)(0);
      });
    });
  });
}
