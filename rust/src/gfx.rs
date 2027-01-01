//! Drawing: colours, text, rounded shapes, pictures and the line icons.
use std::ffi::c_void;

use windows::Win32::Foundation::{COLORREF, RECT, SIZE};
use windows::Win32::Graphics::Gdi::*;
use windows::Win32::Graphics::GdiPlus::*;
use windows::Win32::System::Registry::*;
use windows::Win32::UI::Shell::SHCreateMemStream;
use windows::core::w;

pub const fn rgb(r: u8, g: u8, b: u8) -> COLORREF {
    COLORREF(r as u32 | (g as u32) << 8 | (b as u32) << 16)
}
pub const WHITE: COLORREF = rgb(255, 255, 255);

/// A rectangle from its edges.
pub const fn rect(left: i32, top: i32, right: i32, bottom: i32) -> RECT {
    RECT { left, top, right, bottom }
}
pub fn inside(r: &RECT, x: i32, y: i32) -> bool {
    x >= r.left && x < r.right && y >= r.top && y < r.bottom
}

#[derive(Clone, Copy, Default)]
pub struct Theme {
    pub dark: bool,
    pub frame: COLORREF,
    pub toolbar: COLORREF,
    pub tab_hover: COLORREF,
    pub text: COLORREF,
    pub dim: COLORREF,
    pub pill: COLORREF,
    pub pill_hover: COLORREF,
    pub accent: COLORREF,
    pub line: COLORREF,
    pub hover: COLORREF,
    pub page: COLORREF,
    pub danger: COLORREF,
}
impl Theme {
    pub fn new(dark: bool, incognito: bool) -> Theme {
        if incognito {
            Theme { dark: true, frame: rgb(28, 25, 38), toolbar: rgb(50, 45, 66), tab_hover: rgb(40, 36, 53), text: rgb(232, 235, 237), dim: rgb(158, 166, 171), pill: rgb(33, 30, 44), pill_hover: rgb(40, 36, 53), accent: rgb(180, 160, 245), line: rgb(66, 60, 86), hover: rgb(66, 60, 86), page: rgb(33, 30, 44), danger: rgb(242, 139, 130) }
        } else if dark {
            Theme { dark: true, frame: rgb(27, 30, 32), toolbar: rgb(46, 50, 53), tab_hover: rgb(38, 42, 45), text: rgb(232, 235, 237), dim: rgb(158, 166, 171), pill: rgb(31, 34, 37), pill_hover: rgb(38, 42, 45), accent: rgb(94, 200, 180), line: rgb(62, 67, 71), hover: rgb(62, 67, 71), page: rgb(31, 34, 37), danger: rgb(242, 139, 130) }
        } else {
            Theme { dark: false, frame: rgb(217, 226, 224), toolbar: WHITE, tab_hover: rgb(232, 238, 236), text: rgb(31, 36, 36), dim: rgb(93, 103, 102), pill: rgb(240, 244, 243), pill_hover: rgb(230, 236, 234), accent: rgb(11, 122, 108), line: rgb(222, 228, 226), hover: rgb(230, 236, 234), page: WHITE, danger: rgb(197, 57, 41) }
        }
    }
    /// Text on the accent colour.
    pub fn on_accent(&self) -> COLORREF {
        if self.dark { rgb(15, 30, 28) } else { WHITE }
    }
    /// The accent colour under the pointer.
    pub fn accent_hot(&self) -> COLORREF {
        let to = if self.dark { 255 } else { 0 };
        let mix = |shift: u32| ((((self.accent.0 >> shift) & 255) * 9 + to) / 10) as u8;
        rgb(mix(0), mix(8), mix(16))
    }
}
pub fn system_dark() -> bool {
    let (mut v, mut n) = (1u32, 4u32);
    let _ = unsafe { RegGetValueW(HKEY_CURRENT_USER, w!("Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize"), w!("AppsUseLightTheme"), RRF_RT_REG_DWORD, None, Some(&mut v as *mut u32 as *mut c_void), Some(&mut n)) };
    v == 0
}

pub fn start_gdiplus() {
    let input = GdiplusStartupInput { GdiplusVersion: 1, ..Default::default() };
    let mut token = 0;
    unsafe { GdiplusStartup(&mut token, &input, std::ptr::null_mut()) };
}

