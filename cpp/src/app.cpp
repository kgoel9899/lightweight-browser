// Start-up, profiles, the saved session, and the hidden window that passes work around.
#include "app.h"

#include <shellapi.h>
#include <shlobj.h>
#include <algorithm>
#include <cstdarg>
using std::max;
using std::min;
#include <gdiplus.h>

App g;
static std::wstring extraArgs;  // for tests: --engine-args, only together with --data-dir (as is --chrome-dir)

static const wchar_t kMsgClass[] = L"FeatherMessages";
static const UINT WM_POSTED = WM_APP + 1;
static const UINT_PTR kTick = 1, kSave = 2;

void Post(std::function<void()> f) { PostMessageW(g.msg, WM_POSTED, 0, (LPARAM) new std::function<void()>(std::move(f))); }

void Background(std::function<void()> f) {
  auto* p = new std::function<void()>(std::move(f));
  if (!QueueUserWorkItem([](void* v) -> DWORD {
        std::unique_ptr<std::function<void()>> f((std::function<void()>*)v);
        (*f)();
        return 0;
      }, p, WT_EXECUTELONGFUNCTION))
    delete p;
}
void Later(int ms, std::function<void()> f) { Background([=] { Sleep(ms); Post(f); }); }

// A short log for problem reports. No addresses, titles or anything typed.
void Log(const wchar_t* f, ...) {
  wchar_t b[1024];
  va_list ap;
  va_start(ap, f);
  _vsnwprintf(b, 1023, f, ap);
  b[1023] = 0;
  va_end(ap);
  SYSTEMTIME t;
  GetLocalTime(&t);
  std::string l = Utf8(Fmt(L"%04d-%02d-%02d %02d:%02d:%02d  %ls\r\n", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, b));
  HANDLE h = CreateFileW(Join(g.dataDir, L"feather.log").c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, 0, nullptr);
  if (h == INVALID_HANDLE_VALUE) return;
  LARGE_INTEGER sz;
  if (GetFileSizeEx(h, &sz) && sz.QuadPart > 512 * 1024) { CloseHandle(h); h = CreateFileW(Join(g.dataDir, L"feather.log").c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr); if (h == INVALID_HANDLE_VALUE) return; }
  DWORD n;
  WriteFile(h, l.data(), (DWORD)l.size(), &n, nullptr);
  CloseHandle(h);
}

// ---------------------------------------------------------------- profiles

std::wstring IconFile(const std::wstring& dir, const std::wstring& host) {
  std::string h = Utf8(host);
  auto d = Sha256(h.data(), h.size());
  std::wstring n;
  for (size_t i = 0; i < 8 && i < d.size(); ++i) n += Fmt(L"%02x", d[i]);
  return Join(Join(dir, L"Icons"), n + L".png");
}
HBITMAP Profile::IconFor(const std::wstring& url) {
  std::wstring h = UrlHost(url);
  if (h.empty()) return nullptr;
  auto it = icons.find(h);
  if (it != icons.end()) return it->second;
  std::string png;
  HBITMAP b = ReadAll(IconFile(dir, h), png) ? PngToBitmap(png, 32) : nullptr;
  if (icons.size() > 300) { for (auto& k : icons) if (k.second) DeleteObject(k.second); icons.clear(); }
  return icons[h] = b;
}
void Profile::SaveIcon(const std::wstring& url, const std::string& png) {
  std::wstring h = UrlHost(url);
  if (h.empty() || !Starts(url, L"http")) return;
  std::wstring f = IconFile(dir, h);
  std::string old;
  if (ReadAll(f, old) && old == png) return;
  MakeDirs(Join(dir, L"Icons"));
  WriteAll(f, png);
  auto it = icons.find(h);
  if (it != icons.end()) { if (it->second) DeleteObject(it->second); icons.erase(it); }
}

Profile* FindProfile(const std::wstring& id) {
  for (auto& p : g.profiles) if (p->id == id) return p.get();
  return nullptr;
}
Profile* AddProfile(const std::wstring& id, const std::wstring& name, int color) {
  auto p = std::make_unique<Profile>();
  p->id = id;
  p->name = name;
  p->color = color;
  p->dir = Join(Join(g.dataDir, L"Profiles"), id);
  MakeDirs(p->dir);
  p->history.Open(Join(p->dir, L"history.tsv"));
  p->bookmarks.Open(Join(p->dir, L"bookmarks.json"));
  p->LoadExts();
  LoadJson(Join(p->dir, L"zoom.json"), p->zooms);
  g.profiles.push_back(std::move(p));
  return g.profiles.back().get();
}
void SaveProfiles() {
  Json a = Json::Arr();
  for (auto& p : g.profiles) {
    Json j = Json::Obj();
    j.Set(L"id", p->id);
    j.Set(L"name", p->name);
    j.Set(L"color", p->color);
    a.Push(j);
  }
  SaveJson(Join(g.dataDir, L"profiles.json"), a);
}

