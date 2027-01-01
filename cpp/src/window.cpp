// The browser window: tab strip, toolbar, bookmarks bar and new tab page, all drawn natively.
#include "app.h"

#include <dwmapi.h>
#include <shellapi.h>
#include <windowsx.h>
#include <algorithm>
using std::max;
using std::min;
#include <gdiplus.h>

using namespace Gdiplus;

static const wchar_t kClass[] = L"FeatherWindow";
static const UINT_PTR kToast = 7;

static Color C(COLORREF c, BYTE a = 255) { return Color(a, GetRValue(c), GetGValue(c), GetBValue(c)); }

static void RoundPath(GraphicsPath& p, const RECT& r, float rad, bool topOnly = false) {
  float x = (float)r.left, y = (float)r.top, w = (float)(r.right - r.left), h = (float)(r.bottom - r.top), d = min(rad * 2, min(w, h));
  p.AddArc(x, y, d, d, 180, 90);
  p.AddArc(x + w - d, y, d, d, 270, 90);
  if (topOnly) { p.AddLine(x + w, y + h, x, y + h); }
  else { p.AddArc(x + w - d, y + h - d, d, d, 0, 90); p.AddArc(x, y + h - d, d, d, 90, 90); }
  p.CloseFigure();
}
static void Round(Graphics& gr, const RECT& r, float rad, COLORREF c, bool topOnly = false) {
  if (r.right <= r.left || r.bottom <= r.top) return;
  GraphicsPath p;
  RoundPath(p, r, rad, topOnly);
  SolidBrush b(C(c));
  gr.FillPath(&b, &p);
}
static void Fill(HDC dc, const RECT& r, COLORREF c) {
  SetDCBrushColor(dc, c);
  FillRect(dc, &r, (HBRUSH)GetStockObject(DC_BRUSH));
}
static void Text(HDC dc, const std::wstring& s, RECT r, COLORREF c, HFONT f, UINT fl = DT_LEFT) {
  SetTextColor(dc, c);
  SetBkMode(dc, TRANSPARENT);
  HGDIOBJ o = SelectObject(dc, f);
  DrawTextW(dc, s.c_str(), (int)s.size(), &r, fl | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
  SelectObject(dc, o);
}
static int TextW(HDC dc, const std::wstring& s, HFONT f) {
  HGDIOBJ o = SelectObject(dc, f);
  SIZE z = {};
  GetTextExtentPoint32W(dc, s.c_str(), (int)s.size(), &z);
  SelectObject(dc, o);
  return z.cx;
}
static void Picture(HDC dc, HBITMAP b, int x, int y, int size, BYTE alpha = 255) {
  BITMAP bm;
  if (!b || !GetObjectW(b, sizeof bm, &bm)) return;
  HDC m = CreateCompatibleDC(dc);
  HGDIOBJ o = SelectObject(m, b);
  SetStretchBltMode(dc, HALFTONE);
  BLENDFUNCTION f = {AC_SRC_OVER, 0, alpha, AC_SRC_ALPHA};
  AlphaBlend(dc, x, y, size, size, m, 0, 0, bm.bmWidth, bm.bmHeight, f);
  SelectObject(m, o);
  DeleteDC(m);
}

// Icons drawn as strokes on a 16x16 grid, so they're sharp at any scaling and need no icon font.
enum Ic { IcBack, IcForward, IcReload, IcStop, IcHome, IcStar, IcStarFull, IcKey, IcShield, IcShieldOff, IcPuzzle, IcDots, IcPlus, IcClose, IcMin, IcMax, IcRestore, IcSound, IcMute, IcSearch, IcLock, IcWarn, IcPage, IcGhost, IcMoon, IcFolder, IcMore, IcFeather, IcClock };
static void Icon(Graphics& gr, Ic ic, RECT r, float size, COLORREF c, float w = 1.5f) {
  float k = size / 16.f, x = (r.left + r.right) / 2.f - size / 2, y = (r.top + r.bottom) / 2.f - size / 2;
  Pen p(C(c), w * k);
  p.SetStartCap(LineCapRound);
  p.SetEndCap(LineCapRound);
  p.SetLineJoin(LineJoinRound);
  SolidBrush b(C(c));
  auto L = [&](float a, float bb, float cc, float d) { gr.DrawLine(&p, x + a * k, y + bb * k, x + cc * k, y + d * k); };
  auto Poly = [&](std::initializer_list<PointF> pts, bool fill, bool close = true) {
    std::vector<PointF> v;
    for (auto q : pts) v.emplace_back(x + q.X * k, y + q.Y * k);
    if (fill) gr.FillPolygon(&b, v.data(), (INT)v.size());
    else if (close) gr.DrawPolygon(&p, v.data(), (INT)v.size());
    else gr.DrawLines(&p, v.data(), (INT)v.size());
  };
  auto Arc = [&](float a, float bb, float s, float st, float sw) { gr.DrawArc(&p, x + a * k, y + bb * k, s * k, s * k, st, sw); };
  switch (ic) {
    case IcBack: L(3, 8, 13, 8); Poly({{7.5f, 3.5f}, {3, 8}, {7.5f, 12.5f}}, false, false); break;
    case IcForward: L(3, 8, 13, 8); Poly({{8.5f, 3.5f}, {13, 8}, {8.5f, 12.5f}}, false, false); break;
    case IcReload: Arc(2.5f, 2.5f, 11, -40, -285); Poly({{13.2f, 1.8f}, {13.2f, 5.6f}, {9.4f, 5.6f}}, false, false); break;
    case IcStop: L(3.5f, 3.5f, 12.5f, 12.5f); L(12.5f, 3.5f, 3.5f, 12.5f); break;
    case IcHome: Poly({{2.5f, 7.5f}, {8, 2.5f}, {13.5f, 7.5f}}, false, false); Poly({{4, 7}, {4, 13.5f}, {12, 13.5f}, {12, 7}}, false, false); break;
    case IcStar: case IcStarFull:
      Poly({{8, 1.6f}, {9.9f, 5.8f}, {14.4f, 6.2f}, {11, 9.2f}, {12, 13.7f}, {8, 11.3f}, {4, 13.7f}, {5, 9.2f}, {1.6f, 6.2f}, {6.1f, 5.8f}}, ic == IcStarFull);
      break;
    case IcKey: gr.DrawEllipse(&p, x + 1.8f * k, y + 5 * k, 6 * k, 6 * k); L(7.8f, 8, 14.2f, 8); L(14.2f, 8, 14.2f, 11); L(11.4f, 8, 11.4f, 10.4f); break;
    case IcShield: case IcShieldOff:
      Poly({{8, 1.6f}, {13.4f, 3.6f}, {13.4f, 8.2f}, {11.6f, 11.8f}, {8, 14.4f}, {4.4f, 11.8f}, {2.6f, 8.2f}, {2.6f, 3.6f}}, false);
      if (ic == IcShield) Poly({{5.6f, 7.8f}, {7.4f, 9.6f}, {10.6f, 6}}, false, false);
      else L(2, 14, 14, 2);
      break;
    case IcPuzzle:
      Poly({{2.5f, 5}, {6, 5}, {6, 3.6f}, {7.2f, 2.4f}, {8.4f, 3.6f}, {8.4f, 5}, {12, 5}, {12, 8}, {13.2f, 8}, {14.3f, 9.2f}, {13.2f, 10.4f}, {12, 10.4f}, {12, 14}, {2.5f, 14}}, false);
      break;
    case IcDots: for (float q : {3.f, 8.f, 13.f}) gr.FillEllipse(&b, x + 6.6f * k, y + (q - 1.4f) * k, 2.8f * k, 2.8f * k); break;
    case IcMore: Poly({{4, 4}, {8, 8}, {4, 12}}, false, false); Poly({{8.5f, 4}, {12.5f, 8}, {8.5f, 12}}, false, false); break;
    case IcPlus: L(8, 3, 8, 13); L(3, 8, 13, 8); break;
    case IcClose: L(4.5f, 4.5f, 11.5f, 11.5f); L(11.5f, 4.5f, 4.5f, 11.5f); break;
    case IcMin: L(3.5f, 8, 12.5f, 8); break;
    case IcMax: Poly({{3.8f, 3.8f}, {12.2f, 3.8f}, {12.2f, 12.2f}, {3.8f, 12.2f}}, false); break;
    case IcRestore: Poly({{3.5f, 5.8f}, {10.2f, 5.8f}, {10.2f, 12.5f}, {3.5f, 12.5f}}, false); Poly({{5.8f, 5.5f}, {5.8f, 3.5f}, {12.5f, 3.5f}, {12.5f, 10.2f}, {10.5f, 10.2f}}, false, false); break;
    case IcSound: case IcMute:
      Poly({{2.5f, 6}, {5, 6}, {8.5f, 3}, {8.5f, 13}, {5, 10}, {2.5f, 10}}, true);
      if (ic == IcSound) { Arc(7, 5, 6, -50, 100); } else { L(10.5f, 6, 14, 10); L(14, 6, 10.5f, 10); }
      break;
    case IcSearch: gr.DrawEllipse(&p, x + 2.5f * k, y + 2.5f * k, 8 * k, 8 * k); L(9.6f, 9.6f, 13.5f, 13.5f); break;
    case IcLock: gr.DrawRectangle(&p, x + 3.5f * k, y + 7 * k, 9 * k, 6.5f * k); Arc(5, 2.5f, 6, 180, 180); L(5, 5.5f, 5, 7); L(11, 5.5f, 11, 7); break;
    case IcWarn: Poly({{8, 2}, {14.5f, 13.5f}, {1.5f, 13.5f}}, false); L(8, 6.5f, 8, 9.5f); gr.FillEllipse(&b, x + 7.2f * k, y + 11 * k, 1.6f * k, 1.6f * k); break;
    case IcPage: Poly({{4, 2}, {9.5f, 2}, {12.5f, 5}, {12.5f, 14}, {4, 14}}, false); Poly({{9.3f, 2.2f}, {9.3f, 5.2f}, {12.3f, 5.2f}}, false, false); break;
    case IcGhost: L(2, 7.5f, 14, 7.5f); Poly({{4, 7.3f}, {5, 3}, {11, 3}, {12, 7.3f}}, false, false); gr.DrawEllipse(&p, x + 2.7f * k, y + 9.3f * k, 4 * k, 4 * k); gr.DrawEllipse(&p, x + 9.3f * k, y + 9.3f * k, 4 * k, 4 * k); L(6.7f, 11, 9.3f, 11); break;
    case IcMoon: {
      GraphicsPath m;
      m.AddArc(x + 3 * k, y + 3 * k, 10 * k, 10 * k, 60, 240);
      m.AddArc(x + 6.2f * k, y + 2.6f * k, 8 * k, 8 * k, 270, -180);
      m.CloseFigure();
      gr.FillPath(&b, &m);
      break;
    }
    case IcFolder: Poly({{2, 4}, {6.3f, 4}, {7.8f, 5.6f}, {14, 5.6f}, {14, 13}, {2, 13}}, false); break;
    case IcFeather: {
      GraphicsPath f;
      PointF q[] = {{2.5f, 13.5f}, {3.5f, 6}, {8, 2}, {13.5f, 2.2f}, {13.8f, 8}, {9.5f, 12}, {4.6f, 11.6f}};
      for (auto& e : q) { e.X = x + e.X * k; e.Y = y + e.Y * k; }
      f.AddBezier(q[0], q[1], q[2], q[3]);
      f.AddBezier(q[3], q[4], q[5], q[6]);
      f.CloseFigure();
      gr.FillPath(&b, &f);
      break;
    }
    case IcClock: gr.DrawEllipse(&p, x + 2.5f * k, y + 2.5f * k, 11 * k, 11 * k); Poly({{8, 5}, {8, 8.3f}, {10.3f, 9.6f}}, false, false); break;
  }
}

static COLORREF ProfileColor(int i) {
  static const COLORREF c[] = {RGB(11, 122, 108), RGB(196, 86, 44), RGB(92, 82, 184), RGB(181, 52, 104), RGB(48, 112, 190), RGB(120, 128, 40)};
  return c[((i % 6) + 6) % 6];
}
static std::wstring MemText(size_t mb) { return mb >= 1024 ? Fmt(L"%.1f GB", mb / 1024.0) : Fmt(L"%d MB", (int)mb); }

// ---------------------------------------------------------------- sizes

int Window::Index(const Tab* t) const {
  for (size_t i = 0; i < tabs.size(); ++i) if (tabs[i].get() == t) return (int)i;
  return -1;
}
int Window::StripH() const { return popup ? S(34) : S(40); }
int Window::ToolH() const { return popup ? S(36) : S(44); }
int Window::BarH() const {
  if (popup) return 0;
  bool show = g.set.bookmarksBar || (active && active->state == TabState::Empty && !profile->bookmarks.bar.kids.empty());
  return show ? S(32) : 0;
}
RECT Window::Content() const {
  RECT r;
  GetClientRect(hwnd, &r);
  r.top = min((LONG)TopH(), r.bottom);
  return r;
}

void Window::Fonts() {
  for (HFONT* f : {&font, &fontBold, &fontSmall, &fontBig, &fontEdit}) if (*f) { DeleteObject(*f); *f = nullptr; }
  auto mk = [&](int px, int weight) { return CreateFontW(-S(px), 0, 0, 0, weight, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI"); };
  font = mk(12, FW_NORMAL);
  fontBold = mk(12, FW_SEMIBOLD);
  fontSmall = mk(11, FW_NORMAL);
  fontBig = mk(30, FW_SEMIBOLD);
  fontEdit = mk(14, FW_NORMAL);
  for (HWND h : {edit, findEdit}) if (h) SendMessageW(h, WM_SETFONT, (WPARAM)fontEdit, TRUE);
}
void Window::Colors() {
  bool dark = g.set.theme == 2 || (g.set.theme == 0 && SystemDark());
  th = MakeTheme(dark, incognito);
  BOOL d = th.dark;
  if (hwnd) DwmSetWindowAttribute(hwnd, 20 /* dark title bar */, &d, sizeof d);
  for (HWND h : {edit, findEdit}) if (h) InvalidateRect(h, nullptr, TRUE);
}

void Window::Redraw(bool all) {
  if (!hwnd) return;
  RECT r;
  GetClientRect(hwnd, &r);
  if (!all && !(active && (active->state == TabState::Empty || active->crashed))) r.bottom = TopH();
  InvalidateRect(hwnd, &r, FALSE);
}

// ---------------------------------------------------------------- layout and drawing (one pass, so they can't disagree)

void Window::Layout() {
  if (!hwnd) return;
  RECT c = Content();
  for (auto& t : tabs)
    if (t->ctrl && t.get() == active) {
      RECT o;
      t->ctrl->get_Bounds(&o);
      if (!EqualRect(&o, &c)) t->ctrl->put_Bounds(c);
    }
  RECT all;
  GetClientRect(hwnd, &all);
  // The address box; Paint() draws the rounded field around it.
  HDC dc = GetDC(hwnd);
  HDC m = CreateCompatibleDC(dc);
  HBITMAP b = CreateCompatibleBitmap(dc, 1, 1);
  HGDIOBJ o = SelectObject(m, b);
  Paint(m);  // refreshes `hots`
  SelectObject(m, o);
  DeleteObject(b);
  DeleteDC(m);
  ReleaseDC(hwnd, dc);
  RECT pill = {};
  for (auto& h : hots) if (h.h == HOmni) pill = h.r;
  if (full || pill.right <= pill.left) ShowWindow(edit, SW_HIDE);
  else {
    int h = S(20), x = pill.left + S(34);
    int w = max(10, addressEnd - x - S(6));
    int y = pill.top + (pill.bottom - pill.top - h) / 2;
    SetWindowPos(edit, nullptr, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
  }
  if (finding) {
    const int y = TopH() - FindH(), w = min(S(280), (int)all.right - S(150));
    SetWindowPos(findEdit, nullptr, S(42), y + S(10), max(10, w - S(98)), S(20), SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
  } else if (findEdit) ShowWindow(findEdit, SW_HIDE);
  if (list && IsWindowVisible(list)) ShowList();
  PlaceOffer();
}

void Window::Paint(HDC dc) {
  hots.clear();
  RECT all;
  GetClientRect(hwnd, &all);
  const int W = all.right;
  auto isHot = [&](Hit h, int i = -1) { return hot == h && (i < 0 || hotI == i) && (down == HNone || down == h); };
  if (full) {
    RECT c = Content();
    if (active && active->crashed) PaintCrash(dc, c);
    else if (active && active->state == TabState::Empty) PaintNtp(dc, c);
    else Fill(dc, c, th.page);
    PaintFind(dc);
    return;
  }
  Graphics gr(dc);
  gr.SetSmoothingMode(SmoothingModeAntiAlias);
  gr.SetPixelOffsetMode(PixelOffsetModeHalf);

  // ---- tab strip
  const int sh = StripH();
  Fill(dc, {0, 0, W, sh}, th.frame);
  const int bw = S(46);
  RECT rc = {W - bw, 0, W, sh - S(2)}, rm = {W - 2 * bw, 0, W - bw, sh - S(2)}, rn = {W - 3 * bw, 0, W - 2 * bw, sh - S(2)};
  if (isHot(HClose)) Fill(dc, rc, RGB(196, 43, 28));
  if (isHot(HMax)) Fill(dc, rm, th.hover);
  if (isHot(HMin)) Fill(dc, rn, th.hover);
  Icon(gr, IcClose, rc, (float)S(16), isHot(HClose) ? RGB(255, 255, 255) : th.text, 1.1f);
  Icon(gr, IsZoomed(hwnd) ? IcRestore : IcMax, rm, (float)S(16), th.text, 1.1f);
  Icon(gr, IcMin, rn, (float)S(16), th.text, 1.1f);
  hots.push_back({rc, HClose, 0});
  hots.push_back({rm, HMax, 0});
  hots.push_back({rn, HMin, 0});

  int x0 = S(8);
  if (popup) {
    RECT tr = {S(14), 0, W - 3 * bw - S(8), sh};
    Text(dc, active && !active->title.empty() ? active->title : std::wstring(APP_NAME), tr, th.text, font);
  } else {
    if (incognito) { RECT gi = {x0, 0, x0 + S(26), sh}; Icon(gr, IcGhost, gi, (float)S(18), th.accent, 1.3f); x0 += S(32); }
    const int n = (int)tabs.size(), pw = S(42), right = W - 3 * bw - S(12), plus = S(32);
    int pins = 0;
    for (auto& t : tabs) pins += t->pinned;
    int room = right - x0 - plus - pins * pw;
    tabW = n > pins ? max(S(46), min(S(236), room / (n - pins))) : S(236);
    int total = pins * pw + (n - pins) * tabW, vis = right - x0 - plus;
    if (active) {  // keep the tab in front in view when there are more than fit
      int ax = 0;
      for (auto& t : tabs) { if (t.get() == active) break; ax += t->pinned ? pw : tabW; }
      if (!dragging && total > vis && hot != HTab) {
        if (ax - tabScroll < 0) tabScroll = ax;
        if (ax + tabW - tabScroll > vis) tabScroll = ax + tabW - vis;
      }
    }
    tabScroll = max(0, min(tabScroll, total - vis));
    Region oldClip;
    gr.GetClip(&oldClip);
    HRGN rg = CreateRectRgn(x0, 0, x0 + vis, sh);
    SelectClipRgn(dc, rg);
    gr.SetClip(Rect(x0, 0, vis, sh));
    int x = x0 - tabScroll;
    auto drawTab = [&](int i, int tx, bool floating) {
      Tab* t = tabs[i].get();
      const int tw = t->pinned ? pw : tabW;
      RECT r = {tx, 0, tx + tw - S(2), sh};  // up to the edge, so that a pointer pushed to the top of the screen hits it
      const bool act = t == active, h = isHot(HTab, i) || isHot(HTabClose, i) || isHot(HTabSound, i);
      if (act) Round(gr, r, (float)S(9), th.toolbar, true);
      else if (h || floating) { RECT q = {r.left + S(2), r.top + S(2), r.right - S(2), r.bottom - S(4)}; Round(gr, q, (float)S(7), th.tabHover); }
      else if (i + 1 < n && tabs[i + 1].get() != active && !(hot == HTab && hotI == i + 1)) Fill(dc, {r.right - S(1), r.top + S(9), r.right, r.bottom - S(10)}, th.dark ? th.line : RGB(172, 186, 183));
      const bool resting = t->state == TabState::Asleep || t->state == TabState::Freed;
      const bool small = tw < S(76);
      int ix = t->pinned ? r.left + (tw - S(2) - S(16)) / 2 : r.left + S(11), iy = r.top + (r.bottom - r.top - S(16)) / 2;
      const bool showClose = !t->pinned && (act || (h && !small) || tw > S(110));
      if (small && act && !t->pinned) ix = -1000;  // only room for the close button
      RECT ir = {ix, iy, ix + S(16), iy + S(16)};
      if (t->loading) {
        Pen p1(C(th.line), (float)S(2)), p2(C(th.accent), (float)S(2));
        gr.DrawEllipse(&p1, ix + S(1), iy + S(1), S(13), S(13));
        gr.DrawArc(&p2, ix + S(1), iy + S(1), S(13), S(13), (REAL)((GetTickCount64() / 3) % 360), 110);
      } else if (t->state == TabState::Empty) Icon(gr, IcFeather, ir, (float)S(15), th.accent);
      else if (IsOwnPage(t->url)) Icon(gr, IcFeather, ir, (float)S(15), th.accent);
      else if (t->icon) Picture(dc, t->icon, ix, iy, S(16), resting && !act ? 130 : 255);
      else Icon(gr, IcPage, ir, (float)S(15), th.dim, 1.2f);
      int tr = r.right - S(10);
      if (showClose) {
        RECT cr = {r.right - S(27), iy - S(2), r.right - S(7), iy + S(18)};
        if (isHot(HTabClose, i)) Round(gr, cr, (float)S(10), th.hover);
        Icon(gr, IcClose, cr, (float)S(14), act ? th.text : th.dim, 1.3f);
        hots.push_back({cr, HTabClose, i});
        tr = cr.left - S(2);
      }
      if ((t->audible || t->muted) && !small) {
        RECT ar = {tr - S(20), iy - S(2), tr, iy + S(18)};
        if (t->pinned) ar = {r.right - S(16), r.top + S(2), r.right - S(2), r.top + S(16)};
        if (isHot(HTabSound, i)) Round(gr, ar, (float)S(4), th.hover);
        Icon(gr, t->muted ? IcMute : IcSound, ar, (float)(t->pinned ? S(11) : S(14)), th.dim);
        if (!t->pinned) { hots.push_back({ar, HTabSound, i}); tr = ar.left - S(2); }
      }
      if (!t->pinned && tw > S(60) && !(small && act)) {
        RECT lr = {ix + S(24), r.top, tr, r.bottom};
        std::wstring s = !t->title.empty() ? t->title : t->url.empty() ? L"New tab" : PrettyUrl(t->url);
        Text(dc, s, lr, act ? th.text : resting ? th.dim : th.text, font);
      }
      hots.push_back({r, HTab, i});
    };
    int dragI = dragging ? downI : -1, dx = 0;
    for (int i = 0; i < n; ++i) {
      if (i == dragI) dx = x; else drawTab(i, x, false);
      x += tabs[i]->pinned ? pw : tabW;
    }
    if (dragI >= 0 && dragI < n) drawTab(dragI, max(x0 - tabScroll, min(dragX, x0 - tabScroll + total - tabW)), true), (void)dx;
    SelectClipRgn(dc, nullptr);
    DeleteObject(rg);
    gr.SetClip(&oldClip);
    int px = min(x, x0 + vis) + S(3);
    RECT pr = {px, S(6), px + S(28), S(34)};
    if (isHot(HNewTab)) Round(gr, pr, (float)S(14), th.hover);
    Icon(gr, IcPlus, pr, (float)S(15), th.text, 1.4f);
    hots.push_back({{pr.left, 0, pr.right, sh}, HNewTab, 0});
  }

  // ---- toolbar
  const int ty = sh, thh = ToolH();
  Fill(dc, {0, ty, W, ty + thh + BarH()}, th.toolbar);
  int x = S(8);
  auto button = [&](Hit h, Ic ic, bool on, int i = 0) {
    RECT r = {x, ty + (thh - S(32)) / 2, x + S(32), ty + (thh - S(32)) / 2 + S(32)};
    if (on && isHot(h, i)) Round(gr, r, (float)S(16), th.hover);
    COLORREF c = on ? th.text : (th.dark ? RGB(96, 102, 106) : RGB(184, 192, 190));
    Icon(gr, ic, r, (float)S(17), c, 1.45f);
    hots.push_back({r, on ? h : HNone, i});
    x += S(34);
  };
  BOOL cb = FALSE, cf = FALSE;
  if (active) {
    if (active->web) { active->web->get_CanGoBack(&cb); active->web->get_CanGoForward(&cf); }
    cb = cb || !active->back.empty();
    cf = cf || !active->forward.empty();
  }
  if (!popup) {
    button(HBack, IcBack, cb);
    button(HForward, IcForward, cf);
    button(HReload, active && active->loading ? IcStop : IcReload, active && active->state != TabState::Empty);
    if (g.set.homeButton) button(HHome, IcHome, true);
  }
  int rx = W - S(8);
  auto rbutton = [&](Hit h, int i, int w) { RECT r = {rx - w, ty + (thh - S(32)) / 2, rx, ty + (thh - S(32)) / 2 + S(32)}; if (isHot(h, i)) Round(gr, r, (float)S(16), th.hover); hots.push_back({r, h, i}); rx -= w + S(2); return r; };
  if (!popup) {
    RECT r = rbutton(HMenu, 0, S(32));
    Icon(gr, IcDots, r, (float)S(17), th.text);
    r = rbutton(HAvatar, 0, S(32));
    if (incognito) Icon(gr, IcGhost, r, (float)S(19), th.accent, 1.2f);
    else {
      RECT q = {r.left + S(5), r.top + S(5), r.right - S(5), r.bottom - S(5)};
      Round(gr, q, (float)S(11), ProfileColor(profile->color));
      std::wstring ini = profile->name.empty() ? L"?" : profile->name.substr(0, 1);
      CharUpperBuffW(&ini[0], 1);
      Text(dc, ini, q, RGB(255, 255, 255), fontBold, DT_CENTER);
    }
    if (g.set.showMemory && g.memoryMb && W > S(620)) {
      std::wstring m = MemText(g.memoryMb);
      r = rbutton(HMemory, 0, TextW(dc, m, fontSmall) + S(16));
      Text(dc, m, r, th.dim, fontSmall, DT_CENTER);
    }
    if (!incognito) {
      r = rbutton(HPuzzle, 0, S(32));
      Icon(gr, IcPuzzle, r, (float)S(17), th.text, 1.3f);
      for (int i = (int)profile->exts.size(); i-- > 0;) {
        ExtInfo& e = profile->exts[i];
        if (!e.pinned || !e.enabled || rx < S(460)) continue;
        r = rbutton(HExt, i, S(32));
        if (e.bmp) Picture(dc, e.bmp, r.left + S(7), r.top + S(7), S(18));
        else Text(dc, e.name.substr(0, 1), r, th.text, fontBold, DT_CENTER);
      }
    }
  }
  // ---- address bar
  RECT pill = {x + S(2), ty + (thh - S(34)) / 2, rx - S(4), ty + (thh - S(34)) / 2 + S(34)};
  if (popup) pill = {S(8), ty + S(2), W - S(8), ty + S(32)};
  const bool ntp = active && active->state == TabState::Empty;
  RECT inner = pill;
  if (inEdit) { Round(gr, pill, (float)S(17), th.accent); InflateRect(&inner, -S(2), -S(2)); Round(gr, inner, (float)S(15), th.dark ? th.pill : RGB(255, 255, 255)); }
  else Round(gr, pill, (float)S(17), isHot(HOmni) ? th.pillHover : th.pill);
  RECT lr = {pill.left + S(4), pill.top, pill.left + S(32), pill.bottom};
  std::wstring sch = active ? UrlScheme(active->url) : L"";
  if (ntp || editing) Icon(gr, IcSearch, lr, (float)S(15), th.dim, 1.4f);
  else if (sch == L"https") Icon(gr, IcLock, lr, (float)S(14), th.dim, 1.4f);
  else if (sch == L"http" && UrlHost(active->url) != L"localhost" && !Starts(UrlHost(active->url), L"127.")) Icon(gr, IcWarn, lr, (float)S(15), th.danger, 1.3f);
  else if (sch == L"feather") Icon(gr, IcFeather, lr, (float)S(15), th.accent);
  else Icon(gr, IcPage, lr, (float)S(14), th.dim, 1.3f);
  int px = pill.right - S(4);
  if (!popup && active && !active->url.empty()) {
    RECT r = {px - S(28), pill.top + S(3), px, pill.bottom - S(3)};
    if (isHot(HStar)) Round(gr, r, (float)S(14), th.hover);
    bool saved = profile->bookmarks.FindUrl(active->url) != nullptr;
    Icon(gr, saved ? IcStarFull : IcStar, r, (float)S(16), saved ? th.accent : th.dim, 1.3f);
    hots.push_back({r, HStar, 0});
    px = r.left - S(4);
    if (!incognito && HasLogin(profile, active->url)) {
      RECT q = {px - S(28), r.top, px, r.bottom};
      if (isHot(HKey)) Round(gr, q, (float)S(14), th.hover);
      Icon(gr, IcKey, q, (float)S(16), th.accent, 1.4f);
      hots.push_back({q, HKey, 0});
      px = q.left - S(4);
    }
    std::wstring id = incognito ? L"" : StoreId(active->url);
    if (!id.empty()) {
      bool have = profile->Ext(id) != nullptr;
      std::wstring s = have ? L"Added to Feather" : L"Add to Feather";
      int w = TextW(dc, s, fontBold) + S(24);
      RECT q = {px - w, pill.top + S(4), px, pill.bottom - S(4)};
      Round(gr, q, (float)S(13), have ? th.hover : th.accent);
      Text(dc, s, q, have ? th.dim : (th.dark ? RGB(15, 30, 28) : RGB(255, 255, 255)), fontBold, DT_CENTER);
      hots.push_back({q, have ? HNone : HStore, 0});
      px = q.left;
    } else if (g.set.adblock && !incognito && (sch == L"http" || sch == L"https")) {
      RECT q = {px - S(28), r.top, px, r.bottom};
      if (isHot(HShield)) Round(gr, q, (float)S(14), th.hover);
      const bool off = AdsAllowed(active->url);
      Icon(gr, off ? IcShieldOff : IcShield, q, (float)S(16), off ? th.dim : th.accent, 1.3f);
      hots.push_back({q, HShield, 0});
      px = q.left;
    }
  }
  addressEnd = px;
  hots.push_back({lr, HLock, 0});
  hots.push_back({pill, HOmni, 0});

  // ---- bookmarks bar
  if (int bh = BarH()) {
    int y = ty + thh, bx = S(10);
    auto& kids = profile->bookmarks.bar.kids;
    for (int i = 0; i < (int)kids.size(); ++i) {
      const Bookmark& b = kids[i];
      int tw = b.title.empty() ? 0 : min(TextW(dc, b.title, font), S(150)) + S(6);
      int w = S(16) + tw + S(16);
      if (bx + w > W - S(40)) {
        RECT r = {W - S(36), y + S(2), W - S(8), y + bh - S(4)};
        if (isHot(HBookmarkMore)) Round(gr, r, (float)S(6), th.hover);
        Icon(gr, IcMore, r, (float)S(14), th.text);
        hots.push_back({r, HBookmarkMore, i});
        break;
      }
      RECT r = {bx, y + S(1), bx + w, y + bh - S(5)};
      if (isHot(HBookmark, i)) Round(gr, r, (float)S(13), th.hover);
      RECT ir = {bx + S(8), r.top, bx + S(24), r.bottom};
      HBITMAP ic = b.folder ? nullptr : profile->IconFor(b.url);
      if (ic) Picture(dc, ic, ir.left, (r.top + r.bottom - S(16)) / 2, S(16));
      else Icon(gr, b.folder ? IcFolder : IcPage, ir, (float)S(14), th.dim, 1.3f);
      if (tw) Text(dc, b.title, {bx + S(29), r.top, r.right - S(5), r.bottom}, th.text, font);
      hots.push_back({r, HBookmark, i});
      bx += w + S(2);
    }
    if (kids.empty()) Text(dc, L"Bookmarks you add appear here. Press Ctrl+D on a page to add it.", {S(14), y, W - S(14), y + bh - S(4)}, th.dim, font);
  }
  Fill(dc, {0, TopH() - 1, W, TopH()}, th.line);
  PaintFind(dc);

  RECT c = Content();
  if (active && active->crashed) PaintCrash(dc, c);
  else if (ntp) PaintNtp(dc, c);
  else Fill(dc, c, th.page);
}

void Window::PaintFind(HDC dc) {
  if (!finding) return;
  Graphics gr(dc);
  gr.SetSmoothingMode(SmoothingModeAntiAlias);
  gr.SetPixelOffsetMode(PixelOffsetModeHalf);
  RECT all;
  GetClientRect(hwnd, &all);
  const int y = TopH() - FindH(), yb = TopH() - 1;
  Fill(dc, {0, y, all.right, yb}, th.toolbar);
  Fill(dc, {0, yb, all.right, yb + 1}, th.line);
  const int w = min(S(280), (int)all.right - S(150));
  RECT box = {S(10), y + S(5), S(10) + w, yb - S(5)};
  Round(gr, box, (float)S(14), th.pill);
  Icon(gr, IcSearch, {box.left + S(2), box.top, box.left + S(30), box.bottom}, (float)S(14), th.dim, 1.4f);
  const bool any = findEdit && GetWindowTextLengthW(findEdit);
  if (any) Text(dc, findCount ? Fmt(L"%d/%d", max(1, findAt), findCount) : L"0/0", {box.right - S(62), box.top, box.right - S(6), box.bottom}, findCount ? th.dim : th.danger, fontSmall, DT_CENTER);
  int x = box.right + S(6);
  struct { Hit h; const wchar_t* s; } b[] = {{HFindPrev, L"\x2191"}, {HFindNext, L"\x2193"}, {HFindClose, nullptr}};
  for (auto& k : b) {
    RECT r = {x, y + S(5), x + S(30), yb - S(4)};
    if (hot == k.h) Round(gr, r, (float)S(14), th.hover);
    if (k.s) Text(dc, k.s, r, findCount ? th.text : th.dim, fontEdit, DT_CENTER);
    else Icon(gr, IcClose, r, (float)S(15), th.text, 1.3f);
    hots.push_back({r, k.h, 0});
    x += S(32);
  }
}

// The new tab page. It is part of the window, so an empty tab costs no engine memory.
void Window::PaintNtp(HDC dc, const RECT& c) {
  Fill(dc, c, th.page);
  Graphics gr(dc);
  gr.SetSmoothingMode(SmoothingModeAntiAlias);
  gr.SetPixelOffsetMode(PixelOffsetModeHalf);
  const int W = c.right - c.left, cx = c.left + W / 2;
  int y = c.top + max(S(24), (int)(c.bottom - c.top) / 7);
  if (incognito) {
    Icon(gr, IcGhost, {cx - S(32), y, cx + S(32), y + S(64)}, (float)S(56), th.accent, 1.1f);
    y += S(84);
    Text(dc, L"Incognito window", {c.left, y, c.right, y + S(44)}, th.text, fontBig, DT_CENTER);
    y += S(60);
    for (auto s : {L"Feather won't keep your history, cookies or site data from this window once it's closed.",
                   L"Files you download and bookmarks you add are kept.",
                   L"Your employer or school, internet provider and the sites you visit can still see what you do."}) {
      Text(dc, s, {c.left + S(20), y, c.right - S(20), y + S(24)}, th.dim, font, DT_CENTER);
      y += S(26);
    }
    return;
  }
  int lw = TextW(dc, APP_NAME, fontBig), lx = cx - (lw + S(46)) / 2;
  Icon(gr, IcFeather, {lx, y, lx + S(38), y + S(44)}, (float)S(34), th.accent);
  Text(dc, APP_NAME, {lx + S(46), y, c.right, y + S(44)}, th.text, fontBig);
  y += S(68);
  int bw = min(S(560), W - S(48));
  RECT box = {cx - bw / 2, y, cx + bw / 2, y + S(46)};
  Round(gr, box, (float)S(23), hot == HNtpLink ? th.pillHover : th.pill);
  Icon(gr, IcSearch, {box.left + S(6), box.top, box.left + S(44), box.bottom}, (float)S(17), th.dim, 1.4f);
  Text(dc, L"Search " + g.set.searchName + L" or type a web address", {box.left + S(48), box.top, box.right - S(16), box.bottom}, th.dim, fontEdit);
  hots.push_back({box, HNtpLink, 0});
  y = box.bottom + S(34);

  auto top = profile->history.Top(8);
  tileUrls.clear();
  const int tw = S(112), tH = S(104), per = max(1, min(4, (W - S(20)) / tw));
  int n = (int)top.size();
  for (int i = 0; i < n; ++i) {
    int row = i / per, col = i % per, inRow = min(per, n - row * per);
    int tx = cx - inRow * tw / 2 + col * tw, tyy = y + row * tH;
    if (tyy + tH > c.bottom) break;
    RECT r = {tx + S(3), tyy, tx + tw - S(3), tyy + tH - S(6)};
    if (hot == HTile && hotI == i) Round(gr, r, (float)S(8), th.hover);
    RECT ci = {tx + tw / 2 - S(24), tyy + S(12), tx + tw / 2 + S(24), tyy + S(60)};
    Round(gr, ci, (float)S(24), th.pill);
    std::wstring host = UrlHost(top[i]->url);
    if (Starts(host, L"www.")) host = host.substr(4);
    if (HBITMAP b = profile->IconFor(top[i]->url)) Picture(dc, b, tx + tw / 2 - S(12), tyy + S(24), S(24));
    else { std::wstring l = host.substr(0, 1); if (!l.empty()) CharUpperBuffW(&l[0], 1); Text(dc, l, ci, th.accent, fontBold, DT_CENTER); }
    Text(dc, host, {r.left + S(4), tyy + S(66), r.right - S(4), tyy + S(90)}, th.text, font, DT_CENTER);
    tileUrls.push_back(top[i]->url);
    hots.push_back({r, HTile, i});
  }
}

void Window::PaintCrash(HDC dc, const RECT& c) {
  Fill(dc, c, th.page);
  Graphics gr(dc);
  gr.SetSmoothingMode(SmoothingModeAntiAlias);
  int cx = (c.left + c.right) / 2, y = c.top + (c.bottom - c.top) / 3;
  Text(dc, L"This page stopped working", {c.left, y, c.right, y + S(44)}, th.text, fontBig, DT_CENTER);
  Text(dc, L"It ran out of memory or crashed. Your other tabs are fine.", {c.left, y + S(52), c.right, y + S(76)}, th.dim, font, DT_CENTER);
  RECT b = {cx - S(60), y + S(96), cx + S(60), y + S(132)};
  Round(gr, b, (float)S(18), th.accent);
  Text(dc, L"Reload", b, th.dark ? RGB(15, 30, 28) : RGB(255, 255, 255), fontBold, DT_CENTER);
  hots.push_back({b, HRetry, 0});
}

Hot Window::At(POINT p) const {
  // Close and sound buttons are listed before the tab they sit on.
  for (auto& h : hots) if (PtInRect(&h.r, p)) return h;
  return {{}, HNone, 0};
}

// ---------------------------------------------------------------- tooltips and short messages

void Window::UpdateTip(const Hot& h) {
  std::wstring s;
  switch (h.h) {
    case HTab: if (h.i < (int)tabs.size()) {
      Tab* t = tabs[h.i].get();
      s = t->title.empty() ? L"New tab" : t->title;
      if (!t->url.empty()) s += L"\n" + UrlHost(t->url);
      if (t->state == TabState::Asleep) s += L"\nAsleep to save memory";
      if (t->state == TabState::Freed) s += L"\nNot using memory. Opens when you pick it";
      if (t->audible) s += L"\nPlaying sound";
    } break;
    case HTabClose: s = L"Close (Ctrl+W)"; break;
    case HTabSound: s = tabs[h.i]->muted ? L"Unmute this tab" : L"Mute this tab"; break;
    case HNewTab: s = L"New tab (Ctrl+T)"; break;
    case HBack: s = L"Back (Alt+Left). Right-click for history"; break;
    case HForward: s = L"Forward (Alt+Right). Right-click for history"; break;
    case HReload: s = active && active->loading ? L"Stop (Esc)" : L"Reload (Ctrl+R)"; break;
    case HHome: s = L"Home (Alt+Home)"; break;
    case HStar: s = L"Bookmark this page (Ctrl+D)"; break;
    case HKey: s = L"Fill in your saved password"; break;
    case HShield: s = active && AdsAllowed(active->url) ? L"Ads are allowed on this site. Click to block them" : L"Blocking ads and trackers. Click to allow them on this site"; break;
    case HPuzzle: s = L"Extensions"; break;
    case HExt: if (h.i < (int)profile->exts.size()) s = profile->exts[h.i].name; break;
    case HMemory: s = L"Memory all of Feather is using. Click for details"; break;
    case HAvatar: s = incognito ? L"Incognito" : profile->name; break;
    case HMenu: s = L"Menu (Alt+F)"; break;
    case HFindPrev: s = L"Previous (Shift+Enter)"; break;
    case HFindNext: s = L"Next (Enter)"; break;
    case HFindClose: s = L"Close (Esc)"; break;
    case HLock: { std::wstring sc = active ? UrlScheme(active->url) : L""; s = sc == L"https" ? L"The connection to this site is encrypted" : sc == L"http" ? L"Not secure: others on the network can read or change this page" : L""; break; }
    case HBookmark: if (h.i < (int)profile->bookmarks.bar.kids.size()) { auto& b = profile->bookmarks.bar.kids[h.i]; s = b.title + (b.folder ? L"" : L"\n" + b.url.substr(0, 200)); } break;
    case HTile: if (h.i < (int)tileUrls.size()) s = tileUrls[h.i].substr(0, 200); break;
    default: break;
  }
  if (s == tipText) return;
  tipText = s;
  TOOLINFOW ti = {};
  ti.cbSize = TTTOOLINFOW_V1_SIZE;
  ti.hwnd = hwnd;
  ti.uId = 1;
  ti.lpszText = &tipText[0];
  ti.rect = h.r;
  SendMessageW(tip, TTM_POP, 0, 0);
  SendMessageW(tip, TTM_UPDATETIPTEXTW, 0, (LPARAM)&ti);
  SendMessageW(tip, TTM_NEWTOOLRECTW, 0, (LPARAM)&ti);
}

static HWND toast;
static std::wstring toastText;
static HFONT toastFont;
void Toast(Window* w, const std::wstring& text) {
  static bool reg = false;
  if (!reg) {
    WNDCLASSW c = {};
    c.lpfnWndProc = [](HWND h, UINT m, WPARAM wp, LPARAM lp) -> LRESULT {
      if (m == WM_PAINT) {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(h, &ps);
        RECT r;
        GetClientRect(h, &r);
        Fill(dc, r, RGB(40, 46, 46));
        Text(dc, toastText, r, RGB(240, 244, 243), toastFont, DT_CENTER);
        EndPaint(h, &ps);
        return 0;
      }
      if (m == WM_TIMER || m == WM_LBUTTONDOWN) { DestroyWindow(h); return 0; }
      if (m == WM_DESTROY && toast == h) toast = nullptr;
      if (m == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
      return DefWindowProcW(h, m, wp, lp);
    };
    c.hInstance = GetModuleHandleW(nullptr);
    c.lpszClassName = L"FeatherToast";
    c.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    reg = RegisterClassW(&c);
  }
  if (toast) DestroyWindow(toast);
  toastText = text;
  toastFont = w->font;
  HDC dc = GetDC(w->hwnd);
  int tw = TextW(dc, text, w->font) + w->S(36);
  ReleaseDC(w->hwnd, dc);
  RECT r;
  GetClientRect(w->hwnd, &r);
  POINT p = {(r.right - tw) / 2, r.bottom - w->S(64)};
  ClientToScreen(w->hwnd, &p);
  toast = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, L"FeatherToast", nullptr, WS_POPUP, p.x, p.y, tw, w->S(38), w->hwnd, nullptr, GetModuleHandleW(nullptr), nullptr);
  SetWindowRgn(toast, CreateRoundRectRgn(0, 0, tw + 1, w->S(38) + 1, w->S(18), w->S(18)), FALSE);
  ShowWindow(toast, SW_SHOWNOACTIVATE);
  SetTimer(toast, 1, 4500, nullptr);
}

// ---------------------------------------------------------------- clicks

void Window::Click(const Hot& h, bool middle, bool ctrl, bool shift) {
  Tab* t = active;
  POINT below = {h.r.left, h.r.bottom + S(2)};
  ClientToScreen(hwnd, &below);
  POINT belowR = {h.r.right, h.r.bottom + S(2)};
  ClientToScreen(hwnd, &belowR);
  const bool bg = middle || ctrl;
  auto open = [&](const std::wstring& url) {
    if (url.empty()) return;
    if (shift && !ctrl) NewTab(NewWindow(profile, incognito), url, true);
    else if (bg) NewTab(this, url, false, -1, t);
    else if (t) Go(t, url, true);
  };
  switch (h.h) {
    case HTabClose: if (h.i < (int)tabs.size()) CloseTab(tabs[h.i].get()); break;
    case HTab: if (middle && h.i < (int)tabs.size()) CloseTab(tabs[h.i].get()); break;
    case HTabSound: if (h.i < (int)tabs.size()) {
      Tab* x = tabs[h.i].get();
      x->muted = !x->muted;
      ComPtr<ICoreWebView2_8> w8;
      if (x->web && SUCCEEDED(x->web.As(&w8))) w8->put_IsMuted(x->muted);
      Redraw();
    } break;
    case HNewTab: if (!middle) NewTab(this, L"", true); break;
    case HBack: if (t) GoBack(t); break;
    case HForward: if (t) GoForward(t); break;
    case HReload: if (t) { if (t->loading && t->web) t->web->Stop(); else Reload(t, ctrl || shift); } break;
    case HHome: open(g.set.home.empty() ? L"feather://newtab" : g.set.home); break;
    case HOmni: case HLock: FocusOmni(); break;
    case HStar: HandleKey(this, 'D', true, false, false, false); break;
    case HKey: FillLogin(belowR); break;
    case HShield: if (t) SwitchAds(t); break;
    case HStore: if (t) {
      std::wstring id = StoreId(t->url);
      Toast(this, L"Adding the extension\x2026");
      HWND hw = hwnd;
      Profile* p = profile;
      InstallFromStore(p, id, [hw](std::wstring err, std::wstring name) {
        if (!err.empty()) Log(L"adding an extension from the store: %s", err.c_str());
        Window* w = FindWindowOf(hw);
        if (!w) return;
        Toast(w, err.empty() ? name + L" was added. Find it under the puzzle button." : err);
        w->Redraw(true);
        w->Layout();
      });
    } break;
    case HExt: if (h.i < (int)profile->exts.size()) { RECT r = h.r; ShowExtension(this, profile->exts[h.i].id, r); } break;
    case HPuzzle: ExtMenu(belowR); break;
    case HMemory: OpenOwn(this, L"memory"); break;
    case HAvatar: AvatarMenu(belowR); break;
    case HMenu: MainMenu(belowR); break;
    case HBookmark: if (h.i < (int)profile->bookmarks.bar.kids.size()) {
      Bookmark b = profile->bookmarks.bar.kids[h.i];
      if (b.folder) BookmarkFolderMenu(b, below); else open(b.url);
    } break;
    case HBookmarkMore: {
      Bookmark f;
      f.folder = true;
      auto& k = profile->bookmarks.bar.kids;
      f.kids.assign(k.begin() + min<int>(h.i, (int)k.size()), k.end());
      BookmarkFolderMenu(f, belowR);
      break;
    }
    case HTile: if (h.i < (int)tileUrls.size()) open(std::wstring(tileUrls[h.i])); break;
    case HNtpLink: FocusOmni(); break;
    case HFindPrev: Find(-1); break;
    case HFindNext: Find(1); break;
    case HFindClose: CloseFind(); break;
    case HRetry: if (t) { t->crashed = false; Reload(t, false); } break;
    default: break;
  }
}

void Window::SetFull(bool on) {
  if (on == full) return;
  full = on;
  if (on) {
    before.length = sizeof before;
    GetWindowPlacement(hwnd, &before);
    styleBefore = GetWindowLongW(hwnd, GWL_STYLE);
    MONITORINFO mi = {sizeof mi};
    GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi);
    SetWindowLongW(hwnd, GWL_STYLE, styleBefore & ~(WS_CAPTION | WS_THICKFRAME));
    SetWindowPos(hwnd, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top, SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
  } else {
    if (active) active->fullscreen = false;
    SetWindowLongW(hwnd, GWL_STYLE, styleBefore);
    SetWindowPlacement(hwnd, &before);
    SetWindowPos(hwnd, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
  }
  Layout();
  Redraw(true);
}

// ---------------------------------------------------------------- window procedure

static LRESULT CALLBACK EditProc(HWND h, UINT m, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR d) {
  Window* w = (Window*)d;
  switch (m) {
    case WM_CHAR: if (wp == L'\r' || wp == L'\n' || wp == 27 || wp == L'\t' || wp == 127) return 0; break;
    case WM_SETFOCUS: { LRESULT r = DefSubclassProc(h, m, wp, lp); w->inEdit = true; w->ShowUrl(true); w->Redraw(); return r; }
    case WM_KILLFOCUS: { LRESULT r = DefSubclassProc(h, m, wp, lp); w->inEdit = false; w->HideList(); if (!w->editing) w->ShowUrl(true); w->Redraw(); return r; }
    case WM_LBUTTONDOWN:
      if (GetFocus() != h) { SetFocus(h); SendMessageW(h, EM_SETSEL, 0, -1); return 0; }  // the first click selects everything
      break;
    case WM_PASTE: {  // a pasted address may have line breaks in it
      if (!OpenClipboard(h)) return 0;
      std::wstring s;
      if (HANDLE g = GetClipboardData(CF_UNICODETEXT)) if (auto* p = (const wchar_t*)GlobalLock(g)) { s = p; GlobalUnlock(g); }
      CloseClipboard();
      std::wstring o;
      for (wchar_t c : Trim(s)) if (c != L'\r' && c != L'\n') o += c == L'\t' ? L' ' : c;
      while (Starts(Lower(o), L"javascript:")) o = Trim(o.substr(11));  // a known way to trick people; Chrome drops it too
      w->deleting = true;  // no completion on a paste
      SendMessageW(h, EM_REPLACESEL, TRUE, (LPARAM)o.c_str());
      return 0;
    }
    case WM_MOUSEWHEEL: return SendMessageW(GetParent(h), m, wp, lp);
    case WM_NCDESTROY: RemoveWindowSubclass(h, EditProc, 1); break;
  }
  return DefSubclassProc(h, m, wp, lp);
}

static LRESULT CALLBACK WinProc(HWND h, UINT m, WPARAM wp, LPARAM lp) {
  Window* w = (Window*)GetWindowLongPtrW(h, GWLP_USERDATA);
  if (m == WM_NCCREATE) {
    w = (Window*)((CREATESTRUCTW*)lp)->lpCreateParams;
    w->hwnd = h;
    SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)w);
  }
  if (!w) return DefWindowProcW(h, m, wp, lp);
  const POINT pt = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
  switch (m) {
    case WM_NCCALCSIZE: {
      if (!wp) break;
      // Our tabs go where the title bar would be; Windows keeps the borders for resizing.
      auto* p = (NCCALCSIZE_PARAMS*)lp;
      if (w->full) return 0;
      LONG top = p->rgrc[0].top;
      DefWindowProcW(h, m, wp, lp);
      p->rgrc[0].top = top;
      WINDOWPLACEMENT pl = {sizeof pl};
      GetWindowPlacement(h, &pl);
      if (pl.showCmd == SW_SHOWMAXIMIZED || IsZoomed(h)) {
        const UINT d = GetDpiForWindow(h);
        p->rgrc[0].top += GetSystemMetricsForDpi(SM_CYFRAME, d ? d : 96) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, d ? d : 96);
      }
      return 0;
    }
    case WM_NCHITTEST: {
      LRESULT r = DefWindowProcW(h, m, wp, lp);
      if (r != HTCLIENT || w->full) return r;
      POINT p = pt;
      ScreenToClient(h, &p);
      Hot k = w->At(p);
      const bool strip = k.h == HTab || k.h == HTabClose || k.h == HTabSound || k.h == HNewTab;
      if (!IsZoomed(h) && p.y < w->S(5) && !strip) return HTTOP;
      if (k.h == HMax) return HTMAXBUTTON;  // gives Windows 11's snap layouts
      if (k.h == HMin) return HTMINBUTTON;
      if (k.h == HClose) return HTCLOSE;
      if (k.h == HNone && p.y < w->StripH()) return HTCAPTION;
      return HTCLIENT;
    }
    case WM_NCMOUSEMOVE: {
      Hit k = wp == HTMAXBUTTON ? HMax : wp == HTMINBUTTON ? HMin : wp == HTCLOSE ? HClose : HNone;
      if (k != w->hot) { w->hot = k; w->hotI = 0; w->Redraw(); w->UpdateTip({{}, HNone, 0}); }
      TRACKMOUSEEVENT t = {sizeof t, TME_LEAVE | TME_NONCLIENT, h, 0};
      TrackMouseEvent(&t);
      break;
    }
    case WM_NCMOUSELEAVE: if (w->hot == HMax || w->hot == HMin || w->hot == HClose) { w->hot = HNone; w->Redraw(); } break;
    case WM_NCLBUTTONDOWN: case WM_NCLBUTTONDBLCLK:
      if (wp == HTMAXBUTTON || wp == HTMINBUTTON || wp == HTCLOSE) { w->down = wp == HTMAXBUTTON ? HMax : wp == HTMINBUTTON ? HMin : HClose; return 0; }
      HideExtension();
      break;
    case WM_NCLBUTTONUP: {
      Hit d = w->down;
      w->down = HNone;
      if (wp == HTMAXBUTTON && d == HMax) { ShowWindow(h, IsZoomed(h) ? SW_RESTORE : SW_MAXIMIZE); return 0; }
      if (wp == HTMINBUTTON && d == HMin) { ShowWindow(h, SW_MINIMIZE); return 0; }
      if (wp == HTCLOSE && d == HClose) { PostMessageW(h, WM_CLOSE, 0, 0); return 0; }
      break;
    }
    case WM_NCRBUTTONUP:
      if (wp == HTCAPTION) {
        HMENU sm = GetSystemMenu(h, FALSE);
        int c = TrackPopupMenu(sm, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, h, nullptr);
        if (c) PostMessageW(h, WM_SYSCOMMAND, c, 0);
        return 0;
      }
      break;
    case WM_NCACTIVATE: return DefWindowProcW(h, m, wp, -1);  // no classic title bar
    case WM_SYSCOMMAND:
      if ((wp & 0xFFF0) == SC_KEYMENU && !lp) return 0;  // a lone Alt does nothing
      break;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
      PAINTSTRUCT ps;
      HDC dc = BeginPaint(h, &ps);
      RECT r;
      GetClientRect(h, &r);
      const bool top = ps.rcPaint.bottom <= w->TopH();
      if (top) r.bottom = max(1, w->TopH());
      if (r.right > 0 && r.bottom > 0) {
        HDC md = CreateCompatibleDC(dc);
        HBITMAP b = CreateCompatibleBitmap(dc, r.right, r.bottom);
        HGDIOBJ o = SelectObject(md, b);
        w->Paint(md);
        BitBlt(dc, ps.rcPaint.left, ps.rcPaint.top, ps.rcPaint.right - ps.rcPaint.left, ps.rcPaint.bottom - ps.rcPaint.top, md, ps.rcPaint.left, ps.rcPaint.top, SRCCOPY);
        SelectObject(md, o);
        DeleteObject(b);
        DeleteDC(md);
      }
      EndPaint(h, &ps);
      bool spin = false;
      for (auto& t : w->tabs) spin = spin || t->loading;
      if (spin && !IsIconic(h)) SetTimer(h, 1, 60, nullptr); else KillTimer(h, 1);
      return 0;
    }
    case WM_TIMER:
      if (wp == 1) { RECT r = {0, 0, 1 << 20, w->full ? 0 : w->StripH()}; InvalidateRect(h, &r, FALSE); return 0; }
      if (wp == 2) { KillTimer(h, 2); w->BuildSuggestions(); return 0; }
      break;
    case WM_SIZE:
      if (wp != SIZE_MINIMIZED) { w->Layout(); w->Redraw(true); }
      HideExtension();
      w->HideList();
      ApplyWindowVisible(w);
      g.sessionDirty = true;
      return 0;
    case WM_MOVE: case WM_MOVING:
      if (w->active && w->active->ctrl) w->active->ctrl->NotifyParentWindowPositionChanged();
      w->HideList();
      w->PlaceOffer();
      g.sessionDirty = true;
      break;
    case WM_GETMINMAXINFO: { auto* i = (MINMAXINFO*)lp; i->ptMinTrackSize = {w->S(w->popup ? 260 : 420), w->S(240)}; break; }
    case WM_DPICHANGED: {
      w->dpi = HIWORD(wp);
      w->Fonts();
      RECT* r = (RECT*)lp;
      SetWindowPos(h, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top, SWP_NOZORDER | SWP_NOACTIVATE);
      w->Layout();
      w->Redraw(true);
      return 0;
    }
    case WM_SETTINGCHANGE: if (lp && !lstrcmpiW((LPCWSTR)lp, L"ImmersiveColorSet")) { w->Colors(); w->Redraw(true); } break;
    case WM_ACTIVATE:
      if (LOWORD(wp) != WA_INACTIVE) { if (!w->popup) g.front = w; } else w->HideList();
      break;
    case WM_SETFOCUS:
      if (!g.inMenu && w->active && w->active->ctrl) w->active->ctrl->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
      return 0;
    case WM_CTLCOLOREDIT: {
      COLORREF bg = (HWND)lp == w->findEdit ? w->th.pill : w->inEdit ? (w->th.dark ? w->th.pill : RGB(255, 255, 255)) : (w->hot == HOmni ? w->th.pillHover : w->th.pill);
      SetTextColor((HDC)wp, w->th.text);
      SetBkColor((HDC)wp, bg);
      SetDCBrushColor((HDC)wp, bg);
      return (LRESULT)GetStockObject(DC_BRUSH);
    }
    case WM_COMMAND: if (HIWORD(wp) == EN_CHANGE && (HWND)lp == w->edit) { w->OmniChanged(); return 0; }
      if (HIWORD(wp) == EN_CHANGE && (HWND)lp == w->findEdit) { w->FindChanged(); return 0; }
      break;
    case WM_MOUSEMOVE: {
      if (w->down == HTab && !w->dragging && (wp & MK_LBUTTON) && abs(pt.x - w->downAt.x) + abs(pt.y - w->downAt.y) > w->S(6)) w->dragging = true;
      if (w->dragging && w->downI < (int)w->tabs.size()) {
        w->dragX = pt.x - w->dragDX;
        // Swap once the dragged tab is over the middle of its neighbour.
        for (int step = 0; step < 50; ++step) {
          int mid = w->dragX + w->tabW / 2, i = w->downI, to = i;
          for (auto& k : w->hots) {
            if (k.h != HTab || k.i == i) continue;
            int km = (k.r.left + k.r.right) / 2;
            if (k.i == i - 1 && mid < km + w->S(4)) to = i - 1;
            if (k.i == i + 1 && mid > km - w->S(4)) to = i + 1;
          }
          if (to == i || w->tabs[to]->pinned != w->tabs[i]->pinned) break;
          MoveTab(w, i, to);
          w->downI = to;
          break;
        }
        w->Redraw();
        return 0;
      }
      Hot k = w->At(pt);
      if (k.h != w->hot || k.i != w->hotI) {
        bool omni = k.h == HOmni || w->hot == HOmni;
        w->hot = k.h;
        w->hotI = k.i;
        w->Redraw(k.h == HTile || w->hot == HTile);
        if (omni) InvalidateRect(w->edit, nullptr, TRUE);
        w->UpdateTip(k);
      }
      TRACKMOUSEEVENT t = {sizeof t, TME_LEAVE, h, 0};
      TrackMouseEvent(&t);
      return 0;
    }
    case WM_MOUSELEAVE: if (!w->dragging && w->hot != HNone) { w->hot = HNone; w->Redraw(); InvalidateRect(w->edit, nullptr, TRUE); } return 0;
    case WM_LBUTTONDBLCLK: case WM_LBUTTONDOWN: {
      bool ext = ExtensionPopupOpen();
      HideExtension();
      Hot k = w->At(pt);
      if (ext && k.h == HExt) return 0;  // a second click on its button closes it
      w->down = k.h;
      w->downI = k.i;
      w->downAt = pt;
      SetCapture(h);
      if (k.h == HTab && k.i < (int)w->tabs.size()) { w->dragDX = pt.x - k.r.left; Activate(w, w->tabs[k.i].get()); }
      else if (k.h != HOmni && k.h != HLock && k.h != HNtpLink && GetFocus() == w->edit && k.h != HNone && k.h < HExt && k.h != HStar && k.h != HKey && k.h != HShield) SetFocus(h);
      w->Redraw();
      return 0;
    }
    case WM_LBUTTONUP: {
      Hit d = w->down;
      int di = w->downI;
      const bool drag = w->dragging;
      w->down = HNone;
      w->dragging = false;
      if (GetCapture() == h) ReleaseCapture();
      if (drag) {
        if (di < (int)w->tabs.size() && (pt.y < -w->S(40) || pt.y > w->StripH() + w->S(60) || pt.x < -w->S(60))) {
          // Dropped away from the strip: into another window's tabs, or a new window.
          POINT sp = pt;
          ClientToScreen(h, &sp);
          Tab* t = w->tabs[di].get();
          Window* over = nullptr;
          HWND under = GetAncestor(WindowFromPoint(sp), GA_ROOT);
          if (Window* x = FindWindowOf(under)) {
            POINT q = sp;
            ScreenToClient(x->hwnd, &q);
            if (x != w && !x->popup && q.y < x->StripH() + x->S(20)) over = x;
          }
          if (over) MoveToWindow(t, over, -1);
          else if (w->tabs.size() > 1) {
            RECT r;
            GetWindowRect(h, &r);
            RECT nr = {sp.x - w->S(120), sp.y - w->S(20), sp.x - w->S(120) + (r.right - r.left), sp.y - w->S(20) + (r.bottom - r.top)};
            Window* nw = NewWindow(w->profile, w->incognito, &nr);
            MoveToWindow(t, nw, 0);
          }
          return 0;
        }
        w->Redraw();
        return 0;
      }
      Hot k = w->At(pt);
      w->Redraw();
      if (k.h == d && k.i == di) w->Click(k, false, wp & MK_CONTROL, wp & MK_SHIFT);
      return 0;
    }
    case WM_CAPTURECHANGED: if (w->dragging) { w->dragging = false; w->down = HNone; w->Redraw(); } return 0;
    case WM_MBUTTONUP: { Hot k = w->At(pt); if (k.h == HTab || k.h == HTabClose || k.h == HTabSound || k.h == HBookmark || k.h == HTile || k.h == HHome) { if (k.h == HTabSound) k.h = HTab; w->Click(k, true, false, false); } return 0; }
    case WM_RBUTTONUP: {
      Hot k = w->At(pt);
      POINT sp = pt;
      ClientToScreen(h, &sp);
      if (k.h == HTab || k.h == HTabClose || k.h == HTabSound) w->TabMenu(k.i, sp);
      else if (k.h == HBack || k.h == HForward) w->HistoryMenu(k.h == HBack, sp);
      else if (k.h == HBookmark && k.i < (int)w->profile->bookmarks.bar.kids.size()) w->BookmarkMenu(w->profile->bookmarks.bar.kids[k.i].id, sp);
      else if (k.h == HExt && k.i < (int)w->profile->exts.size()) w->ExtItemMenu(w->profile->exts[k.i].id, sp);
      return 0;
    }
    case WM_MOUSEWHEEL: {
      POINT p = pt;
      ScreenToClient(h, &p);
      if (p.y >= 0 && p.y < w->StripH()) { w->tabScroll = max(0, w->tabScroll - GET_WHEEL_DELTA_WPARAM(wp) * w->S(60) / 120); w->hot = HTab; w->hotI = -2; w->Redraw(); }
      return 0;
    }
    case WM_APPCOMMAND: {
      int c = GET_APPCOMMAND_LPARAM(lp);
      if (c == APPCOMMAND_BROWSER_BACKWARD && w->active) { GoBack(w->active); return TRUE; }
      if (c == APPCOMMAND_BROWSER_FORWARD && w->active) { GoForward(w->active); return TRUE; }
      break;
    }
    case WM_XBUTTONUP: if (w->active) { if (GET_XBUTTON_WPARAM(wp) == XBUTTON1) GoBack(w->active); else GoForward(w->active); } return TRUE;
    case WM_DROPFILES: {
      HDROP d = (HDROP)wp;
      wchar_t f[2048];
      if (DragQueryFileW(d, 0, f, 2048) && w->active) Go(w->active, FixUrl(f), false);
      DragFinish(d);
      return 0;
    }
    case WM_QUERYENDSESSION: SaveSession(); return TRUE;
    case WM_CLOSE: CloseWindowNow(w); return 0;
    case WM_DESTROY: w->active = nullptr; w->tabs.clear(); if (w->list) DestroyWindow(w->list); w->CloseOffer(); return 0;
    case WM_NCDESTROY: {
      SetWindowLongPtrW(h, GWLP_USERDATA, 0);
      for (HFONT f : {w->font, w->fontBold, w->fontSmall, w->fontBig, w->fontEdit}) if (f) DeleteObject(f);
      if (g.front == w) g.front = nullptr;
      for (auto i = g.windows.begin(); i != g.windows.end(); ++i) if (i->get() == w) { g.windows.erase(i); break; }
      if (g.windows.empty()) PostQuitMessage(0);
      else if (!g.front) for (auto& x : g.windows) if (!x->popup) g.front = x.get();
      return 0;
    }
  }
  return DefWindowProcW(h, m, wp, lp);
}

void Window::Create(const RECT* where, bool show, int showCmd) {
  static bool reg = false;
  HINSTANCE inst = GetModuleHandleW(nullptr);
  if (!reg) {
    WNDCLASSEXW c = {};
    c.cbSize = sizeof c;
    c.style = CS_DBLCLKS;
    c.lpfnWndProc = WinProc;
    c.hInstance = inst;
    c.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    c.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(1));
    c.hIconSm = (HICON)LoadImageW(inst, MAKEINTRESOURCEW(1), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0);
    c.lpszClassName = kClass;
    RegisterClassExW(&c);
    reg = true;
  }
  int X = CW_USEDEFAULT, Y = CW_USEDEFAULT, WW = 0, HH = 0;
  if (where && MonitorFromRect(where, MONITOR_DEFAULTTONULL)) { X = where->left; Y = where->top; WW = where->right - where->left; HH = where->bottom - where->top; }
  bool fresh = !WW;
  if (fresh) { WW = 1200; HH = 800; }
  CreateWindowExW(0, kClass, APP_NAME, WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, X, Y, WW, HH, nullptr, nullptr, inst, this);
  dpi = GetDpiForWindow(hwnd);
  if (!dpi) dpi = 96;
  if (fresh) {  // a comfortable size at this screen's scaling, but never bigger than the screen
    RECT r;
    GetWindowRect(hwnd, &r);
    MONITORINFO mi = {sizeof mi};
    GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi);
    SetWindowPos(hwnd, nullptr, 0, 0, min<int>(S(1200), mi.rcWork.right - r.left), min<int>(S(800), mi.rcWork.bottom - r.top), SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
  }
  Colors();
  edit = CreateWindowExW(0, L"EDIT", nullptr, WS_CHILD | ES_AUTOHSCROLL, 0, 0, 10, 10, hwnd, (HMENU)1, inst, nullptr);
  SendMessageW(edit, EM_LIMITTEXT, 30000, 0);
  SendMessageW(edit, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, 0);
  SetWindowSubclass(edit, EditProc, 1, (DWORD_PTR)this);
  tip = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX, 0, 0, 0, 0, hwnd, nullptr, inst, nullptr);
  TOOLINFOW ti = {};
  ti.cbSize = TTTOOLINFOW_V1_SIZE;
  ti.uFlags = TTF_SUBCLASS;
  ti.hwnd = hwnd;
  ti.uId = 1;
  ti.lpszText = (LPWSTR)L"";
  SendMessageW(tip, TTM_ADDTOOLW, 0, (LPARAM)&ti);
  SendMessageW(tip, TTM_SETMAXTIPWIDTH, 0, S(360));
  SendMessageW(tip, TTM_SETDELAYTIME, TTDT_INITIAL, 600);
  Fonts();
  DragAcceptFiles(hwnd, TRUE);
  // A thin shadow, now that the title bar is gone.
  MARGINS mg = {0, 0, 0, 1};
  DwmExtendFrameIntoClientArea(hwnd, &mg);
  SetWindowPos(hwnd, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
  shownAt = GetTickCount64();
  if (show) { ShowWindow(hwnd, showCmd); UpdateWindow(hwnd); if (!popup || showCmd == SW_SHOWNORMAL) SetForegroundWindow(hwnd); }
  if (!popup) g.front = this;
}

// The popup that offers last time's tabs.
void Window::PaintOffer(HDC dc) {
  RECT r;
  GetClientRect(offer, &r);
  Fill(dc, r, th.line);
  Graphics gr(dc);
  gr.SetSmoothingMode(SmoothingModeAntiAlias);
  gr.SetPixelOffsetMode(PixelOffsetModeHalf);
  Round(gr, {1, 1, r.right - 1, r.bottom - 1}, (float)S(8), th.dark ? th.toolbar : RGB(255, 255, 255));
  Text(dc, L"Reopen your tabs?", {S(18), S(10), offerNo.left, S(36)}, th.text, fontBold);
  const int n = LastTabs();
  Text(dc, n == 1 ? L"You had 1 tab open last time." : Fmt(L"You had %d tabs open last time.", n), {S(18), S(38), r.right - S(18), S(62)}, th.dim, font);
  if (offerHot == 2) Round(gr, offerNo, (float)S(14), th.hover);
  Icon(gr, IcClose, offerNo, (float)S(15), th.text, 1.3f);
  Round(gr, offerYes, (float)S(16), th.accent);
  if (offerHot == 1) { SolidBrush b(C(th.dark ? RGB(255, 255, 255) : RGB(0, 0, 0), 24)); GraphicsPath q; RoundPath(q, offerYes, (float)S(16)); gr.FillPath(&b, &q); }
  Text(dc, L"Reopen", offerYes, th.dark ? RGB(15, 30, 28) : RGB(255, 255, 255), fontBold, DT_CENTER);
}

// The list under the address bar.
void Window::PaintList(HDC dc) {
  RECT r;
  GetClientRect(list, &r);
  COLORREF bg = th.dark ? th.toolbar : RGB(255, 255, 255);
  Fill(dc, r, bg);
  Graphics gr(dc);
  gr.SetSmoothingMode(SmoothingModeAntiAlias);
  gr.SetPixelOffsetMode(PixelOffsetModeHalf);
  const int rh = S(36);
  for (int i = 0; i < (int)sug.size(); ++i) {
    const Suggestion& s = sug[i];
    RECT q = {S(6), S(6) + i * rh, r.right - S(6), S(6) + (i + 1) * rh};
    if (i == sugSel) Round(gr, q, (float)S(8), th.hover);
    RECT ir = {q.left + S(4), q.top, q.left + S(32), q.bottom};
    HBITMAP b = s.kind == Suggestion::Search ? nullptr : profile->IconFor(s.url);
    if (b) Picture(dc, b, ir.left + S(6), q.top + (rh - S(16)) / 2, S(16));
    else Icon(gr, s.kind == Suggestion::Search ? IcSearch : s.kind == Suggestion::Bookmark ? IcStar : s.kind == Suggestion::History ? IcClock : IcPage, ir, (float)S(15), th.dim, 1.4f);
    int x = q.left + S(38), room = q.right - S(10) - x;
    int tw = min(TextW(dc, s.text, font), s.detail.empty() ? room : room * 3 / 5);
    Text(dc, s.text, {x, q.top, x + tw + S(2), q.bottom}, th.text, font);
    if (!s.detail.empty()) Text(dc, L"\x2013  " + s.detail, {x + tw + S(8), q.top, q.right - S(10), q.bottom}, s.kind == Suggestion::Search ? th.dim : th.accent, font);
  }
}
