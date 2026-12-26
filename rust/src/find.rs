//! The find bar: a strip under the toolbar. The engine does the searching and marks what it finds. Its own find
//! bar isn't used because, while that has the focus, the browser's shortcuts don't reach us.
use std::cell::Cell;
use std::rc::Rc;

use webview2_com::Microsoft::Web::WebView2::Win32::*;
use windows::Win32::Foundation::*;
use windows::Win32::UI::Controls::EM_LIMITTEXT;
use windows::Win32::UI::Controls::EM_SETSEL;
use windows::Win32::UI::Input::KeyboardAndMouse::*;
use windows::Win32::UI::Shell::{DefSubclassProc, SetWindowSubclass};
use windows::Win32::UI::WindowsAndMessaging::*;
use windows::core::{HSTRING, Interface, w};

use crate::app::app;
use crate::keys::Mods;
use crate::tabs::Tab;
use crate::util::narrow;
use crate::window::{Window, instance};
use crate::{on, once};

#[derive(Default)]
pub struct Find {
    pub edit: Cell<HWND>,
    pub open: Cell<bool>,
    pub count: Cell<i32>,
    pub at: Cell<i32>,
}

fn finder(t: &Tab) -> Option<ICoreWebView2Find> {
    t.web_as::<ICoreWebView2_28>().and_then(|w| unsafe { w.Find() }.ok())
}

/// Listens for how many matches there are.
pub fn wire(t: &Tab) {
    let Some(f) = finder(t) else { return };
    let id = t.id;
    on!(f, add_MatchCountChanged, FindMatchCountChangedEventHandler, |_, _| { counted(id) });
    on!(f, add_ActiveMatchIndexChanged, FindActiveMatchIndexChangedEventHandler, |_, _| { counted(id) });
}
fn counted(tab: i32) {
    let Some(t) = app().tab(tab).filter(|t| t.fronts()) else { return };
    if let (Some(w), Some(f)) = (t.win(), finder(&t)) {
        let (mut n, mut at) = (0, 0);
        unsafe {
            let _ = f.MatchCount(&mut n);
            let _ = f.ActiveMatchIndex(&mut at);
        }
        w.find.count.set(n);
        w.find.at.set(at);
        w.redraw(false);
    }
}

impl Window {
    pub fn find_text(&self) -> String {
        let mut b = [0u16; 1024];
        unsafe { GetWindowTextW(self.find.edit.get(), &mut b) };
        narrow(&b)
    }

    /// Opens the bar (0) or goes to the next (1) or previous (-1) match. False when the engine is too old to be
    /// asked; its own find bar then opens as usual.
    pub fn find(self: &Rc<Self>, dir: i32) -> bool {
        let Some(f) = self.active().and_then(|t| finder(&t)) else { return false };
        let k = &self.find;
        unsafe {
            if k.open.get() && dir != 0 {
                let _ = if dir > 0 { f.FindNext() } else { f.FindPrevious() };
                return true;
            }
            if k.edit.get().is_invalid() {
                let style = WS_CHILD | WINDOW_STYLE(ES_AUTOHSCROLL as u32);
                let e = CreateWindowExW(WINDOW_EX_STYLE(0), w!("EDIT"), None, style, 0, 0, 10, 10, Some(self.hwnd()), Some(HMENU(2 as _)), Some(instance()), None).unwrap_or_default();
                SendMessageW(e, EM_LIMITTEXT, Some(WPARAM(1000)), None);
                SendMessageW(e, WM_SETFONT, Some(WPARAM(self.fonts.get().edit.0 as usize)), None);
                let _ = SetWindowSubclass(e, Some(edit_proc), 1, 0);
                k.edit.set(e);
            }
            let fresh = !k.open.replace(true);
            k.count.set(0);
            self.layout();
            self.redraw(true);
            let _ = SetFocus(Some(k.edit.get()));
            SendMessageW(k.edit.get(), EM_SETSEL, None, Some(LPARAM(-1)));
            if fresh {
                self.find_changed();
            }
        }
        true
    }

    pub fn find_changed(&self) {
        let (Some(t), true) = (self.active(), self.find.open.get()) else { return };
        let Some(f) = finder(&t) else { return };
        let term = self.find_text();
        unsafe {
            if term.is_empty() {
                let _ = f.Stop();
                self.find.count.set(0);
                return self.redraw(false);
            }
            let Some(o) = app().env().and_then(|e| e.cast::<ICoreWebView2Environment15>().ok()).and_then(|e| e.CreateFindOptions().ok()) else { return };
            let _ = o.SetFindTerm(&HSTRING::from(term));
            let _ = o.SetSuppressDefaultFindDialog(true);
            let _ = o.SetShouldHighlightAllMatches(true);
            let id = t.id;
            let _ = f.Start(&o, once!(FindStartCompletedHandler, |_| { counted(id) }));
        }
    }

    pub fn close_find(&self) {
        if !self.find.open.replace(false) {
            return;
        }
        if let Some(f) = self.active().and_then(|t| finder(&t)) {
            let _ = unsafe { f.Stop() };
        }
        let had = unsafe { GetFocus() } == self.find.edit.get();
        self.layout();
        self.redraw(true);
        if had {
            let _ = unsafe { SetFocus(Some(self.hwnd())) }; // which hands it on to the page
        }
    }

    /// Keys that belong to the find bar while it has the focus.
    pub fn find_key(self: &Rc<Self>, vk: VIRTUAL_KEY, m: Mods) -> bool {
        match vk {
            _ if m.alt => return false,
            VK_ESCAPE => self.close_find(),
            VK_RETURN => return self.find(if m.shift { -1 } else { 1 }),
            VK_A if m.ctrl => drop(unsafe { SendMessageW(self.find.edit.get(), EM_SETSEL, None, Some(LPARAM(-1))) }),
            _ => return false,
        }
        true
    }
}

unsafe extern "system" fn edit_proc(h: HWND, m: u32, wp: WPARAM, lp: LPARAM, _: usize, _: usize) -> LRESULT {
    if m == WM_CHAR && [13, 10, 27, 9, 127].contains(&wp.0) {
        return LRESULT(0); // no beep
    }
    unsafe { DefSubclassProc(h, m, wp, lp) }
}
