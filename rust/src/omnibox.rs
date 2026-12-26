//! The address bar: what it shows, completing addresses, and the list of suggestions.
use std::cell::{Cell, RefCell};
use std::collections::HashSet;
use std::rc::Rc;
use std::sync::atomic::{AtomicI32, Ordering};

use serde_json::Value;
use windows::Win32::Foundation::*;
use windows::Win32::Graphics::Gdi::*;
use windows::Win32::System::DataExchange::{CloseClipboard, GetClipboardData, OpenClipboard};
use windows::Win32::System::Memory::{GlobalLock, GlobalUnlock};
use windows::Win32::System::Ole::CF_UNICODETEXT;
use windows::Win32::System::SystemServices::{MK_CONTROL, MK_SHIFT};
use windows::Win32::UI::Controls::{EM_GETSEL, EM_REPLACESEL, EM_SETSEL};
use windows::Win32::UI::Input::KeyboardAndMouse::*;
use windows::Win32::UI::Shell::{DefSubclassProc, RemoveWindowSubclass};
use windows::Win32::UI::WindowsAndMessaging::*;
use windows::core::{HSTRING, PCWSTR, w};

use crate::app::{app, background};
use crate::keys::Mods;
use crate::tabs::{self, TabState};
use crate::util::*;
use crate::window::{Hit, Window, buffered, instance, point};

#[derive(Clone, Copy, PartialEq, Debug)]
pub enum Kind {
    Search,
    Address,
    History,
    Bookmark,
    OpenTab(i32),
}
#[derive(Clone, Debug)]
pub struct Suggestion {
    pub kind: Kind,
    pub text: String,
    pub detail: String,
    pub url: String,
}
fn item(kind: Kind, text: &str, detail: &str, url: &str) -> Suggestion {
    Suggestion { kind, text: text.into(), detail: detail.into(), url: url.into() }
}

#[derive(Default)]
pub struct Omni {
    pub editing: Cell<bool>, // the text is the person's, not the page's address
    pub in_edit: Cell<bool>, // the box has the focus
    pub list: RefCell<Vec<Suggestion>>,
    pub picked: Cell<usize>,
    typed: RefCell<String>, // what the person typed, without the completed part
    window: Cell<HWND>,     // the list
    no_completion: Cell<bool>,
    ours: Cell<bool>, // the change to the text is being made by us
    turn: Cell<i32>,
    web: RefCell<Vec<String>>,
    completed: RefCell<Option<Suggestion>>, // the address the box was completed to
    pointer: Cell<POINT>, // where it was when the list last changed
}

pub const LIST_CLASS: PCWSTR = w!("FeatherRustList");

impl Window {
    pub fn edit_text(&self) -> String {
        unsafe {
            let mut b = vec![0u16; GetWindowTextLengthW(self.edit()) as usize + 1];
            GetWindowTextW(self.edit(), &mut b);
            narrow(&b)
        }
    }
    fn select(&self, from: i32, to: i32) {
        unsafe { SendMessageW(self.edit(), EM_SETSEL, Some(WPARAM(from as usize)), Some(LPARAM(to as isize))) };
    }
    fn set_text(&self, s: &str) {
        self.omni.no_completion.set(false);
        if self.edit_text() != s {
            self.omni.ours.set(true);
            let _ = unsafe { SetWindowTextW(self.edit(), &HSTRING::from(s)) };
            self.omni.ours.set(false);
        }
    }

    /// Shows the address of the tab in front, unless the person is typing.
    pub fn show_url(&self, force: bool) {
        let o = &self.omni;
        if self.edit().is_invalid() || (o.editing.get() && !force) {
            return;
        }
        let t = self.active();
        if let Some(text) = t.as_ref().and_then(|t| t.unfinished.take()) {
            o.editing.set(true);
            o.typed.replace(text.clone());
            return self.set_text(&text);
        }
        let url = t.as_ref().map(|t| t.url()).unwrap_or_default();
        if o.editing.get() && force && o.in_edit.get() && t.is_some() && url.is_empty() && !o.typed.borrow().is_empty() {
            return;
        }
        self.stop_editing();
        if o.in_edit.get() {
            self.set_text(&url);
            self.select(0, -1);
        } else {
            self.set_text(&pretty_url(&url));
            self.select(0, 0);
        }
    }
    pub fn stop_editing(&self) {
        self.omni.editing.set(false);
        self.omni.typed.take();
    }
    pub fn focus_address(&self, select_all: bool) {
        if self.full.get() {
            self.set_full(false);
        }
        let _ = unsafe { SetFocus(Some(self.edit())) };
        if select_all {
            self.select(0, -1);
        }
    }

