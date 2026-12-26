// The address bar: what it shows, completion, and the list of suggestions.
#include "app.h"

#include <windowsx.h>
#include <algorithm>

static const wchar_t kListClass[] = L"FeatherList";

std::wstring Window::EditText() const {
  int n = GetWindowTextLengthW(edit);
  std::wstring s(n, 0);
  if (n) GetWindowTextW(edit, &s[0], n + 1);
  return s;
}

static void SetText(Window* w, const std::wstring& s) {
  w->deleting = false;
  if (w->EditText() == s) return;
  bool e = w->editing;
  w->editing = true;
  SetWindowLongPtrW(w->edit, GWLP_USERDATA, 1);  // tells OmniChanged that this change is ours
  SetWindowTextW(w->edit, s.c_str());
  SetWindowLongPtrW(w->edit, GWLP_USERDATA, 0);
  w->editing = e;
}

// Shows the address of the tab in front, unless the person is typing.
void Window::ShowUrl(bool force) {
  if (!edit) return;
  if (editing && !force) return;
  Tab* t = active;
  if (t && t->omniTyped) {  // text left unfinished in this tab
    editing = true;
    typed = t->omniText;
    SetText(this, t->omniText);
    t->omniTyped = false;
    return;
  }
  if (editing && force && inEdit && GetFocus() == edit && t && t->url.empty() && !typed.empty()) return;
  editing = false;
  typed.clear();
  std::wstring u = t ? t->url : L"";
  SetText(this, inEdit ? u : PrettyUrl(u));
  if (inEdit) SendMessageW(edit, EM_SETSEL, 0, -1);
  else SendMessageW(edit, EM_SETSEL, 0, 0);
}

void Window::FocusOmni(bool selectAll) {
  if (full) SetFull(false);
  SetFocus(edit);
  if (selectAll) SendMessageW(edit, EM_SETSEL, 0, -1);
}

void Window::OmniChanged() {
  if (GetWindowLongPtrW(edit, GWLP_USERDATA)) return;
  editing = true;
  typed = EditText();
  ++sugSeq;
  webSug.clear();
  BuildSuggestions();
  std::wstring q = Trim(typed);
  // Ask the search engine for suggestions, as Chrome does; never from an incognito window,
  // and never for something that looks like an address with more than a host in it.
  if (g.set.suggest && !incognito && q.size() > 1 && q.size() < 100 && q.find(L"://") == std::wstring::npos && !(LooksLikeUrl(q) && q.find_first_of(L"/?") != std::wstring::npos)) {
    HWND h = hwnd;
    int seq = sugSeq;
    Background([h, seq, q] {
      static volatile LONG latest = 0;
      InterlockedExchange(&latest, seq);
      Sleep(120);  // wait for a pause in typing
      if (latest != seq) return;
      std::string body;
      if (!HttpGet(L"https://suggestqueries.google.com/complete/search?client=chrome&q=" + UrlEncode(q), body, 200000)) return;
      Json j;
      if (!Json::Parse(Wide(body), j) || j.a.size() < 2) return;
      std::vector<std::wstring> r;
      for (auto& s : j.a[1].a) if (s.IsString() && r.size() < 6) r.push_back(s.s);
      Post([h, seq, r] {
        Window* w = FindWindowOf(h);
        if (!w || w->sugSeq != seq || !w->editing) return;
        w->webSug = r;
        w->BuildSuggestions(true);
      });
    });
  }
}

static std::wstring SearchUrl(const std::wstring& q) { return Replace(g.set.search, L"%s", UrlEncode(q)); }

