// Last time's tabs. Like Chrome, Feather starts with an empty tab. A small popup under the toolbar offers to open the
// tabs again, and so do Ctrl+Shift+T and the History menu until Feather closes.
#include "app.h"

#include <algorithm>
#include <windowsx.h>

static const wchar_t* kOfferClass = L"FeatherOffer";
static std::wstring File() { return Join(g.dataDir, L"last-session.json"); }

// How many tabs there are to open again, and whether any is more than what the start opens anyway.
static int Count(const Json& a, bool& worth) {
  int n = 0;
  worth = false;
  for (auto& w : a.a) for (auto& t : w[L"tabs"].a) if (std::wstring u = t[L"url"].Str(); !u.empty()) {
    ++n;
    if (std::find(g.set.startPages.begin(), g.set.startPages.end(), u) == g.set.startPages.end()) worth = true;
  }
  return n;
}
int LastTabs() { bool worth; return Count(g.last, worth); }

// At the start, before anything is saved over it. The window opens where it was either way.
void TakeLast() {
  Json a;
  LoadJson(Join(g.dataDir, L"session.json"), a);
  if (!a.a.empty()) g.place = a.a[0];
  if (g.set.reopen) { DeleteFileW(File().c_str()); return; }
  bool worth = false;
  if (Count(a, worth), worth) { g.last = a; SaveJson(File(), a); }
  else LoadJson(File(), g.last);  // the time before, if it hasn't been answered
  if (Count(g.last, worth), !worth) g.last = Json();
}

void ReopenLast(Window* w) {
  Json a = std::move(g.last);
  g.last = Json();
  DeleteFileW(File().c_str());
  for (auto& x : g.windows) x->CloseOffer();
  OpenSession(a, w);
  SaveSession();
}

void ForgetLast(Profile* p) {
  if (!LastTabs()) return;
  auto& v = g.last.a;
  v.erase(std::remove_if(v.begin(), v.end(), [&](const Json& j) { return j[L"profile"].Str() == p->id; }), v.end());
  if (LastTabs()) { SaveJson(File(), g.last); return; }
  g.last = Json();
  DeleteFileW(File().c_str());
  for (auto& x : g.windows) x->CloseOffer();
}

// ---------------------------------------------------------------- the popup

static LRESULT CALLBACK OfferProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  Window* w = FindWindowOf(GetWindow(h, GW_OWNER));
  POINT p = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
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
        w->PaintOffer(md);
        BitBlt(dc, 0, 0, r.right, r.bottom, md, 0, 0, SRCCOPY);
        SelectObject(md, o);
        DeleteObject(b);
        DeleteDC(md);
      }
      EndPaint(h, &ps);
      return 0;
    }
    case WM_MOUSEMOVE: case WM_MOUSELEAVE: if (w) {
      int hot = m == WM_MOUSELEAVE ? 0 : PtInRect(&w->offerYes, p) ? 1 : PtInRect(&w->offerNo, p) ? 2 : 0;
      if (hot != w->offerHot) { w->offerHot = hot; InvalidateRect(h, nullptr, FALSE); }
      TRACKMOUSEEVENT t = {sizeof t, TME_LEAVE, h, 0};
      if (m == WM_MOUSEMOVE) TrackMouseEvent(&t);
    } return 0;
    case WM_LBUTTONUP: if (w) {
      HWND o = w->hwnd;
      if (PtInRect(&w->offerYes, p)) Post([o] { if (Window* w = FindWindowOf(o)) ReopenLast(w); });
      else if (PtInRect(&w->offerNo, p)) Post([o] { DeleteFileW(File().c_str()); if (Window* w = FindWindowOf(o)) w->CloseOffer(); });  // not asked again
    } return 0;
  }
  return DefWindowProcW(h, m, wp, lp);
}

void Window::OfferLast() {
  if (offer || incognito || popup || !LastTabs()) return;
  static bool reg = false;
  if (!reg) {
    WNDCLASSW c = {};
    c.style = CS_DROPSHADOW;
    c.lpfnWndProc = OfferProc;
    c.hInstance = GetModuleHandleW(nullptr);
    c.lpszClassName = kOfferClass;
    c.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    reg = RegisterClassW(&c);
  }
  offer = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, kOfferClass, L"Reopen your tabs?", WS_POPUP, 0, 0, 0, 0, hwnd, nullptr, GetModuleHandleW(nullptr), nullptr);
  offerHot = 0;
  PlaceOffer();
}

void Window::PlaceOffer() {
  if (!offer) return;
  if (full || IsIconic(hwnd)) { ShowWindow(offer, SW_HIDE); return; }
  RECT c;
  GetClientRect(hwnd, &c);
  const int w = S(316), h = S(122);
  POINT a = {std::max(S(4), (int)c.right - w - S(10)), StripH() + ToolH() + S(4)};
  ClientToScreen(hwnd, &a);
  offerYes = {w - S(16) - S(88), h - S(14) - S(32), w - S(16), h - S(14)};
  offerNo = {w - S(10) - S(28), S(8), w - S(10), S(36)};
  SetWindowRgn(offer, CreateRoundRectRgn(0, 0, w + 1, h + 1, S(16), S(16)), FALSE);
  SetWindowPos(offer, nullptr, a.x, a.y, w, h, SWP_NOACTIVATE | SWP_NOZORDER | SWP_SHOWWINDOW);
  InvalidateRect(offer, nullptr, FALSE);
}

void Window::CloseOffer() {
  if (HWND h = offer) { offer = nullptr; DestroyWindow(h); }
}