// ---------------------------------------------------------------- session

void SaveSession() {
  g.sessionDirty = false;
  Json a = Json::Arr();
  for (auto& w : g.windows) {
    if (w->incognito || w->popup) continue;
    Json j = Json::Obj();
    WINDOWPLACEMENT p = {sizeof p};
    GetWindowPlacement(w->hwnd, &p);
    if (w->full) p = w->before;
    j.Set(L"profile", w->profile->id);
    j.Set(L"x", (int)p.rcNormalPosition.left);
    j.Set(L"y", (int)p.rcNormalPosition.top);
    j.Set(L"w", (int)(p.rcNormalPosition.right - p.rcNormalPosition.left));
    j.Set(L"h", (int)(p.rcNormalPosition.bottom - p.rcNormalPosition.top));
    j.Set(L"max", p.showCmd == SW_SHOWMAXIMIZED || (p.flags & WPF_RESTORETOMAXIMIZED) != 0);
    Json t = Json::Arr();
    int act = 0;
    for (auto& x : w->tabs) {
      if (x.get() == w->active) act = (int)t.a.size();
      Json k = Json::Obj();
      k.Set(L"url", x->url);
      k.Set(L"title", x->title);
      if (x->pinned) k.Set(L"pinned", true);
      t.Push(k);
    }
    j.Set(L"active", act);
    j.Set(L"tabs", t);
    a.Push(j);
  }
  if (a.a.empty()) return;  // only incognito windows left: keep the last ordinary session
  SaveJson(Join(g.dataDir, L"session.json"), a);
}

static Tab* Resting(Window* w, const std::wstring& url, const std::wstring& title) {
  auto t = std::make_unique<Tab>();
  t->id = g.nextTab++;
  t->win = w;
  t->url = url;
  t->title = title;
  t->state = url.empty() ? TabState::Empty : TabState::Freed;
  t->hiddenSince = GetTickCount64();
  if (HBITMAP b = w->profile->IconFor(url)) t->icon = (HBITMAP)CopyImage(b, IMAGE_BITMAP, 0, 0, LR_CREATEDIBSECTION);
  w->tabs.push_back(std::move(t));
  return w->tabs.back().get();
}
void AddResting(Window* w, const std::vector<NavEntry>& v) {
  for (auto& e : v) Resting(w, e.url, e.title);
  g.sessionDirty = true;
  w->Layout();
  w->Redraw(true);
}

static Window* WindowAt(Profile* p, const Json& j) {
  RECT r = {j[L"x"].Int(), j[L"y"].Int(), 0, 0};
  r.right = r.left + max(400, j[L"w"].Int(1100));
  r.bottom = r.top + max(300, j[L"h"].Int(760));
  auto o = std::make_unique<Window>();
  Window* w = o.get();
  w->profile = p;
  g.windows.push_back(std::move(o));
  w->Create(&r, true, j[L"max"].Truth() ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL);
  return w;
}

// `into`: a window that takes the first one's tabs. Its empty tab goes.
bool OpenSession(const Json& a, Window* into) {
  bool any = false;
  for (auto& j : a.a) {
    Profile* p = FindProfile(j[L"profile"].Str());
    if (!p || j[L"tabs"].a.empty()) continue;
    const bool use = into && !into->incognito && !into->popup && into->profile == p;
    Window* w = use ? into : WindowAt(p, j);
    Tab* blank = use && w->tabs.size() == 1 && w->tabs[0]->state == TabState::Empty ? w->tabs[0].get() : nullptr;
    if (use) into = nullptr;
    // Only the tab in front loads its page. The rest open when they're picked.
    int act = min(max(0, j[L"active"].Int()), (int)j[L"tabs"].a.size() - 1), i = 0;
    Tab* front = nullptr;
    for (auto& k : j[L"tabs"].a) {
      Tab* t = Resting(w, k[L"url"].Str(), k[L"title"].Str());
      t->pinned = k[L"pinned"].Truth();
      if (i++ == act) front = t;
    }
    if (use) std::stable_partition(w->tabs.begin(), w->tabs.end(), [](const std::unique_ptr<Tab>& t) { return t->pinned; });
    Activate(w, front);
    if (blank) CloseTab(blank, false);
    any = true;
  }
  return any;
}