/// A picture with see-through parts, freed when it is dropped.
pub struct Picture(HBITMAP);
impl Drop for Picture {
    fn drop(&mut self) {
        let _ = unsafe { DeleteObject(self.0.into()) };
    }
}
impl Picture {
    pub fn from_png(png: &[u8], size: i32) -> Option<Picture> {
        unsafe {
            let stream = SHCreateMemStream(Some(png))?;
            let (mut src, mut dst, mut gr) = (std::ptr::null_mut(), std::ptr::null_mut(), std::ptr::null_mut());
            if GdipCreateBitmapFromStream(&stream, &mut src) != Ok {
                return None;
            }
            const ARGB: i32 = 0xE200B; // 32 bits, alpha already multiplied in
            // A 32-bit bitmap that both GDI+ (to scale into) and AlphaBlend (to draw from) can use.
            let bi = BITMAPINFO { bmiHeader: BITMAPINFOHEADER { biSize: size_of::<BITMAPINFOHEADER>() as u32, biWidth: size, biHeight: -size, biPlanes: 1, biBitCount: 32, ..Default::default() }, ..Default::default() };
            let mut bits: *mut c_void = std::ptr::null_mut();
            let bmp = CreateDIBSection(None, &bi, DIB_RGB_COLORS, &mut bits, None, 0).ok();
            let mut done = false;
            if bmp.is_some() && GdipCreateBitmapFromScan0(size, size, size * 4, ARGB, Some(bits as *const u8), &mut dst) == Ok {
                if GdipGetImageGraphicsContext(dst as *mut GpImage, &mut gr) == Ok {
                    GdipSetInterpolationMode(gr, InterpolationModeHighQualityBicubic);
                    GdipSetPixelOffsetMode(gr, PixelOffsetModeHalf);
                    done = GdipDrawImageRectI(gr, src as *mut GpImage, 0, 0, size, size) == Ok;
                    GdipDeleteGraphics(gr);
                }
                GdipDisposeImage(dst as *mut GpImage);
            }
            GdipDisposeImage(src as *mut GpImage);
            let p = bmp.map(Picture);
            if done { p } else { None }
        }
    }
    pub fn draw(&self, dc: HDC, x: i32, y: i32, size: i32, alpha: u8) {
        unsafe {
            let mut bm = BITMAP::default();
            if GetObjectW(self.0.into(), size_of::<BITMAP>() as i32, Some(&mut bm as *mut _ as *mut c_void)) == 0 {
                return;
            }
            let m = CreateCompatibleDC(Some(dc));
            let old = SelectObject(m, self.0.into());
            SetStretchBltMode(dc, HALFTONE);
            let f = BLENDFUNCTION { BlendOp: AC_SRC_OVER as u8, BlendFlags: 0, SourceConstantAlpha: alpha, AlphaFormat: AC_SRC_ALPHA as u8 };
            let _ = AlphaBlend(dc, x, y, size, size, m, 0, 0, bm.bmWidth, bm.bmHeight, f);
            SelectObject(m, old);
            let _ = DeleteDC(m);
        }
    }
}

#[derive(Clone, Copy, PartialEq)]
pub enum Align {
    Left,
    Center,
}

#[derive(Clone, Copy, PartialEq)]
#[rustfmt::skip]
pub enum Ic { Back, Forward, Reload, Stop, Home, Star, StarFull, Key, Shield, ShieldOff, Puzzle, Dots, Plus, Close, Min, Max, Restore, Sound, Mute, Search, Lock, Warn, Page, Ghost, Folder, More, Feather, Clock }

fn argb(c: COLORREF) -> u32 {
    0xFF00_0000 | (c.0 & 0xFF) << 16 | (c.0 & 0xFF00) | (c.0 >> 16 & 0xFF)
}

