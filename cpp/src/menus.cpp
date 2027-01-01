// Menus. These are ordinary Windows menus, so they cost nothing while closed.
#include "app.h"

#include <shellapi.h>
#include <algorithm>

namespace {
struct Menu {
  HMENU h = CreatePopupMenu();
  std::vector<std::function<void()>>* fn;
  std::vector<std::function<void()>> own;
  Menu() : fn(&own) {}
  explicit Menu(Menu& parent) : fn(parent.fn) {}
  static std::wstring Safe(std::wstring s) {
    if (s.size() > 60) s = s.substr(0, 59) + L"\x2026";
    return Replace(Replace(s, L"&", L"&&"), L"\t", L" ");
  }
  void Add(const std::wstring& label, std::function<void()> f, bool on = true, bool check = false) {
    fn->push_back(std::move(f));
    AppendMenuW(h, MF_STRING | (on ? 0 : MF_GRAYED) | (check ? MF_CHECKED : 0), fn->size(), label.c_str());
  }
  void Line() { AppendMenuW(h, MF_SEPARATOR, 0, nullptr); }
  void Sub(const std::wstring& label, Menu& m) { AppendMenuW(h, MF_POPUP, (UINT_PTR)m.h, label.c_str()); }
  void Run(HWND w, POINT at, bool right = false) {
    // Keys only reach a menu while the focus is in this program, and it's usually in the page, which isn't.
    const HWND had = GetFocus();
    g.inMenu = true;
    SetFocus(w);
    int c = TrackPopupMenu(h, TPM_RETURNCMD | TPM_RIGHTBUTTON | (right ? TPM_RIGHTALIGN : 0), at.x, at.y, 0, w, nullptr);
    g.inMenu = false;
    DestroyMenu(h);
    if (GetFocus() == w) {
      Window* b = FindWindowOf(w);
      if (b && had && (had == b->edit || had == b->findEdit)) SetFocus(had);
      else SendMessageW(w, WM_SETFOCUS, 0, 0);  // which hands it on to the page
    }
    if (c > 0 && c <= (int)fn->size()) (*fn)[c - 1]();
  }
};

void FillFolder(Menu& m, const Bookmark& f, HWND hw, int& left) {
  for (auto& b : f.kids) {
    if (--left < 0) return;
    if (b.folder) {
      Menu s(m);
      FillFolder(s, b, hw, left);
      if (b.kids.empty()) s.Add(L"(empty)", [] {}, false);
      m.Sub(Menu::Safe(b.title), s);
    } else {
      std::wstring u = b.url;
      m.Add(Menu::Safe(b.title.empty() ? PrettyUrl(b.url) : b.title), [hw, u] {
        Window* w = FindWindowOf(hw);
        if (!w) return;
        if (GetKeyState(VK_CONTROL) < 0) NewTab(w, u, false, -1, w->active);
        else if (w->active) Go(w->active, u, true);
      });
    }
  }
}
}  // namespace

