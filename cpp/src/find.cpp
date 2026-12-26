// The find bar: a strip under the toolbar. The engine does the searching and marks what it finds. Its own find
// bar isn't used because, while that has the focus, the browser's shortcuts don't reach us.
#include "app.h"

static ComPtr<ICoreWebView2Find> FinderOf(Tab* t) {
  ComPtr<ICoreWebView2_28> w;
  ComPtr<ICoreWebView2Find> f;
  if (t && t->web && SUCCEEDED(t->web.As(&w))) w->get_Find(&f);
  return f;
}

static std::wstring TextOf(HWND edit) {
  std::wstring s(GetWindowTextLengthW(edit) + 1, 0);
  s.resize(GetWindowTextW(edit, &s[0], (int)s.size()));
  return s;
}

static LRESULT CALLBACK FindEditProc(HWND h, UINT m, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR) {
  if (m == WM_CHAR && (wp == L'\r' || wp == L'\n' || wp == 27 || wp == L'\t' || wp == 127)) return 0;  // no beep
  if (m == WM_NCDESTROY) RemoveWindowSubclass(h, FindEditProc, 1);
  return DefSubclassProc(h, m, wp, lp);
}

// Opens the bar (dir 0) or goes to the next or previous match. False when the engine is too old to be asked;
// its own find bar then opens as usual.
bool Window::Find(int dir) {
  if (!FinderOf(active)) return false;
  if (!finding || !dir) {
    if (!findEdit) {
      findEdit = CreateWindowExW(0, L"EDIT", nullptr, WS_CHILD | ES_AUTOHSCROLL, 0, 0, 10, 10, hwnd, (HMENU)2, GetModuleHandleW(nullptr), nullptr);
      SendMessageW(findEdit, EM_LIMITTEXT, 1000, 0);
      SendMessageW(findEdit, WM_SETFONT, (WPARAM)fontEdit, FALSE);
      SetWindowSubclass(findEdit, FindEditProc, 1, 0);
    }
    const bool fresh = !finding;
    finding = true;
    findCount = findAt = 0;
    Layout();
    Redraw(true);
    SetFocus(findEdit);
    SendMessageW(findEdit, EM_SETSEL, 0, -1);
    if (fresh) FindChanged();
    return true;
  }
  if (auto f = FinderOf(active)) { if (dir > 0) f->FindNext(); else f->FindPrevious(); }
  return true;
}

void Window::FindChanged() {
  auto f = FinderOf(active);
  if (!finding || !f) return;
  std::wstring term = TextOf(findEdit);
  ComPtr<ICoreWebView2Environment15> e;
  ComPtr<ICoreWebView2FindOptions> o;
  if (term.empty()) { f->Stop(); findCount = findAt = 0; Redraw(); return; }
  if (!g.env || FAILED(g.env.As(&e)) || FAILED(e->CreateFindOptions(&o))) return;
  o->put_FindTerm(term.c_str());
  o->put_SuppressDefaultFindDialog(TRUE);
  o->put_ShouldHighlightAllMatches(TRUE);
  const int id = active->id;
  f->Start(o.Get(), Cb<ICoreWebView2FindStartCompletedHandler>([id](HRESULT) { FindCounted(id); }).Get());
}

void FindCounted(int tab) {
  Tab* t = TabById(tab);
  if (!t || t->win->active != t || !t->win->finding) return;
  INT32 n = 0, at = 0;
  if (auto f = FinderOf(t)) { f->get_MatchCount(&n); f->get_ActiveMatchIndex(&at); }
  t->win->findCount = n;
  t->win->findAt = at;
  t->win->Redraw();
}

void WireFind(Tab* t) {
  auto f = FinderOf(t);
  if (!f) return;
  const int id = t->id;
  EventRegistrationToken k;
  f->add_MatchCountChanged(Cb<ICoreWebView2FindMatchCountChangedEventHandler>([id](ICoreWebView2Find*, IUnknown*) { FindCounted(id); }).Get(), &k);
  f->add_ActiveMatchIndexChanged(Cb<ICoreWebView2FindActiveMatchIndexChangedEventHandler>([id](ICoreWebView2Find*, IUnknown*) { FindCounted(id); }).Get(), &k);
}

void Window::CloseFind() {
  if (!finding) return;
  finding = false;
  if (auto f = FinderOf(active)) f->Stop();
  const bool had = GetFocus() == findEdit;
  Layout();
  Redraw(true);
  if (had) SetFocus(hwnd);  // which hands it on to the page
}

// Keys that belong to the find bar while it has the focus.
bool Window::FindKey(UINT vk) {
  const bool shift = GetKeyState(VK_SHIFT) < 0, ctrl = GetKeyState(VK_CONTROL) < 0, alt = GetKeyState(VK_MENU) < 0;
  if (alt) return false;
  if (vk == VK_ESCAPE) CloseFind();
  else if (vk == VK_RETURN) Find(shift ? -1 : 1);
  else if (vk == 'A' && ctrl) SendMessageW(findEdit, EM_SETSEL, 0, -1);
  else return false;
  return true;
}