/// Something to draw on: GDI for text and flat areas, GDI+ for smooth shapes.
pub struct Canvas {
    pub dc: HDC,
    gr: *mut GpGraphics,
}
impl Drop for Canvas {
    fn drop(&mut self) {
        unsafe { GdipDeleteGraphics(self.gr) };
    }
}
impl Canvas {
    pub fn new(dc: HDC) -> Canvas {
        let mut gr = std::ptr::null_mut();
        unsafe {
            GdipCreateFromHDC(dc, &mut gr);
            GdipSetSmoothingMode(gr, SmoothingModeAntiAlias);
            GdipSetPixelOffsetMode(gr, PixelOffsetModeHalf);
        }
        Canvas { dc, gr }
    }
    pub fn fill(&self, r: RECT, c: COLORREF) {
        unsafe {
            SetDCBrushColor(self.dc, c);
            FillRect(self.dc, &r, HBRUSH(GetStockObject(DC_BRUSH).0));
        }
    }
    pub fn text(&self, s: &str, mut r: RECT, c: COLORREF, f: HFONT, align: Align) {
        if s.is_empty() {
            return;
        }
        let mut b: Vec<u16> = s.encode_utf16().collect();
        unsafe {
            SetTextColor(self.dc, c);
            SetBkMode(self.dc, TRANSPARENT);
            let old = SelectObject(self.dc, f.into());
            let a = if align == Align::Center { DT_CENTER } else { DT_LEFT };
            DrawTextW(self.dc, &mut b, &mut r, a | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
            SelectObject(self.dc, old);
        }
    }
    pub fn text_width(&self, s: &str, f: HFONT) -> i32 {
        let b: Vec<u16> = s.encode_utf16().collect();
        let mut z = SIZE::default();
        unsafe {
            let old = SelectObject(self.dc, f.into());
            let _ = GetTextExtentPoint32W(self.dc, &b, &mut z);
            SelectObject(self.dc, old);
        }
        z.cx
    }
    /// Draws only between `x` and `x + w` while `f` runs.
    pub fn clipped(&self, x: i32, y: i32, w: i32, h: i32, f: impl FnOnce()) {
        unsafe {
            let rgn = CreateRectRgn(x, y, x + w, y + h);
            SelectClipRgn(self.dc, Some(rgn));
            GdipSetClipRectI(self.gr, x, y, w, h, CombineModeReplace);
            f();
            SelectClipRgn(self.dc, None);
            GdipResetClip(self.gr);
            let _ = DeleteObject(rgn.into());
        }
    }
    fn round_path(&self, r: RECT, rad: i32, c: COLORREF, top_only: bool) {
        if r.right <= r.left || r.bottom <= r.top {
            return;
        }
        let (x, y, w, h) = (r.left as f32, r.top as f32, (r.right - r.left) as f32, (r.bottom - r.top) as f32);
        let d = (rad as f32 * 2.0).min(w).min(h);
        unsafe {
            let mut p = std::ptr::null_mut();
            GdipCreatePath(FillModeAlternate, &mut p);
            GdipAddPathArc(p, x, y, d, d, 180.0, 90.0);
            GdipAddPathArc(p, x + w - d, y, d, d, 270.0, 90.0);
            if top_only {
                GdipAddPathLine(p, x + w, y + h, x, y + h);
            } else {
                GdipAddPathArc(p, x + w - d, y + h - d, d, d, 0.0, 90.0);
                GdipAddPathArc(p, x, y + h - d, d, d, 90.0, 90.0);
            }
            GdipClosePathFigure(p);
            self.fill_path(p, c);
            GdipDeletePath(p);
        }
    }
    fn fill_path(&self, p: *mut GpPath, c: COLORREF) {
        self.with_brush(c, |b| unsafe {
            GdipFillPath(self.gr, b, p);
        });
    }
    fn with_brush(&self, c: COLORREF, f: impl FnOnce(*mut GpBrush)) {
        unsafe {
            let mut b = std::ptr::null_mut();
            GdipCreateSolidFill(argb(c), &mut b);
            f(b as *mut GpBrush);
            GdipDeleteBrush(b as *mut GpBrush);
        }
    }
    fn with_pen(&self, c: COLORREF, width: f32, f: impl FnOnce(*mut GpPen)) {
        unsafe {
            let mut p = std::ptr::null_mut();
            GdipCreatePen1(argb(c), width, UnitPixel, &mut p);
            GdipSetPenStartCap(p, LineCapRound);
            GdipSetPenEndCap(p, LineCapRound);
            GdipSetPenLineJoin(p, LineJoinRound);
            f(p);
            GdipDeletePen(p);
        }
    }
    pub fn round(&self, r: RECT, rad: i32, c: COLORREF) {
        self.round_path(r, rad, c, false);
    }
    pub fn round_top(&self, r: RECT, rad: i32, c: COLORREF) {
        self.round_path(r, rad, c, true);
    }
    /// The ring shown while a page loads.
    pub fn spinner(&self, x: i32, y: i32, size: i32, width: i32, back: COLORREF, front: COLORREF, angle: f32) {
        let (x, y, d) = (x as f32, y as f32, size as f32);
        self.with_pen(back, width as f32, |p| unsafe {
            GdipDrawEllipse(self.gr, p, x, y, d, d);
        });
        self.with_pen(front, width as f32, |p| unsafe {
            GdipDrawArc(self.gr, p, x, y, d, d, angle, 110.0);
        });
    }

    /// Icons are strokes on a 16 by 16 grid, so they're sharp at any scaling and need no icon font.
    pub fn icon(&self, ic: Ic, r: RECT, size: i32, c: COLORREF, weight: f32) {
        let k = size as f32 / 16.0;
        let (x, y) = ((r.left + r.right) as f32 / 2.0 - size as f32 / 2.0, (r.top + r.bottom) as f32 / 2.0 - size as f32 / 2.0);
        let at = |pts: &[(f32, f32)]| pts.iter().map(|p| PointF { X: x + p.0 * k, Y: y + p.1 * k }).collect::<Vec<_>>();
        self.with_pen(c, weight * k, |p| {
            self.with_brush(c, |b| unsafe {
                let line = |a: f32, bb: f32, cc: f32, d: f32| {
                    GdipDrawLine(self.gr, p, x + a * k, y + bb * k, x + cc * k, y + d * k);
                };
                let open = |pts: &[(f32, f32)]| {
                    GdipDrawLines(self.gr, p, at(pts).as_ptr(), pts.len() as i32);
                };
                let shape = |pts: &[(f32, f32)]| {
                    GdipDrawPolygon(self.gr, p, at(pts).as_ptr(), pts.len() as i32);
                };
                let solid = |pts: &[(f32, f32)]| {
                    GdipFillPolygon(self.gr, b, at(pts).as_ptr(), pts.len() as i32, FillModeAlternate);
                };
                let arc = |a: f32, bb: f32, s: f32, from: f32, sweep: f32| {
                    GdipDrawArc(self.gr, p, x + a * k, y + bb * k, s * k, s * k, from, sweep);
                };
                let ring = |a: f32, bb: f32, s: f32| {
                    GdipDrawEllipse(self.gr, p, x + a * k, y + bb * k, s * k, s * k);
                };
                let dot = |a: f32, bb: f32, s: f32| {
                    GdipFillEllipse(self.gr, b, x + a * k, y + bb * k, s * k, s * k);
                };
                match ic {
                    Ic::Back => {
                        line(3.0, 8.0, 13.0, 8.0);
                        open(&[(7.5, 3.5), (3.0, 8.0), (7.5, 12.5)]);
                    }
                    Ic::Forward => {
                        line(3.0, 8.0, 13.0, 8.0);
                        open(&[(8.5, 3.5), (13.0, 8.0), (8.5, 12.5)]);
                    }
                    Ic::Reload => {
                        arc(2.5, 2.5, 11.0, -40.0, -285.0);
                        open(&[(13.2, 1.8), (13.2, 5.6), (9.4, 5.6)]);
                    }
                    Ic::Stop => {
                        line(3.5, 3.5, 12.5, 12.5);
                        line(12.5, 3.5, 3.5, 12.5);
                    }
                    Ic::Home => {
                        open(&[(2.5, 7.5), (8.0, 2.5), (13.5, 7.5)]);
                        open(&[(4.0, 7.0), (4.0, 13.5), (12.0, 13.5), (12.0, 7.0)]);
                    }
                    Ic::Star | Ic::StarFull => {
                        let s = [(8.0, 1.6), (9.9, 5.8), (14.4, 6.2), (11.0, 9.2), (12.0, 13.7), (8.0, 11.3), (4.0, 13.7), (5.0, 9.2), (1.6, 6.2), (6.1, 5.8)];
                        if ic == Ic::StarFull { solid(&s) } else { shape(&s) }
                    }
                    Ic::Key => {
                        ring(1.8, 5.0, 6.0);
                        line(7.8, 8.0, 14.2, 8.0);
                        line(14.2, 8.0, 14.2, 11.0);
                        line(11.4, 8.0, 11.4, 10.4);
                    }
                    Ic::Shield | Ic::ShieldOff => {
                        shape(&[(8.0, 1.6), (13.4, 3.6), (13.4, 8.2), (11.6, 11.8), (8.0, 14.4), (4.4, 11.8), (2.6, 8.2), (2.6, 3.6)]);
                        if ic == Ic::Shield { open(&[(5.6, 7.8), (7.4, 9.6), (10.6, 6.0)]) } else { line(2.0, 14.0, 14.0, 2.0) }
                    }
                    Ic::Puzzle => shape(&[(2.5, 5.0), (6.0, 5.0), (6.0, 3.6), (7.2, 2.4), (8.4, 3.6), (8.4, 5.0), (12.0, 5.0), (12.0, 8.0), (13.2, 8.0), (14.3, 9.2), (13.2, 10.4), (12.0, 10.4), (12.0, 14.0), (2.5, 14.0)]),
                    Ic::Dots => [3.0, 8.0, 13.0].into_iter().for_each(|q| dot(6.6, q - 1.4, 2.8)),
                    Ic::More => {
                        open(&[(4.0, 4.0), (8.0, 8.0), (4.0, 12.0)]);
                        open(&[(8.5, 4.0), (12.5, 8.0), (8.5, 12.0)]);
                    }
                    Ic::Plus => {
                        line(8.0, 3.0, 8.0, 13.0);
                        line(3.0, 8.0, 13.0, 8.0);
                    }
                    Ic::Close => {
                        line(4.5, 4.5, 11.5, 11.5);
                        line(11.5, 4.5, 4.5, 11.5);
                    }
                    Ic::Min => line(3.5, 8.0, 12.5, 8.0),
                    Ic::Max => shape(&[(3.8, 3.8), (12.2, 3.8), (12.2, 12.2), (3.8, 12.2)]),
                    Ic::Restore => {
                        shape(&[(3.5, 5.8), (10.2, 5.8), (10.2, 12.5), (3.5, 12.5)]);
                        open(&[(5.8, 5.5), (5.8, 3.5), (12.5, 3.5), (12.5, 10.2), (10.5, 10.2)]);
                    }
                    Ic::Sound | Ic::Mute => {
                        solid(&[(2.5, 6.0), (5.0, 6.0), (8.5, 3.0), (8.5, 13.0), (5.0, 10.0), (2.5, 10.0)]);
                        if ic == Ic::Sound {
                            arc(7.0, 5.0, 6.0, -50.0, 100.0);
                        } else {
                            line(10.5, 6.0, 14.0, 10.0);
                            line(14.0, 6.0, 10.5, 10.0);
                        }
                    }
                    Ic::Search => {
                        ring(2.5, 2.5, 8.0);
                        line(9.6, 9.6, 13.5, 13.5);
                    }
                    Ic::Lock => {
                        shape(&[(3.5, 7.0), (12.5, 7.0), (12.5, 13.5), (3.5, 13.5)]);
                        arc(5.0, 2.5, 6.0, 180.0, 180.0);
                        line(5.0, 5.5, 5.0, 7.0);
                        line(11.0, 5.5, 11.0, 7.0);
                    }
                    Ic::Warn => {
                        shape(&[(8.0, 2.0), (14.5, 13.5), (1.5, 13.5)]);
                        line(8.0, 6.5, 8.0, 9.5);
                        dot(7.2, 11.0, 1.6);
                    }
                    Ic::Page => {
                        shape(&[(4.0, 2.0), (9.5, 2.0), (12.5, 5.0), (12.5, 14.0), (4.0, 14.0)]);
                        open(&[(9.3, 2.2), (9.3, 5.2), (12.3, 5.2)]);
                    }
                    Ic::Ghost => {
                        line(2.0, 7.5, 14.0, 7.5);
                        open(&[(4.0, 7.3), (5.0, 3.0), (11.0, 3.0), (12.0, 7.3)]);
                        ring(2.7, 9.3, 4.0);
                        ring(9.3, 9.3, 4.0);
                        line(6.7, 11.0, 9.3, 11.0);
                    }
                    Ic::Folder => shape(&[(2.0, 4.0), (6.3, 4.0), (7.8, 5.6), (14.0, 5.6), (14.0, 13.0), (2.0, 13.0)]),
                    Ic::Clock => {
                        ring(2.5, 2.5, 11.0);
                        open(&[(8.0, 5.0), (8.0, 8.3), (10.3, 9.6)]);
                    }
                    Ic::Feather => {
                        let q = at(&[(2.5, 13.5), (3.5, 6.0), (8.0, 2.0), (13.5, 2.2), (13.8, 8.0), (9.5, 12.0), (4.6, 11.6)]);
                        let mut f = std::ptr::null_mut();
                        GdipCreatePath(FillModeAlternate, &mut f);
                        for s in [0, 3] {
                            GdipAddPathBezier(f, q[s].X, q[s].Y, q[s + 1].X, q[s + 1].Y, q[s + 2].X, q[s + 2].Y, q[s + 3].X, q[s + 3].Y);
                        }
                        GdipClosePathFigure(f);
                        GdipFillPath(self.gr, b, f);
                        GdipDeletePath(f);
                    }
                }
            });
        });
    }
}

pub fn profile_color(i: i64) -> COLORREF {
    const C: [COLORREF; 6] = [rgb(11, 122, 108), rgb(196, 86, 44), rgb(92, 82, 184), rgb(181, 52, 104), rgb(48, 112, 190), rgb(120, 128, 40)];
    C[i.rem_euclid(6) as usize]
}
pub fn mem_text(mb: usize) -> String {
    if mb >= 1024 { format!("{:.1} GB", mb as f64 / 1024.0) } else { format!("{mb} MB") }
}