void Window::MainMenu(POINT at) {
  Menu m;
  Window* w = this;
  m.Add(L"New &tab\tCtrl+T", [w] { NewTab(w, L"", true); });
  m.Add(L"&New window\tCtrl+N", [w] { NewTab(NewWindow(w->profile, false), L"", true); });
  m.Add(L"New &incognito window\tCtrl+Shift+N", [w] { NewTab(NewWindow(w->profile, true), L"", true); });
  m.Line();
  Menu h(m);
  h.Add(L"History\tCtrl+H", [w] { OpenOwn(w, L"history"); });
  h.Add(L"Reopen closed tab\tCtrl+Shift+T", [w] { ReopenClosed(w); }, !g.closed.empty());
  if (int k = LastTabs()) h.Add(k == 1 ? L"Reopen last time\x2019s tab" : Fmt(L"Reopen last time\x2019s %d tabs", k), [w] { ReopenLast(w); });
  h.Line();
  int n = 0;
  for (size_t i = g.closed.size(); i-- > 0 && n < 8; ++n) {
    std::wstring u = g.closed[i].url, t = g.closed[i].title;
    h.Add(Menu::Safe(t.empty() ? PrettyUrl(u) : t), [w, u] { NewTab(w, u, true); });
  }
  if (!incognito) m.Sub(L"&History", h);
  m.Add(L"&Downloads\tCtrl+J", [w] { ShowDownloads(w); });
  Menu b(m);
  b.Add(L"Bookmark this tab\tCtrl+D", [w] { HandleKey(w, 'D', true, false, false, false); }, active && !active->url.empty());
  b.Add(L"Bookmark all tabs\tCtrl+Shift+D", [w] { HandleKey(w, 'D', true, true, false, false); });
  b.Add(L"Bookmark manager\tCtrl+Shift+O", [w] { OpenOwn(w, L"bookmarks"); });
  b.Add(L"Show bookmarks bar\tCtrl+Shift+B", [w] { HandleKey(w, 'B', true, true, false, false); }, true, g.set.bookmarksBar);
  b.Line();
  int left = 200;
  FillFolder(b, profile->bookmarks.bar, hwnd, left);
  m.Sub(L"&Bookmarks", b);
  Menu e(m);
  e.Add(L"Manage extensions", [w] { OpenOwn(w, L"extensions"); });
  e.Add(L"Chrome Web Store", [w] { NewTab(w, L"https://chromewebstore.google.com/", true); });
  e.Add(L"Import from Chrome\x2026", [w] { OpenOwn(w, L"import"); });
  m.Sub(L"&Extensions", e);
  m.Add(L"&Clear browsing data\x2026\tCtrl+Shift+Del", [w] { OpenOwn(w, L"clear"); });
  if (active && !incognito && Starts(active->url, L"http") && g.set.adblock)
    m.Add(L"Bloc&k ads on this site", [w] { if (w->active) SwitchAds(w->active); }, true, !AdsAllowed(active->url));
  m.Line();
  Menu z(m);
  double f = 1;
  if (active && active->ctrl) active->ctrl->get_ZoomFactor(&f);
  z.Add(L"Zoom in\tCtrl++", [w] { HandleKey(w, VK_ADD, true, false, false, false); });
  z.Add(L"Zoom out\tCtrl+-", [w] { HandleKey(w, VK_SUBTRACT, true, false, false, false); });
  z.Add(L"Actual size\tCtrl+0", [w] { HandleKey(w, '0', true, false, false, false); });
  z.Add(L"Full screen\tF11", [w] { w->SetFull(!w->full); });
  m.Sub(Fmt(L"&Zoom (%d%%)", (int)(f * 100 + .5)), z);
  const bool page = active && active->web;
  m.Add(L"&Print\x2026\tCtrl+P", [w] { HandleKey(w, 'P', true, false, false, false); }, page);
  m.Add(L"&Find in page\tCtrl+F", [w] { HandleKey(w, 'F', true, false, false, false); }, page);
  Menu t(m);
  t.Add(L"Save page as\x2026\tCtrl+S", [w] { HandleKey(w, 'S', true, false, false, false); }, page);
  t.Add(L"View page source\tCtrl+U", [w] { HandleKey(w, 'U', true, false, false, false); }, page);
  t.Add(L"Developer tools\tCtrl+Shift+I", [w] { HandleKey(w, 'I', true, true, false, false); }, page);
  t.Add(L"Task manager\tShift+Esc", [w] { HandleKey(w, VK_ESCAPE, false, true, false, false); }, page);
  t.Add(L"Memory", [w] { OpenOwn(w, L"memory"); });
  t.Add(L"Free up memory now", [w] {
    int n = 0;
    for (auto& x : g.windows) for (auto& t : x->tabs) if (t->web && t.get() != x->active) { FreeTab(t.get()); ++n; }
    Toast(w, n ? L"Background tabs are giving their memory back. They open again when you pick them." : L"No background tabs are using memory.");
  });
  m.Sub(L"More too&ls", t);
  m.Line();
  m.Add(L"&Settings", [w] { OpenOwn(w, L"settings"); });
  m.Add(L"Hel&p and shortcuts\tF1", [w] { OpenOwn(w, L"help"); });
  m.Line();
  m.Add(L"E&xit", [] { Quit(); });
  m.Run(hwnd, at, true);
}