    // ------------------------------------------------------------ typing

    pub fn address_changed(self: &Rc<Self>) {
        let o = &self.omni;
        if o.ours.get() {
            return;
        }
        o.editing.set(true);
        o.typed.replace(self.edit_text());
        o.turn.set(o.turn.get() + 1);
        o.web.take();
        self.build_suggestions(false);
        let q = o.typed.borrow().trim().to_string();
        // Ask the search engine for suggestions, as Chrome does; never from an incognito window, and never for
        // something that looks like an address with more than a host in it.
        let deep = looks_like_url(&q) && q.contains(['/', '?']);
        if !app().set.borrow().suggest || self.incognito || !(2..100).contains(&q.len()) || q.contains("://") || deep {
            return;
        }
        static LATEST: AtomicI32 = AtomicI32::new(0);
        let (turn, h) = (o.turn.get(), self.hwnd());
        LATEST.store(turn, Ordering::Relaxed);
        let ask = move || -> Option<Vec<String>> {
            std::thread::sleep(std::time::Duration::from_millis(120)); // wait for a pause in typing
            if LATEST.load(Ordering::Relaxed) != turn {
                return None;
            }
            let body = http_get(&format!("https://suggestqueries.google.com/complete/search?client=chrome&q={}", url_encode(&q)), 200_000)?;
            let j: Value = serde_json::from_slice(&body).ok()?;
            Some(j.get(1)?.as_array()?.iter().filter_map(|s| s.as_str().map(String::from)).take(6).collect())
        };
        background(ask, move |found| {
            let (Some(found), Some(w)) = (found, app().window(h)) else { return };
            if w.omni.turn.get() == turn && w.omni.editing.get() {
                w.omni.web.replace(found);
                w.build_suggestions(true);
            }
        });
    }

    /// Finishes the address of a site visited before: "git" becomes "github.com".
    fn complete(&self, q: &str) -> Option<Suggestion> {
        let o = &self.omni;
        let typed = o.typed.borrow().clone();
        if o.no_completion.get() || q != typed || q.contains(char::is_whitespace) {
            return None;
        }
        let lq = q.to_lowercase();
        let whole = q.contains('/');
        let (best, title, url) = {
            let history = self.profile.history.borrow();
            history.search(q, 12).into_iter().find_map(|v| {
                let p = pretty_url(&v.url).to_lowercase();
                let p = if whole { &p[..] } else { p.split('/').next()? };
                (p.len() > lq.len() && p.starts_with(&lq)).then(|| {
                    let scheme = if v.url.starts_with("http://") { "http://" } else { "https://" };
                    let www = if url_host(&v.url).starts_with("www.") && !p.starts_with("www.") { "www." } else { "" };
                    (p.to_string(), v.title.clone(), if whole { v.url.clone() } else { format!("{scheme}{www}{p}") })
                })
            })?
        };
        let mut end = 0u32;
        unsafe { SendMessageW(self.edit(), EM_GETSEL, None, Some(LPARAM(&mut end as *mut u32 as isize))) };
        let typed_len = typed.encode_utf16().count();
        if end as usize != typed_len {
            return None;
        }
        let shown = format!("{typed}{}", best.get(lq.len()..)?);
        o.ours.set(true);
        let _ = unsafe { SetWindowTextW(self.edit(), &HSTRING::from(&shown)) };
        self.select(shown.encode_utf16().count() as i32, typed_len as i32);
        o.ours.set(false);
        Some(item(Kind::History, &best, &title, &url))
    }