// ---------------------------------------------------------------- engine

static void NoEngine(HRESULT hr) {
  g.engineStarting = false;
  if (EngineVersion().empty()) {
    if (MessageBoxW(g.windows.empty() ? nullptr : g.windows[0]->hwnd,
                    L"Feather uses the Microsoft Edge WebView2 Runtime to show pages. It comes with Windows 11 and up-to-date "
                    L"Windows 10, but it wasn't found on this PC.\n\nOpen Microsoft's download page?",
                    APP_NAME, MB_YESNO | MB_ICONWARNING) == IDYES)
      ShellExecuteW(nullptr, L"open", L"https://developer.microsoft.com/microsoft-edge/webview2/", nullptr, nullptr, SW_SHOWNORMAL);
  } else {
    MessageBoxW(g.windows.empty() ? nullptr : g.windows[0]->hwnd, Fmt(L"The web engine couldn't start (error 0x%08lX).", (unsigned long)hr).c_str(), APP_NAME, MB_ICONERROR);
  }
}

void WithEngine(std::function<void()> f) {
  if (g.env) { f(); return; }
  g.whenEngine.push_back(std::move(f));
  if (g.engineStarting) return;
  g.engineStarting = true;
  EngineOptions o;
  o.dataDir = Join(g.dataDir, L"Engine");
  // One process per site instead of one per tab, and no spare process kept waiting. Sites are still
  // kept apart from each other: Chromium's site isolation stays on.
  o.args = L"--process-per-site --disable-features=SpareRendererForSitePerProcess";
  if (!extraArgs.empty()) o.args += L" " + extraArgs;
  HRESULT hr = CreateEngine(o, Cb<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>([](HRESULT hr, ICoreWebView2Environment* e) {
    if (FAILED(hr) || !e) { Post([hr] { NoEngine(hr); }); return; }
    g.engineStarting = false;
    g.env = e;
    LPWSTR v = nullptr;
    e->get_BrowserVersionString(&v);
    g.engineVersion = Take(v);
    auto q = std::move(g.whenEngine);
    g.whenEngine.clear();
    for (auto& f : q) f();
  }).Get());
  if (FAILED(hr)) Post([hr] { NoEngine(hr); });
}

// ---------------------------------------------------------------- windows

Window* FindWindowOf(HWND h) {
  for (auto& w : g.windows) if (w->hwnd == h) return w.get();
  return nullptr;
}

Window* NewWindow(Profile* p, bool incognito, const RECT* where) {
  auto o = std::make_unique<Window>();
  Window* w = o.get();
  w->profile = p;
  w->incognito = incognito;
  RECT r;
  if (!where && g.front && FindWindowOf(g.front->hwnd) && !IsZoomed(g.front->hwnd) && !IsIconic(g.front->hwnd) && !g.front->full && !g.front->popup) {
    GetWindowRect(g.front->hwnd, &r);
    OffsetRect(&r, 24, 24);
    where = &r;
  }
  g.windows.push_back(std::move(o));
  w->Create(where, true);
  return w;
}

void CloseWindowNow(Window* w) {
  if (!w->incognito && !w->popup && w->tabs.size() >= 1) {
    ClosedTab c;
    c.window = true;
    c.profile = w->profile->id;
    for (auto& t : w->tabs) {
      if (t->url.empty()) continue;
      if (c.url.empty()) { c.url = t->url; c.title = t->title; c.back = t->back; }
      else c.rest.push_back({t->url, t->title});
    }
    if (!c.url.empty()) g.closed.push_back(std::move(c));
  }
  int normal = 0;
  for (auto& x : g.windows) normal += !x->incognito && !x->popup;
  // The tabs of the last ordinary window are what the next start offers.
  if (!w->incognito && !w->popup && normal == 1) SaveSession();
  else g.sessionDirty = true;
  if (normal == 1 && !w->incognito && !w->popup) g.quitting = g.windows.size() == 1;
  HideExtension();
  ShowWindow(w->hwnd, SW_HIDE);
  // Never from inside an event of one of its pages: see CloseLater.
  HWND h = w->hwnd;
  auto destroy = [h] { if (IsWindow(h)) DestroyWindow(h); };
  if (g.quitting) KeepAllCookies(destroy); else Post(destroy);
}