void Window::TabMenu(int i, POINT at) {
  if (i < 0 || i >= (int)tabs.size()) return;
  Tab* t = tabs[i].get();
  const int id = t->id;
  Window* w = this;
  auto with = [id](std::function<void(Tab*)> f) { return [id, f] { if (Tab* t = TabById(id)) f(t); }; };
  Menu m;
  m.Add(L"&New tab to the right", with([w](Tab* t) { NewTab(w, L"", true, w->Index(t) + 1); }));
  if (tabs.size() > 1) m.Add(L"&Move to new window", with([w](Tab* t) { MoveToWindow(t, NewWindow(w->profile, w->incognito), 0); }));
  m.Line();
  m.Add(L"&Reload\tCtrl+R", with([](Tab* t) { Reload(t, false); }), t->state != TabState::Empty);
  m.Add(L"&Duplicate", with([w](Tab* t) { Tab* n = NewTab(w, t->url, true, w->Index(t) + 1); n->back = t->back; }));
  m.Add(t->pinned ? L"Un&pin" : L"&Pin", with([w](Tab* t) {
    int i = w->Index(t), pins = 0;
    for (auto& x : w->tabs) pins += x->pinned;
    auto o = std::move(w->tabs[i]);
    w->tabs.erase(w->tabs.begin() + i);
    bool pin = !o->pinned;
    o->pinned = pin;
    w->tabs.insert(w->tabs.begin() + (pin ? pins : pins - 1), std::move(o));
    w->Redraw();
    g.sessionDirty = true;
  }));
  m.Add(t->muted ? L"Unmute site" : L"Mute site", with([w](Tab* t) { w->Click({{}, HTabSound, w->Index(t)}, false, false, false); }));
  m.Add(L"&Free this tab's memory", with([](Tab* t) { FreeTab(t, true); }), t != active && t->web);
  std::wstring host = UrlHost(t->url);
  bool never = std::find(g.set.neverSleep.begin(), g.set.neverSleep.end(), host) != g.set.neverSleep.end();
  if (!host.empty() && Starts(t->url, L"http"))
    m.Add(L"Always keep this site awake", [host, never] {
      auto& v = g.set.neverSleep;
      if (never) v.erase(std::remove(v.begin(), v.end(), host), v.end()); else v.push_back(host);
      g.set.Save();
    }, true, never);
  m.Line();
  m.Add(L"&Close\tCtrl+W", with([](Tab* t) { CloseTab(t); }));
  m.Add(L"Close &other tabs", with([w](Tab* t) {
    Activate(w, t);
    std::vector<Tab*> v;
    for (auto& x : w->tabs) if (x.get() != t && !x->pinned) v.push_back(x.get());
    for (Tab* x : v) CloseTab(x);
  }), tabs.size() > 1);
  m.Add(L"Close tabs to the right", with([w](Tab* t) {
    int i = w->Index(t);
    if (w->Index(w->active) > i) Activate(w, t);
    std::vector<Tab*> v;
    for (size_t k = i + 1; k < w->tabs.size(); ++k) v.push_back(w->tabs[k].get());
    for (Tab* x : v) CloseTab(x);
  }), i + 1 < (int)tabs.size());
  m.Line();
  m.Add(L"Reopen closed tab\tCtrl+Shift+T", [w] { ReopenClosed(w); }, !g.closed.empty() || LastTabs());
  m.Add(L"Bookmark all tabs\x2026\tCtrl+Shift+D", [w] { HandleKey(w, 'D', true, true, false, false); });
  m.Run(hwnd, at);
}