void Window::BuildSuggestions(bool sameText) {
  const std::wstring q = Trim(typed);
  sug.clear();
  sugSel = -1;
  if (!sameText) completed.clear();
  if (q.empty()) { HideList(); return; }
  std::map<std::wstring, bool> seen;
  auto key = [](const std::wstring& u) { return Lower(PrettyUrl(u)); };
  std::wstring fixed = FixUrl(q);
  if (!fixed.empty()) sug.push_back({Suggestion::Url, q, L"", fixed, 0});
  else sug.push_back({Suggestion::Search, q, g.set.searchName + L" search", SearchUrl(q), 0});
  if (!fixed.empty()) seen[key(fixed)] = true;

  // Finish the address of a site visited before: "git" becomes "github.com".
  const std::wstring lq = Lower(q);
  if (!sameText && q.find(L' ') == std::wstring::npos && !typed.empty() && !iswspace(typed.back())) {
    std::wstring best;
    const Visit* bv = nullptr;
    for (auto* v : profile->history.Search(q, 12)) {
      std::wstring p = Lower(PrettyUrl(v->url));
      if (!Starts(p, lq)) continue;
      size_t sl = p.find(L'/');
      bool wantPath = q.find(L'/') != std::wstring::npos;
      if (!wantPath && sl != std::wstring::npos) p = p.substr(0, sl);
      if (p.size() <= lq.size() && p != lq) continue;
      best = p;
      bv = v;
      break;
    }
    if (bv && !best.empty()) {
      std::wstring scheme = Starts(bv->url, L"http://") ? L"http://" : L"https://";
      std::wstring host = UrlHost(bv->url);
      std::wstring url = scheme + ((Starts(host, L"www.") && !Starts(best, L"www.")) ? L"www." : L"") + best;
      if (q.find(L'/') != std::wstring::npos) url = bv->url;
      bool atEnd = false;
      DWORD a = 0, b = 0;
      SendMessageW(edit, EM_GETSEL, (WPARAM)&a, (LPARAM)&b);
      atEnd = b == typed.size();
      if (atEnd && !deleting && best.size() > lq.size()) {
        SetWindowLongPtrW(edit, GWLP_USERDATA, 1);
        std::wstring shown = typed + best.substr(lq.size());
        if (Trim(typed) == typed) {
          SetWindowTextW(edit, shown.c_str());
          SendMessageW(edit, EM_SETSEL, shown.size(), typed.size());
          completed = {{Suggestion::History, best, bv->title, url, 0}};
        }
        SetWindowLongPtrW(edit, GWLP_USERDATA, 0);
      }
    }
  }
  deleting = false;
  if (!completed.empty()) {
    sug.insert(sug.begin(), completed[0]);
    seen[key(completed[0].url)] = true;
  }

  // Tabs that are already open.
  int tabsN = 0;
  for (auto& w : g.windows) {
    if (w->incognito != incognito || w->profile != profile) continue;
    for (auto& t : w->tabs) {
      if (t.get() == active || t->url.empty() || tabsN >= 2) continue;
      if (Lower(t->title).find(lq) == std::wstring::npos && Lower(PrettyUrl(t->url)).find(lq) == std::wstring::npos) continue;
      if (seen.count(key(t->url))) continue;
      seen[key(t->url)] = true;
      sug.push_back({Suggestion::OpenTab, t->title.empty() ? PrettyUrl(t->url) : t->title, L"Switch to this tab", t->url, t->id});
      ++tabsN;
    }
  }
  int bm = 0;
  profile->bookmarks.ForEach([&](const Bookmark& b) {
    if (bm >= 2 || seen.count(key(b.url))) return;
    if (Lower(b.title).find(lq) == std::wstring::npos && Lower(PrettyUrl(b.url)).find(lq) == std::wstring::npos) return;
    seen[key(b.url)] = true;
    sug.push_back({Suggestion::Bookmark, b.title.empty() ? PrettyUrl(b.url) : b.title, PrettyUrl(b.url), b.url, 0});
    ++bm;
  });
  int hn = 0;
  for (auto* v : profile->history.Search(q, 12)) {
    if (hn >= 4 || seen.count(key(v->url))) continue;
    seen[key(v->url)] = true;
    sug.push_back({Suggestion::History, v->title.empty() ? PrettyUrl(v->url) : v->title, PrettyUrl(v->url), v->url, 0});
    ++hn;
  }
  for (auto& s : webSug) {
    if (sug.size() >= 10) break;
    if (Lower(s) == lq) continue;
    sug.push_back({Suggestion::Search, s, L"", SearchUrl(s), 0});
  }
  // An address can also be a search.
  if (!fixed.empty() && sug.size() < 10) sug.push_back({Suggestion::Search, q, g.set.searchName + L" search", SearchUrl(q), 0});
  sugSel = 0;
  ShowList();
}