    /// `same_text`: only the list changes, not what's in the box.
    fn build_suggestions(&self, same_text: bool) {
        let o = &self.omni;
        let q = o.typed.borrow().trim().to_string();
        o.picked.set(0);
        if q.is_empty() {
            o.list.take();
            return self.hide_list();
        }
        let key = |u: &str| pretty_url(u).to_lowercase();
        let lq = q.to_lowercase();
        let matches = |title: &str, url: &str| title.to_lowercase().contains(&lq) || key(url).contains(&lq);
        let mut seen: HashSet<String> = HashSet::new();
        let mut l = vec![];
        let (search_name, search) = {
            let s = app().set.borrow();
            (format!("{} search", s.search_name), s.search_url(&q))
        };
        let as_search = item(Kind::Search, &q, &search_name, &search);
        let fixed = fix_url(&q);
        if !same_text {
            o.completed.replace(self.complete(&q));
            o.no_completion.set(false);
        }
        l.extend(o.completed.borrow().clone());
        l.push(if fixed.is_empty() { as_search.clone() } else { item(Kind::Address, &q, "", &fixed) });
        seen.extend(l.iter().map(|s| key(&s.url)));

        // Tabs that are already open.
        let front = self.active().map_or(0, |t| t.id);
        let mut left = 2;
        for w in app().windows().iter().filter(|w| w.incognito == self.incognito && w.profile.id == self.profile.id) {
            for t in w.tabs.borrow().iter() {
                let (title, url) = (t.title.borrow(), t.url.borrow());
                if left > 0 && t.id != front && !url.is_empty() && matches(&title, &url) && seen.insert(key(&url)) {
                    l.push(item(Kind::OpenTab(t.id), if title.is_empty() { &url } else { &title }, "Switch to this tab", &url));
                    left -= 1;
                }
            }
        }
        let mut add = |kind, max, all: Vec<(&str, &str)>| {
            let mut left = max;
            for (title, url) in all {
                if left > 0 && matches(title, url) | (kind == Kind::History) && seen.insert(key(url)) {
                    let short = pretty_url(url);
                    l.push(item(kind, if title.is_empty() { &short } else { title }, &short, url));
                    left -= 1;
                }
            }
        };
        let marks = self.profile.bookmarks.borrow();
        add(Kind::Bookmark, 2, marks.links().into_iter().map(|b| (&b.title[..], &b.url[..])).collect());
        let history = self.profile.history.borrow();
        add(Kind::History, 4, history.search(&q, 12).into_iter().map(|v| (&v.title[..], &v.url[..])).collect());
        for s in o.web.borrow().iter().filter(|s| s.to_lowercase() != lq) {
            if l.len() < 10 {
                l.push(item(Kind::Search, s, "", &app().set.borrow().search_url(s)));
            }
        }
        if !fixed.is_empty() && l.len() < 10 {
            l.push(as_search); // an address can also be a search
        }
        o.list.replace(l);
        self.show_list();
    }

    // ------------------------------------------------------------ going there

    fn pick(self: &Rc<Self>, i: usize, new_tab: bool, new_window: bool) {
        let Some(s) = self.omni.list.borrow().get(i).cloned() else { return };
        self.hide_list();
        self.stop_editing();
        let t = self.active();
        if let Kind::OpenTab(id) = s.kind {
            if let Some((o, w)) = app().tab(id).and_then(|o| o.win().map(|w| (o, w))) {
                tabs::activate(&w, &o);
                unsafe {
                    if IsIconic(w.hwnd()).as_bool() {
                        let _ = ShowWindow(w.hwnd(), SW_RESTORE);
                    }
                    let _ = SetForegroundWindow(w.hwnd());
                }
                if let Some(t) = t.filter(|t| t.state.get() == TabState::Empty) {
                    tabs::close(&t, false);
                }
                return;
            }
        }
        if new_window {
            tabs::new_tab(&app().new_window(&self.profile, self.incognito), &s.url, true);
        } else if new_tab {
            tabs::new_tab_from(self, &s.url, true);
        } else if let Some(t) = t {
            tabs::go(&t, &s.url, true);
        }
    }

    fn enter(self: &Rc<Self>, new_tab: bool, add_com: bool, new_window: bool) {
        let text = self.edit_text().trim().to_string();
        if text.is_empty() {
            return;
        }
        let o = &self.omni;
        if o.editing.get() && o.picked.get() < o.list.borrow().len() && !(add_com && !text.contains([' ', '.', '/', ':'])) {
            return self.pick(o.picked.get(), new_tab, new_window);
        }
        let url = match fix_url(&text) {
            _ if add_com && !text.contains([' ', '.', '/', ':']) => format!("https://www.{text}.com/"),
            u if u.is_empty() => app().set.borrow().search_url(&text),
            u => u,
        };
        o.list.replace(vec![item(Kind::Address, &text, "", &url)]);
        self.pick(0, new_tab, new_window);
    }