void Window::ExtItemMenu(const std::wstring& id, POINT at) {
  ExtInfo* e = profile->Ext(id);
  if (!e) return;
  Window* w = this;
  Profile* p = profile;
  Menu m;
  if (!e->popup.empty()) m.Add(L"Open", [w, id, at] { POINT q = at; ScreenToClient(w->hwnd, &q); ShowExtension(w, id, {q.x - 10, q.y - 10, q.x, w->StripH() + w->ToolH() - w->S(6)}); });
  std::wstring o = e->options;
  if (!o.empty()) m.Add(L"Options", [w, id, o] { NewTab(w, L"chrome-extension://" + id + L"/" + o, true); });
  m.Add(e->pinned ? L"Unpin from toolbar" : L"Pin to toolbar", [w, p, id] { if (ExtInfo* e = p->Ext(id)) { e->pinned = !e->pinned; p->SaveExts(); for (auto& x : g.windows) { x->Redraw(true); x->Layout(); } } (void)w; });
  m.Add(L"Turn off", [p, id] { EnableExtension(p, id, false); });
  m.Add(L"Remove\x2026", [w, p, id] {
    ExtInfo* e = p->Ext(id);
    if (e && MessageBoxW(w->hwnd, (L"Remove " + e->name + L" from Feather?").c_str(), APP_NAME, MB_YESNO | MB_ICONQUESTION) == IDYES) RemoveExtension(p, id);
  });
  m.Line();
  m.Add(L"Manage extensions", [w] { OpenOwn(w, L"extensions"); });
  m.Run(hwnd, at);
}

void Window::ExtMenu(POINT at) {
  Menu m;
  Window* w = this;
  int n = 0;
  RECT a = {};
  for (auto& h : hots) if (h.h == HPuzzle) a = h.r;
  for (auto& e : profile->exts) {
    if (!e.enabled) continue;
    ++n;
    std::wstring id = e.id;
    Menu s(m);
    s.Add(L"Open", [w, id, a] { ShowExtension(w, id, a); }, !e.popup.empty());
    std::wstring o = e.options;
    s.Add(L"Options", [w, id, o] { NewTab(w, L"chrome-extension://" + id + L"/" + o, true); }, !o.empty());
    s.Add(L"Pin to toolbar", [w, id] { if (ExtInfo* e = w->profile->Ext(id)) { e->pinned = !e->pinned; w->profile->SaveExts(); for (auto& x : g.windows) { x->Redraw(true); x->Layout(); } } }, true, e.pinned);
    m.Sub(Menu::Safe(e.name), s);
  }
  if (!n) m.Add(L"No extensions yet", [] {}, false);
  m.Line();
  m.Add(L"Import from Chrome\x2026", [w] { OpenOwn(w, L"import"); });
  m.Add(L"Chrome Web Store", [w] { NewTab(w, L"https://chromewebstore.google.com/", true); });
  m.Add(L"Manage extensions", [w] { OpenOwn(w, L"extensions"); });
  m.Run(hwnd, at, true);
}

void Window::AvatarMenu(POINT at) {
  Menu m;
  Window* w = this;
  if (!incognito) {
    m.Add(L"Sign in to Google\x2026", [w] { NewTab(w, L"https://accounts.google.com/", true, -1, w->active); });
    m.Add(L"Passwords", [w] { OpenOwn(w, L"passwords"); });
    m.Line();
  }
  for (auto& p : g.profiles) {
    std::wstring id = p->id;
    m.Add(Menu::Safe(p->name), [id] {
      Profile* p = FindProfile(id);
      if (!p) return;
      for (auto& x : g.windows) if (x->profile == p && !x->incognito && !x->popup) { if (IsIconic(x->hwnd)) ShowWindow(x->hwnd, SW_RESTORE); SetForegroundWindow(x->hwnd); return; }
      NewTab(NewWindow(p, false), L"", true);
    }, true, p.get() == profile && !incognito);
  }
  m.Line();
  m.Add(L"Add or change profiles\x2026", [w] { OpenOwn(w, L"profiles"); });
  m.Add(L"New incognito window\tCtrl+Shift+N", [w] { NewTab(NewWindow(w->profile, true), L"", true); });
  m.Run(hwnd, at, true);
}