void Window::Pick(int i, bool newTab, bool newWindow) {
  if (i < 0 || i >= (int)sug.size()) return;
  Suggestion s = sug[i];
  HideList();
  editing = false;
  typed.clear();
  Tab* t = active;
  if (s.kind == Suggestion::OpenTab) {
    if (Tab* o = TabById(s.tabId)) {
      Window* w = o->win;
      bool drop = t && t->state == TabState::Empty;
      Activate(w, o);
      if (IsIconic(w->hwnd)) ShowWindow(w->hwnd, SW_RESTORE);
      SetForegroundWindow(w->hwnd);
      if (drop) CloseTab(t, false);
      return;
    }
  }
  if (newWindow) NewTab(NewWindow(profile, incognito), s.url, true);
  else if (newTab) NewTab(this, s.url, true, -1, t);
  else if (t) Go(t, s.url, true);
}

void Window::OmniGo(bool newTab, bool addCom, bool newWindow) {
  std::wstring text = Trim(EditText());
  if (text.empty()) return;
  if (addCom && text.find_first_of(L" ./:") == std::wstring::npos) {
    Suggestion s{Suggestion::Url, text, L"", L"https://www." + text + L".com/", 0};
    sug = {s};
    Pick(0, newTab, newWindow);
    return;
  }
  if (editing && sugSel >= 0 && sugSel < (int)sug.size()) { Pick(sugSel, newTab, newWindow); return; }
  std::wstring u = FixUrl(text);
  sug = {{Suggestion::Url, text, L"", u.empty() ? SearchUrl(text) : u, 0}};
  Pick(0, newTab, newWindow);
}

// Keys that belong to the address bar while it has the focus. The rest go to HandleKey.
bool Window::OmniKey(UINT vk) {
  bool ctrl = GetKeyState(VK_CONTROL) < 0, shift = GetKeyState(VK_SHIFT) < 0, alt = GetKeyState(VK_MENU) < 0;
  const bool open = list && IsWindowVisible(list);
  switch (vk) {
    case VK_RETURN: OmniGo(alt, ctrl, shift && !ctrl && !alt); return true;
    case VK_ESCAPE:
      if (open) { HideList(); return true; }
      if (editing) { editing = false; typed.clear(); ShowUrl(true); return true; }
      if (active && active->ctrl) active->ctrl->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
      return true;
    case VK_DOWN: case VK_UP: {
      if (ctrl || alt) return false;
      if (sug.empty() || !editing) return true;
      int n = (int)sug.size();
      if (!open) { ShowList(); return true; }
      sugSel = (sugSel + (vk == VK_DOWN ? 1 : n - 1)) % n;
      const Suggestion& s = sug[sugSel];
      SetText(this, s.kind == Suggestion::Search || sugSel == 0 ? s.text : PrettyUrl(s.url));
      int len = GetWindowTextLengthW(edit);
      SendMessageW(edit, EM_SETSEL, len, len);
      InvalidateRect(list, nullptr, FALSE);
      return true;
    }
    case VK_TAB:
      if (ctrl) return false;
      if (open) return OmniKey(shift ? VK_UP : VK_DOWN);
      if (active && active->ctrl) active->ctrl->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
      return true;
    case VK_DELETE:
      if (shift && !ctrl && open && sugSel >= 0 && sug[sugSel].kind == Suggestion::History) {  // forget this one
        profile->history.Remove(sug[sugSel].url);
        deleting = true;
        SetText(this, typed);
        deleting = true;
        BuildSuggestions();
        return true;
      }
      deleting = true;
      if (ctrl && shift) return false;
      return false;
    case VK_BACK: deleting = true; if (ctrl) { SendMessageW(edit, WM_KEYDOWN, VK_LEFT, 0); SendMessageW(edit, EM_REPLACESEL, TRUE, (LPARAM)L""); return true; } return false;
    case 'A': if (ctrl && !alt) { SendMessageW(edit, EM_SETSEL, 0, -1); return true; } return false;
    case VK_LEFT: case VK_RIGHT: case VK_HOME: case VK_END: return false;
  }
  return false;
}

