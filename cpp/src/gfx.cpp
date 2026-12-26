#include "app.h"

#include <objidl.h>
#include <shlwapi.h>
#include <algorithm>
using std::max;
using std::min;
#include <gdiplus.h>

HBITMAP PngToBitmap(const std::string& png, int size) {
  ComPtr<IStream> s;
  s.Attach(SHCreateMemStream((const BYTE*)png.data(), (UINT)png.size()));
  if (!s) return nullptr;
  Gdiplus::Bitmap src(s.Get());
  if (src.GetLastStatus() != Gdiplus::Ok || !src.GetWidth()) return nullptr;
  Gdiplus::Bitmap dst(size, size, PixelFormat32bppPARGB);
  {
    Gdiplus::Graphics g(&dst);
    g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    g.DrawImage(&src, 0, 0, size, size);
  }
  // A 32-bit DIB with premultiplied alpha, for AlphaBlend.
  BITMAPINFO bi = {};
  bi.bmiHeader.biSize = sizeof bi.bmiHeader;
  bi.bmiHeader.biWidth = size;
  bi.bmiHeader.biHeight = -size;
  bi.bmiHeader.biPlanes = 1;
  bi.bmiHeader.biBitCount = 32;
  void* bits = nullptr;
  HBITMAP h = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
  if (!h) return nullptr;
  Gdiplus::BitmapData d;
  Gdiplus::Rect r(0, 0, size, size);
  if (dst.LockBits(&r, Gdiplus::ImageLockModeRead, PixelFormat32bppPARGB, &d) == Gdiplus::Ok) {
    for (int y = 0; y < size; ++y) memcpy((BYTE*)bits + y * size * 4, (BYTE*)d.Scan0 + y * d.Stride, size * 4);
    dst.UnlockBits(&d);
  }
  return h;
}

bool SystemDark() {
  DWORD v = 1, n = sizeof v;
  RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"AppsUseLightTheme",
               RRF_RT_REG_DWORD, nullptr, &v, &n);
  return v == 0;
}

Theme MakeTheme(bool dark, bool incognito) {
  Theme t{};
  t.dark = dark || incognito;
  if (t.dark) {
    t.frame = incognito ? RGB(28, 25, 38) : RGB(27, 30, 32);
    t.toolbar = incognito ? RGB(50, 45, 66) : RGB(46, 50, 53);
    t.tabHover = incognito ? RGB(40, 36, 53) : RGB(38, 42, 45);
    t.text = RGB(232, 235, 237);
    t.dim = RGB(158, 166, 171);
    t.pill = incognito ? RGB(33, 30, 44) : RGB(31, 34, 37);
    t.pillHover = incognito ? RGB(40, 36, 53) : RGB(38, 42, 45);
    t.accent = incognito ? RGB(180, 160, 245) : RGB(94, 200, 180);
    t.line = incognito ? RGB(66, 60, 86) : RGB(62, 67, 71);
    t.hover = incognito ? RGB(66, 60, 86) : RGB(62, 67, 71);
    t.page = incognito ? RGB(33, 30, 44) : RGB(31, 34, 37);
    t.danger = RGB(242, 139, 130);
  } else {
    t.frame = RGB(217, 226, 224);
    t.toolbar = RGB(255, 255, 255);
    t.tabHover = RGB(232, 238, 236);
    t.text = RGB(31, 36, 36);
    t.dim = RGB(93, 103, 102);
    t.pill = RGB(240, 244, 243);
    t.pillHover = RGB(230, 236, 234);
    t.accent = RGB(11, 122, 108);
    t.line = RGB(222, 228, 226);
    t.hover = RGB(230, 236, 234);
    t.page = RGB(255, 255, 255);
    t.danger = RGB(197, 57, 41);
  }
  return t;
}
