// Brings bookmarks, history and extensions over from Google Chrome. Only reads Chrome's files, never changes them.
#include "app.h"

#include <algorithm>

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

static bool ReadHistory(const std::wstring& file, std::vector<Row>& rows) {
  HMODULE m = LoadLibraryExW(L"winsqlite3.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
  if (!m) return false;
  typedef struct sqlite3 sqlite3;
  typedef struct sqlite3_stmt sqlite3_stmt;
#define FN(ret, name, ...) auto name = (ret(WINAPI*)(__VA_ARGS__))(void*)GetProcAddress(m, "sqlite3_" #name)
  FN(int, open_v2, const char*, sqlite3**, int, const char*);
  FN(int, prepare_v2, sqlite3*, const char*, int, sqlite3_stmt**, const char**);
  FN(int, step, sqlite3_stmt*);
  FN(const unsigned char*, column_text, sqlite3_stmt*, int);
  FN(long long, column_int64, sqlite3_stmt*, int);
  FN(int, finalize, sqlite3_stmt*);
  FN(int, close, sqlite3*);
#undef FN
  bool ok = false;
  if (open_v2 && prepare_v2 && step && column_text && column_int64 && finalize && close) {
    // Chrome keeps the file locked while it runs, so read a copy.
    wchar_t tmp[MAX_PATH + 1], f[MAX_PATH + 1];
    GetTempPathW(MAX_PATH, tmp);
    GetTempFileNameW(tmp, L"fth", 0, f);
    if (CopyFileW(file.c_str(), f, FALSE)) {
      sqlite3* db = nullptr;
      sqlite3_stmt* st = nullptr;
      if (!open_v2(Utf8(f).c_str(), &db, 2 /* read and write: it may need to finish Chrome's last change in the copy */, nullptr) &&
          !prepare_v2(db, "SELECT url,title,last_visit_time,visit_count,typed_count FROM urls WHERE hidden=0 ORDER BY last_visit_time DESC LIMIT 20000", -1, &st, nullptr)) {
        while (step(st) == 100) {
          auto* u = column_text(st, 0);
          auto* t = column_text(st, 1);
          Row r;
          r.url = u ? Wide((const char*)u) : L"";
          r.title = t ? Wide((const char*)t) : L"";
          r.last = column_int64(st, 2) / 1e6 - 11644473600.0;
          r.visits = (int)column_int64(st, 3);
          r.typed = (int)column_int64(st, 4);
          if (Starts(r.url, L"http")) rows.push_back(std::move(r));
        }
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

void ImportChrome(Profile* p, const Json& what, std::function<void(Json)> done) {
  std::wstring d = what[L"dir"].Str(), pid = p->id;
  if (!PlainName(d)) { done(Json::Obj()); return; }
  std::wstring prof = Join(ChromeDir(), d);
  std::vector<std::wstring> want;
  for (auto& e : what[L"extensions"].a) want.push_back(e.Str());
  const bool wantB = what[L"bookmarks"].Truth(), wantH = what[L"history"].Truth();
  Background([=] {
    auto bm = std::make_shared<Json>();
    auto rows = std::make_shared<std::vector<Row>>();
    bool gotB = wantB && LoadJson(Join(prof, L"Bookmarks"), *bm);
    bool gotH = wantH && ReadHistory(Join(prof, L"History"), *rows);
    auto exts = std::make_shared<std::vector<Found>>();
    if (!want.empty()) for (auto& f : FindExtensions(prof)) if (std::find(want.begin(), want.end(), f.id) != want.end()) exts->push_back(f);
    Post([=] {
      Profile* p = FindProfile(pid);
      if (!p) return;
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
}