// ---------------------------------------------------------------- the list

static int RowH(Window* w) { return w->S(36); }

static LRESULT CALLBACK ListProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  Window* w = FindWindowOf(GetWindow(h, GW_OWNER));
  switch (m) {
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
      PAINTSTRUCT ps;
      HDC dc = BeginPaint(h, &ps);
      if (w) {
        RECT r;
        GetClientRect(h, &r);
        HDC md = CreateCompatibleDC(dc);
        HBITMAP b = CreateCompatibleBitmap(dc, r.right, r.bottom);
        HGDIOBJ o = SelectObject(md, b);
        w->PaintList(md);
        BitBlt(dc, 0, 0, r.right, r.bottom, md, 0, 0, SRCCOPY);
        SelectObject(md, o);
        DeleteObject(b);
        DeleteDC(md);
      }
      EndPaint(h, &ps);
      return 0;
    }
    case WM_MOUSEMOVE: if (w) {
      int i = (GET_Y_LPARAM(lp) - w->S(6)) / RowH(w);
      POINT p;  // ignore the "move" Windows sends when the list changes under a still pointer
      GetCursorPos(&p);
      if (p.x == w->listPointer.x && p.y == w->listPointer.y) return 0;
      w->listPointer = p;
      if (i >= 0 && i < (int)w->sug.size() && i != w->sugSel) { w->sugSel = i; InvalidateRect(h, nullptr, FALSE); }
    } return 0;
    case WM_LBUTTONUP: case WM_MBUTTONUP: if (w) {
      int i = (GET_Y_LPARAM(lp) - w->S(6)) / RowH(w);
      if (i >= 0 && i < (int)w->sug.size()) w->Pick(i, m == WM_MBUTTONUP || (wp & MK_CONTROL), wp & MK_SHIFT);
    } return 0;
  }
  return DefWindowProcW(h, m, wp, lp);
}

void Window::ShowList() {
  if (sug.empty() || !inEdit) return;
  static bool reg = false;
  if (!reg) {
    WNDCLASSW c = {};
    c.style = CS_DROPSHADOW;
    c.lpfnWndProc = ListProc;
    c.hInstance = GetModuleHandleW(nullptr);
    c.lpszClassName = kListClass;
    c.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    reg = RegisterClassW(&c);
  }
  if (!list) list = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, kListClass, nullptr, WS_POPUP, 0, 0, 0, 0, hwnd, nullptr, GetModuleHandleW(nullptr), nullptr);
  if (!IsWindowVisible(list)) GetCursorPos(&listPointer);
  RECT p = {};
  for (auto& h : hots) if (h.h == HOmni) p = h.r;
  POINT a = {p.left, p.bottom + S(4)};
  ClientToScreen(hwnd, &a);
  int wd = p.right - p.left, ht = (int)sug.size() * RowH(this) + S(12);
  SetWindowRgn(list, CreateRoundRectRgn(0, 0, wd + 1, ht + 1, S(16), S(16)), FALSE);
  SetWindowPos(list, HWND_TOP, a.x, a.y, wd, ht, SWP_NOACTIVATE | SWP_SHOWWINDOW);
  InvalidateRect(list, nullptr, FALSE);
}
void Window::HideList() { if (list && IsWindowVisible(list)) ShowWindow(list, SW_HIDE); }