void Quit() {
  SaveSession();
  g.quitting = true;
  for (auto& w : g.windows) ShowWindow(w->hwnd, SW_HIDE);
  KeepAllCookies([] { while (!g.windows.empty()) DestroyWindow(g.windows.back()->hwnd); });
}

// ---------------------------------------------------------------- command line and single instance

struct Args { std::vector<std::wstring> urls; bool incognito = false, newWindow = false; std::wstring profile, data, engine, chrome; };

static Args ParseArgs(const wchar_t* cmd) {
  Args a;
  int n = 0;
  LPWSTR* v = CommandLineToArgvW(cmd, &n);
  for (int i = 1; v && i < n; ++i) {
    std::wstring s = v[i];
    if (s == L"--incognito") a.incognito = true;
    else if (s == L"--new-window") a.newWindow = true;
    else if (Starts(s, L"--profile=")) a.profile = s.substr(10);
    else if (Starts(s, L"--data-dir=")) a.data = s.substr(11);
    else if (Starts(s, L"--engine-args=")) a.engine = s.substr(14);
    else if (Starts(s, L"--chrome-dir=")) a.chrome = s.substr(13);
    else if (Starts(s, L"--")) continue;
    else {
      std::wstring u = Exists(s) && s.find(L"://") == std::wstring::npos ? FixUrl([&] { wchar_t f[2048]; return GetFullPathNameW(s.c_str(), 2048, f, nullptr) ? std::wstring(f) : s; }()) : FixUrl(s);
      std::wstring sc = UrlScheme(u);
      // Other programs may only hand us ordinary addresses.
      if (sc == L"http" || sc == L"https" || sc == L"file") a.urls.push_back(u);
    }
  }
  if (v) LocalFree(v);
  return a;
}

static void Open(const Args& a, bool first) {
  Profile* p = a.profile.empty() ? nullptr : FindProfile(a.profile);
  if (!p) p = g.front && !first ? g.front->profile : g.profiles[0].get();
  Window* w = nullptr;
  if (!a.incognito && !a.newWindow && !first)
    for (auto& x : g.windows) if (!x->incognito && !x->popup && x->profile == p && (!w || x.get() == g.front)) w = x.get();
  bool restored = false;
  Json before;
  if (first && !a.incognito && g.set.reopen && LoadJson(Join(g.dataDir, L"session.json"), before) && OpenSession(before)) {
    restored = true;
    for (auto& x : g.windows) if (!x->incognito) w = x.get();
  }
  bool fresh = !w;
  if (fresh) w = first && !a.incognito && g.place.IsObject() ? WindowAt(p, g.place) : NewWindow(p, a.incognito);
  if (first && a.urls.empty() && !restored && !a.incognito && !g.set.startPages.empty()) for (auto& u : g.set.startPages) NewTab(w, u, w->tabs.empty());
  else if (a.urls.empty() && !restored && (fresh || !first)) NewTab(w, L"", true);
  for (auto& u : a.urls) NewTab(w, u, true);
  if (first) w->OfferLast();
  if (!first) {
    if (IsIconic(w->hwnd)) ShowWindow(w->hwnd, SW_RESTORE);
    SetForegroundWindow(w->hwnd);
  }
}

static LRESULT CALLBACK MsgProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  switch (m) {
    case WM_POSTED: {
      std::unique_ptr<std::function<void()>> f((std::function<void()>*)lp);
      (*f)();
      return 0;
    }
    case WM_TIMER:
      if (wp == kTick) MemoryTick();
      if (wp == kTick && !g.quitting) {  // every half minute while Feather is in front
        static int n = 0;
        if (FindWindowOf(GetForegroundWindow()) && ++n % 6 == 0) KeepAllCookies();
      }
      if (wp == kSave && g.sessionDirty && !g.quitting) SaveSession();
      return 0;
    case WM_COPYDATA: {
      auto* c = (COPYDATASTRUCT*)lp;
      if (c->dwData != 1 || !c->lpData) return 0;
      std::wstring cmd((const wchar_t*)c->lpData, c->cbData / sizeof(wchar_t));
      Post([cmd] { Open(ParseArgs(cmd.c_str()), false); });
      return 1;
    }
  }
  return DefWindowProcW(h, m, wp, lp);
}