    /// Keys that belong to the address bar while it has the focus. The rest go to the shortcuts.
    pub fn address_key(self: &Rc<Self>, vk: VIRTUAL_KEY, m: Mods) -> bool {
        let o = &self.omni;
        let open = self.list_open();
        let leave = || self.active().iter().for_each(|t| t.focus_page());
        match vk {
            VK_RETURN => self.enter(m.alt, m.ctrl, m.shift && !m.ctrl && !m.alt),
            VK_ESCAPE if open => self.hide_list(),
            VK_ESCAPE if o.editing.get() => {
                self.stop_editing();
                self.show_url(true);
            }
            VK_ESCAPE => leave(),
            VK_DOWN | VK_UP if m.ctrl || m.alt => return false,
            VK_DOWN | VK_UP => {
                let n = o.list.borrow().len();
                if n == 0 || !o.editing.get() {
                    return true;
                }
                if !open {
                    self.show_list();
                    return true;
                }
                let i = (o.picked.get() + if vk == VK_DOWN { 1 } else { n - 1 }) % n;
                o.picked.set(i);
                let s = o.list.borrow()[i].clone();
                self.set_text(&if s.kind == Kind::Search || i == 0 { s.text } else { pretty_url(&s.url) });
                let end = i32::MAX;
                self.select(end, end);
                let _ = unsafe { InvalidateRect(Some(o.window.get()), None, false) };
            }
            VK_TAB if m.ctrl => return false,
            VK_TAB if open => return self.address_key(if m.shift { VK_UP } else { VK_DOWN }, Mods::default()),
            VK_TAB => leave(),
            VK_DELETE => {
                o.no_completion.set(true);
                let s = o.list.borrow().get(o.picked.get()).cloned();
                match s {
                    Some(s) if m.shift && !m.ctrl && open && s.kind == Kind::History => {
                        self.profile.history.borrow_mut().remove(&s.url); // forget this one
                        let typed = o.typed.borrow().clone();
                        self.set_text(&typed);
                        o.no_completion.set(true);
                        self.build_suggestions(false);
                    }
                    _ => return false,
                }
            }
            VK_BACK => {
                o.no_completion.set(true);
                if !m.ctrl {
                    return false;
                }
                unsafe {
                    SendMessageW(self.edit(), WM_KEYDOWN, Some(WPARAM(VK_LEFT.0 as usize)), None);
                    replace_selection(self.edit(), "");
                }
            }
            VK_A if m.ctrl && !m.alt => self.select(0, -1),
            _ => return false,
        }
        true
    }

    // ------------------------------------------------------------ the list

    pub fn list_open(&self) -> bool {
        let l = self.omni.window.get();
        !l.is_invalid() && unsafe { IsWindowVisible(l) }.as_bool()
    }
    pub fn show_list(&self) {
        let o = &self.omni;
        let n = o.list.borrow().len() as i32;
        if n == 0 || !o.in_edit.get() {
            return;
        }
        unsafe {
            if o.window.get().is_invalid() {
                o.window.set(CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, LIST_CLASS, None, WS_POPUP, 0, 0, 0, 0, Some(self.hwnd()), None, Some(instance()), None).unwrap_or_default());
            }
            if !self.list_open() {
                o.pointer.set(pointer());
            }
            let p = self.place(Hit::Address);
            let at = self.to_screen(p.left, p.bottom + self.s(4));
            let (w, h) = (p.right - p.left, n * self.s(36) + self.s(12));
            SetWindowRgn(o.window.get(), Some(CreateRoundRectRgn(0, 0, w + 1, h + 1, self.s(16), self.s(16))), false);
            let _ = SetWindowPos(o.window.get(), Some(HWND_TOP), at.x, at.y, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
            let _ = InvalidateRect(Some(o.window.get()), None, false);
        }
    }
    pub fn hide_list(&self) {
        if self.list_open() {
            let _ = unsafe { ShowWindow(self.omni.window.get(), SW_HIDE) };
        }
    }
    pub fn destroy_list(&self) {
        let l = self.omni.window.take();
        if !l.is_invalid() {
            let _ = unsafe { DestroyWindow(l) };
        }
    }
}

fn pointer() -> POINT {
    let mut p = POINT::default();
    let _ = unsafe { GetCursorPos(&mut p) };
    p
}

unsafe fn replace_selection(edit: HWND, s: &str) {
    let s = wide(s);
    unsafe { SendMessageW(edit, EM_REPLACESEL, Some(WPARAM(1)), Some(LPARAM(s.as_ptr() as isize))) };
}

