//! Last time's tabs. Like Chrome, Feather starts with an empty tab. A small popup under the toolbar offers to open the
//! tabs again, and so do Ctrl+Shift+T and the History menu until Feather closes.
use std::cell::{Cell, RefCell};
use std::path::PathBuf;
use std::rc::Rc;

use serde_json::Value;
use windows::Win32::Foundation::*;
use windows::Win32::Graphics::Gdi::*;
use windows::Win32::UI::Controls::WM_MOUSELEAVE;
use windows::Win32::UI::Input::KeyboardAndMouse::{TME_LEAVE, TRACKMOUSEEVENT, TrackMouseEvent};
use windows::Win32::UI::WindowsAndMessaging::*;
use windows::core::{PCWSTR, w};

use crate::app::{Profile, app, post};
use crate::gfx::inside;
use crate::util::*;
use crate::window::{Window, buffered, instance, point};

#[derive(Default)]
pub struct Last {
    windows: RefCell<Vec<Value>>,      // as `save_session` wrote them, until they're opened again
    pub place: RefCell<Option<Value>>, // where the first one was
}

#[derive(Clone, Copy, Default, PartialEq)]
pub enum Part {
    #[default]
    None,
    Yes,
    No,
}
#[derive(Default)]
pub struct Offer {
    window: Cell<HWND>,
    pub yes: Cell<RECT>,
    pub no: Cell<RECT>,
    pub hot: Cell<Part>,
}

pub const OFFER_CLASS: PCWSTR = w!("FeatherRustOffer");

fn file() -> PathBuf {
    app().data_dir.join("last-session.json")
}
fn forget_file() {
    let _ = std::fs::remove_file(file());
}
fn urls(l: &[Value]) -> Vec<String> {
    l.iter().flat_map(|w| w.list("tabs")).map(|t| t.str("url")).filter(|u| !u.is_empty()).collect()
}
/// Is there more than what the start opens anyway?
fn worth(l: &[Value]) -> bool {
    urls(l).iter().any(|u| !app().set.borrow().start_pages.contains(u))
}
/// How many tabs there are to open again.
pub fn count() -> usize {
    urls(&app().last.windows.borrow()).len()
}

/// At the start, before anything is saved over it. The window opens where it was either way.
pub fn take() {
    let a = app();
    let read = |f: PathBuf| match load_json(&f) {
        Some(Value::Array(l)) => l,
        _ => vec![],
    };
    let mut l = read(a.data_dir.join("session.json"));
    a.last.place.replace(l.first().cloned());
    if a.set.borrow().reopen {
        return forget_file();
    }
    if worth(&l) {
        save_json(&file(), &Value::from(l.clone()));
    } else {
        l = read(file()); // the time before, if it hasn't been answered
    }
    a.last.windows.replace(if worth(&l) { l } else { vec![] });
}

fn close_offers() {
    app().windows().iter().for_each(|w| w.close_offer());
}

pub fn reopen(w: &Rc<Window>) {
    let l = app().last.windows.take();
    forget_file();
    close_offers();
    app().open_session(&l, Some(w));
    app().save_session();
}

pub fn forget(p: &Profile) {
    if count() == 0 {
        return;
    }
    let l = &app().last.windows;
    l.borrow_mut().retain(|j| j.str("profile") != p.id);
    if count() > 0 {
        save_json(&file(), &Value::from(l.borrow().clone()));
    } else {
        l.take();
        forget_file();
        close_offers();
    }
}

// ---------------------------------------------------------------- the popup

impl Window {
    pub fn offer_last(&self) {
        let o = &self.offer;
        if !o.window.get().is_invalid() || self.incognito || self.popup || count() == 0 {
            return;
        }
        let h = unsafe { CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, OFFER_CLASS, w!("Reopen your tabs?"), WS_POPUP, 0, 0, 0, 0, Some(self.hwnd()), None, Some(instance()), None) };
        o.window.set(h.unwrap_or_default());
        o.hot.set(Part::None);
        self.place_offer();
    }
    pub fn place_offer(&self) {
        let (o, s) = (&self.offer, |v| self.s(v));
        let h = o.window.get();
        if h.is_invalid() {
            return;
        }
        unsafe {
            if self.full.get() || IsIconic(self.hwnd()).as_bool() {
                let _ = ShowWindow(h, SW_HIDE);
                return;
            }
            let (wd, ht) = (s(316), s(122));
            let at = self.to_screen((self.client().right - wd - s(10)).max(s(4)), self.strip_h() + self.tool_h() + s(4));
            o.yes.set(RECT { left: wd - s(16) - s(88), top: ht - s(14) - s(32), right: wd - s(16), bottom: ht - s(14) });
            o.no.set(RECT { left: wd - s(10) - s(28), top: s(8), right: wd - s(10), bottom: s(36) });
            SetWindowRgn(h, Some(CreateRoundRectRgn(0, 0, wd + 1, ht + 1, s(16), s(16))), false);
            let _ = SetWindowPos(h, None, at.x, at.y, wd, ht, SWP_NOACTIVATE | SWP_NOZORDER | SWP_SHOWWINDOW);
            let _ = InvalidateRect(Some(h), None, false);
        }
    }
    pub fn close_offer(&self) {
        let h = self.offer.window.take();
        if !h.is_invalid() {
            let _ = unsafe { DestroyWindow(h) };
        }
    }
}

pub unsafe extern "system" fn offer_proc(h: HWND, m: u32, wp: WPARAM, lp: LPARAM) -> LRESULT {
    let owner = || app().window(unsafe { GetWindow(h, GW_OWNER) }.unwrap_or_default());
    let part = |w: &Window| {
        let p = point(lp);
        let on = |r: &Cell<RECT>| inside(&r.get(), p.x, p.y);
        if on(&w.offer.yes) { Part::Yes } else if on(&w.offer.no) { Part::No } else { Part::None }
    };
    match m {
        WM_MOUSEACTIVATE => return LRESULT(MA_NOACTIVATE as isize),
        WM_ERASEBKGND => return LRESULT(1),
        WM_PAINT => unsafe {
            let mut ps = PAINTSTRUCT::default();
            let dc = BeginPaint(h, &mut ps);
            if let Some(w) = owner() {
                let mut r = RECT::default();
                let _ = GetClientRect(h, &mut r);
                buffered(dc, r, r, |dc| w.paint_offer(dc, r));
            }
            let _ = EndPaint(h, &ps);
        },
        WM_MOUSEMOVE | WM_MOUSELEAVE => {
            if let Some(w) = owner() {
                let hot = if m == WM_MOUSELEAVE { Part::None } else { part(&w) };
                unsafe {
                    if w.offer.hot.replace(hot) != hot {
                        let _ = InvalidateRect(Some(h), None, false);
                    }
                    if m == WM_MOUSEMOVE {
                        let mut t = TRACKMOUSEEVENT { cbSize: size_of::<TRACKMOUSEEVENT>() as u32, dwFlags: TME_LEAVE, hwndTrack: h, dwHoverTime: 0 };
                        let _ = TrackMouseEvent(&mut t);
                    }
                }
            }
        }
        WM_LBUTTONUP => {
            if let Some(w) = owner() {
                match part(&w) {
                    Part::Yes => post(move || reopen(&w)),
                    Part::No => post(move || {
                        forget_file(); // not asked again
                        w.close_offer();
                    }),
                    Part::None => {}
                }
            }
        }
        _ => return unsafe { DefWindowProcW(h, m, wp, lp) },
    }
    LRESULT(0)
}