void Window::BookmarkMenu(int id, POINT at) {
  Bookmark* b = profile->bookmarks.Find(id);
  if (!b) return;
  Window* w = this;
  Profile* p = profile;
  Menu m;
  if (!b->folder) {
    std::wstring u = b->url;
    m.Add(L"Open in new tab", [w, u] { NewTab(w, u, false, -1, w->active); });
    m.Add(L"Open in new window", [w, u] { NewTab(NewWindow(w->profile, false), u, true); });
    m.Add(L"Open in incognito window", [w, u] { NewTab(NewWindow(w->profile, true), u, true); });
    m.Line();
  }
  m.Add(L"Edit\x2026", [w] { OpenOwn(w, L"bookmarks"); });
  m.Add(b->folder ? L"Remove folder and its bookmarks\x2026" : L"Remove bookmark", [w, p, id] {
    Bookmark* b = p->bookmarks.Find(id);
    if (!b) return;
    if (b->folder && !b->kids.empty() && MessageBoxW(w->hwnd, L"Remove this folder and everything in it?", APP_NAME, MB_YESNO | MB_ICONQUESTION) != IDYES) return;
    p->bookmarks.Remove(id);
    p->bookmarks.Save();
    for (auto& x : g.windows) { x->Layout(); x->Redraw(true); }
  });
  m.Line();
  m.Add(L"Bookmark manager\tCtrl+Shift+O", [w] { OpenOwn(w, L"bookmarks"); });
  m.Add(L"Show bookmarks bar\tCtrl+Shift+B", [w] { HandleKey(w, 'B', true, true, false, false); }, true, g.set.bookmarksBar);
  m.Run(hwnd, at);
}

void Window::BookmarkFolderMenu(const Bookmark& f, POINT at) {
  Menu m;
  int left = 400;
  FillFolder(m, f, hwnd, left);
  if (f.kids.empty()) m.Add(L"(empty)", [] {}, false);
  m.Run(hwnd, at);
}

void Window::PickMenu(const std::vector<std::pair<std::wstring, std::function<void()>>>& items, POINT at) {
  Menu m;
  for (auto& i : items) m.Add(Menu::Safe(i.first), i.second);
  m.Run(hwnd, at, true);
}

void Window::HistoryMenu(bool back, POINT at) {
  Tab* t = active;
  if (!t) return;
  Menu m;
  auto& v = back ? t->back : t->forward;
  const int id = t->id;
  HWND hw = hwnd;
  auto show = [id, hw, at, back](std::vector<NavEntry> live) {
    Tab* t = TabById(id);
    if (!t || !FindWindowOf(hw)) return;
    Menu m;
    int n = 0;
    std::vector<NavEntry> all = back ? t->back : t->forward;
    all.insert(all.end(), live.begin(), live.end());
    if (!back) std::reverse(all.begin(), all.end());
    for (size_t i = all.size(); i-- > 0 && n < 12; ++n) {
      std::wstring u = all[i].url;
      m.Add(Menu::Safe(all[i].title.empty() ? PrettyUrl(u) : all[i].title), [id, u] { if (Tab* t = TabById(id)) Go(t, u, false); });
    }
    if (n) m.Run(hw, at);
    else DestroyMenu(m.h);
  };
  DestroyMenu(m.h);
  (void)v;
  if (!t->web) { show({}); return; }
  t->web->CallDevToolsProtocolMethod(L"Page.getNavigationHistory", L"{}", Cb<ICoreWebView2CallDevToolsProtocolMethodCompletedHandler>([show, back](HRESULT, LPCWSTR js) {
    std::vector<NavEntry> l;
    Json j;
    if (js && Json::Parse(js, j)) {
      int cur = j[L"currentIndex"].Int();
      for (int i = 0; i < (int)j[L"entries"].a.size(); ++i)
        if (back ? i < cur : i > cur) { const Json& e = j[L"entries"].a[i]; if (e[L"url"].Str() != L"about:blank") l.push_back({e[L"url"].Str(), e[L"title"].Str()}); }
    }
    Post([show, l] { show(l); });
  }).Get());
}