pub unsafe extern "system" fn list_proc(h: HWND, m: u32, wp: WPARAM, lp: LPARAM) -> LRESULT {
    let owner = || app().window(unsafe { GetWindow(h, GW_OWNER) }.unwrap_or_default());
    let row = |w: &Window| ((point(lp).y - w.s(6)).max(0) / w.s(36)) as usize;
    match m {
        WM_MOUSEACTIVATE => return LRESULT(MA_NOACTIVATE as isize),
        WM_ERASEBKGND => return LRESULT(1),
        WM_PAINT => unsafe {
            let mut ps = PAINTSTRUCT::default();
            let dc = BeginPaint(h, &mut ps);
            if let Some(w) = owner() {
                let mut r = RECT::default();
                let _ = GetClientRect(h, &mut r);
                buffered(dc, r, r, |dc| w.paint_list(dc, r));
            }
            let _ = EndPaint(h, &ps);
        },
        WM_MOUSEMOVE => {
            // Windows also sends a "move" when the list changes under a still pointer; those are ignored.
            let at = pointer();
            if let Some(w) = owner().filter(|w| w.omni.pointer.replace(at) != at) {
                let i = row(&w);
                if i < w.omni.list.borrow().len() && w.omni.picked.replace(i) != i {
                    let _ = unsafe { InvalidateRect(Some(h), None, false) };
                }
            }
        }
        WM_LBUTTONUP | WM_MBUTTONUP => {
            if let Some(w) = owner() {
                let held = |k: u32| wp.0 as u32 & k != 0;
                w.pick(row(&w), m == WM_MBUTTONUP || held(MK_CONTROL.0), held(MK_SHIFT.0));
            }
        }
        _ => return unsafe { DefWindowProcW(h, m, wp, lp) },
    }
    LRESULT(0)
}

fn clipboard_text(h: HWND) -> String {
    unsafe {
        if OpenClipboard(Some(h)).is_err() {
            return String::new();
        }
        let mut s = String::new();
        if let Ok(g) = GetClipboardData(CF_UNICODETEXT.0 as u32) {
            let g = HGLOBAL(g.0);
            let p = GlobalLock(g) as *const u16;
            if !p.is_null() {
                s = PCWSTR(p).to_string().unwrap_or_default();
                let _ = GlobalUnlock(g);
            }
        }
        let _ = CloseClipboard();
        s
    }
}

/// The text box itself: an ordinary Windows one, with a few of a browser's habits.
pub unsafe extern "system" fn edit_proc(h: HWND, m: u32, wp: WPARAM, lp: LPARAM, _: usize, owner: usize) -> LRESULT {
    let usual = || unsafe { DefSubclassProc(h, m, wp, lp) };
    let w = app().window(HWND(owner as *mut _));
    match m {
        WM_CHAR if [13, 10, 27, 9, 127].contains(&wp.0) => return LRESULT(0),
        WM_SETFOCUS | WM_KILLFOCUS => {
            let r = usual();
            if let Some(w) = w {
                w.omni.in_edit.set(m == WM_SETFOCUS);
                if m == WM_KILLFOCUS {
                    w.hide_list();
                }
                if m == WM_SETFOCUS || !w.omni.editing.get() {
                    w.show_url(true);
                }
                w.redraw(false);
                let _ = unsafe { InvalidateRect(Some(h), None, true) };
            }
            return r;
        }
        // The first click selects everything.
        WM_LBUTTONDOWN if unsafe { GetFocus() } != h => {
            if let Some(w) = w {
                w.focus_address(true);
            }
            return LRESULT(0);
        }
        WM_PASTE => {
            // A pasted address may have line breaks in it.
            let text = clipboard_text(h);
            let line: String = text.trim().chars().filter(|c| !matches!(c, '\r' | '\n')).map(|c| if c == '\t' { ' ' } else { c }).collect();
            let mut s = &line[..];
            while s.get(..11).is_some_and(|p| p.eq_ignore_ascii_case("javascript:")) {
                s = s[11..].trim(); // a known way to trick people; Chrome drops it too
            }
            if let Some(w) = w {
                w.omni.no_completion.set(true);
            }
            unsafe { replace_selection(h, s) };
            return LRESULT(0);
        }
        WM_MOUSEWHEEL => return unsafe { SendMessageW(HWND(owner as *mut _), m, Some(wp), Some(lp)) },
        WM_NCDESTROY => {
            let _ = unsafe { RemoveWindowSubclass(h, Some(edit_proc), 1) };
        }
        _ => {}
    }
    usual()
}