static bool HandOver(const std::wstring& cls) {
  // Another Feather is already running: give it the command line and leave.
  for (int i = 0; i < 40; ++i) {
    if (HWND o = FindWindowExW(HWND_MESSAGE, nullptr, kMsgClass, cls.c_str())) {
      std::wstring c = GetCommandLineW();
      COPYDATASTRUCT d = {1, (DWORD)(c.size() * sizeof(wchar_t)), (void*)c.data()};
      DWORD pid = 0;
      GetWindowThreadProcessId(o, &pid);
      AllowSetForegroundWindow(pid);
      DWORD_PTR r = 0;
      SendMessageTimeoutW(o, WM_COPYDATA, 0, (LPARAM)&d, SMTO_ABORTIFHUNG, 5000, &r);
      return r != 0;
    }
    Sleep(50);
  }
  return false;
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, PWSTR, int) {
  Args a = ParseArgs(GetCommandLineW());
  g.dataDir = a.data.empty() ? DefaultDataDir() : a.data;
  if (!a.data.empty()) { extraArgs = a.engine; g.chromeDir = a.chrome; }
  MakeDirs(g.dataDir);
  std::string key = Utf8(Lower(g.dataDir));
  auto hash = Sha256(key.data(), key.size());
  std::wstring tag = L"Feather";
  for (size_t i = 0; i < 8 && i < hash.size(); ++i) tag += Fmt(L"%02x", hash[i]);
  HANDLE mutex = CreateMutexW(nullptr, FALSE, tag.c_str());
  if (mutex && GetLastError() == ERROR_ALREADY_EXISTS && HandOver(tag)) return 0;

  if (FAILED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) return 1;
  Gdiplus::GdiplusStartupInput gi;
  ULONG_PTR gt = 0;
  Gdiplus::GdiplusStartup(&gt, &gi, nullptr);
  INITCOMMONCONTROLSEX ic = {sizeof ic, ICC_BAR_CLASSES};
  InitCommonControlsEx(&ic);

  WNDCLASSW mc = {};
  mc.lpfnWndProc = MsgProc;
  mc.hInstance = inst;
  mc.lpszClassName = kMsgClass;
  RegisterClassW(&mc);
  g.msg = CreateWindowExW(0, kMsgClass, tag.c_str(), 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, inst, nullptr);

  g.set.Load(Join(g.dataDir, L"settings.json"));
  Json pj;
  LoadJson(Join(g.dataDir, L"profiles.json"), pj);
  for (auto& j : pj.a) {
    std::wstring id = j[L"id"].Str();
    bool ok = !id.empty() && id.size() < 40;
    for (wchar_t c : id) ok = ok && c < 128 && iswalnum(c);
    if (ok && !FindProfile(id)) AddProfile(id, j[L"name"].Str(id), j[L"color"].Int());
  }
  if (g.profiles.empty()) { AddProfile(L"Default", L"Person 1", 0); SaveProfiles(); }

  TakeLast();
  Open(a, true);
  WithEngine([] {});  // warm the engine up while the first page is being picked
  SetCoalescableTimer(g.msg, kTick, 5000, nullptr, 2000);
  SetCoalescableTimer(g.msg, kSave, 15000, nullptr, 5000);

  MSG m;
  while (GetMessageW(&m, nullptr, 0, 0) > 0) {
    if (m.message == WM_KEYDOWN || m.message == WM_SYSKEYDOWN) {
      HWND root = GetAncestor(m.hwnd, GA_ROOT);
      Window* w = FindWindowOf(root);
      if (w && (m.hwnd == w->hwnd || m.hwnd == w->edit || (m.hwnd == w->findEdit && w->findEdit))) {
        bool ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0, alt = GetKeyState(VK_MENU) < 0;
        bool altGr = ctrl && alt && GetKeyState(VK_RMENU) < 0;
        if (m.hwnd == w->edit && w->OmniKey((UINT)m.wParam)) continue;
        if (m.hwnd == w->findEdit && w->findEdit && w->FindKey((UINT)m.wParam)) continue;
        if (!altGr && FindWindowOf(root) && HandleKey(w, (UINT)m.wParam, ctrl, shift, alt, false)) continue;
      }
    }
    TranslateMessage(&m);
    DispatchMessageW(&m);
  }
  g.env.Reset();
  for (auto& p : g.profiles) p->history.Compact();
  Gdiplus::GdiplusShutdown(gt);
  CoUninitialize();
  // Everything is saved; let Windows take the rest back at once rather than tidying up slowly.
  ExitProcess(0);
}
