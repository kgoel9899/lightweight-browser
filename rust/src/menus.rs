//! Menus. These are ordinary Windows menus, so they cost nothing while closed.
use std::cell::RefCell;
use std::rc::Rc;

use windows::Win32::Foundation::{HWND, POINT};
use windows::Win32::Graphics::Gdi::ScreenToClient;
use windows::Win32::UI::Input::KeyboardAndMouse::*;
use windows::Win32::UI::WindowsAndMessaging::*;
use windows::core::HSTRING;

use crate::app::*;
use crate::gfx::rect;
use crate::keys::{self, CTRL, CTRL_SHIFT, Mods};
use crate::store::Bookmark;
use crate::tabs::{self, NavEntry, Tab, TabState};
use crate::util::*;
use crate::window::{Hit, Window};
use crate::{adblock, extensions, last, memory, pages};

type Action = Box<dyn FnOnce()>;

/// A menu being put together. Its parts share one list of actions, numbered from 1.
struct Menu {
    h: HMENU,
    actions: Rc<RefCell<Vec<Option<Action>>>>,
}
impl Menu {
    fn new() -> Menu {
        Menu { h: unsafe { CreatePopupMenu() }.unwrap_or_default(), actions: Rc::default() }
    }
    fn part(&self) -> Menu {
        Menu { actions: self.actions.clone(), ..Menu::new() }
    }
    fn item(&self, label: &str, on: bool, ticked: bool, f: impl FnOnce() + 'static) {
        let mut a = self.actions.borrow_mut();
        a.push(Some(Box::new(f)));
        let flags = MF_STRING | if on { MF_ENABLED } else { MF_GRAYED } | if ticked { MF_CHECKED } else { MF_UNCHECKED };
        let _ = unsafe { AppendMenuW(self.h, flags, a.len(), &HSTRING::from(label)) };
    }
    fn add(&self, label: &str, f: impl FnOnce() + 'static) {
        self.item(label, true, false, f);
    }
    fn add_if(&self, on: bool, label: &str, f: impl FnOnce() + 'static) {
        self.item(label, on, false, f);
    }
    fn note(&self, label: &str) {
        self.item(label, false, false, || {});
    }
    fn line(&self) {
        let _ = unsafe { AppendMenuW(self.h, MF_SEPARATOR, 0, None) };
    }
    fn sub(&self, label: &str, m: Menu) {
        let _ = unsafe { AppendMenuW(self.h, MF_POPUP, m.h.0 as usize, &HSTRING::from(label)) };
    }
    fn run(self, w: HWND, at: POINT, right: bool) {
        // Keys only reach a menu while the focus is in this program, and it's usually in the page, which isn't.
        let had = unsafe { GetFocus() };
        app().in_menu.set(true);
        let _ = unsafe { SetFocus(Some(w)) };
        let c = unsafe {
            let c = TrackPopupMenu(self.h, TPM_RETURNCMD | TPM_RIGHTBUTTON | if right { TPM_RIGHTALIGN } else { TPM_LEFTALIGN }, at.x, at.y, None, w, None);
            let _ = DestroyMenu(self.h);
            c.0 as usize
        };
        app().in_menu.set(false);
        if let Some(b) = app().window(w).filter(|_| unsafe { GetFocus() } == w) {
            if [b.edit(), b.find.edit.get()].contains(&had) && !had.is_invalid() {
                let _ = unsafe { SetFocus(Some(had)) };
            } else if let Some(t) = b.active() {
                t.focus_page();
            }
        }
        let f = if c > 0 { self.actions.borrow_mut().get_mut(c - 1).and_then(Option::take) } else { None };
        if let Some(f) = f {
            f();
        }
    }
}
/// A page title as a menu label: not too long, and without the characters that mean something to a menu.
fn label(s: &str) -> String {
    let mut t = clip(s, 59);
    if t.len() < s.len() {
        t.push('…');
    }
    t.replace('&', "&&").replace('\t', " ")
}
fn title_or_address(title: &str, url: &str) -> String {
    label(if title.is_empty() { pretty_url(url) } else { title.into() }.as_str())
}

fn fill_folder(m: &Menu, f: &Bookmark, w: &Rc<Window>, left: &mut i32) {
    for b in &f.kids {
        *left -= 1;
        if *left < 0 {
            return;
        }
        if b.folder {
            let s = m.part();
            fill_folder(&s, b, w, left);
            if b.kids.is_empty() {
                s.note("(empty)");
            }
            m.sub(&label(&b.title), s);
        } else {
            let (w, u) = (w.clone(), b.url.clone());
            m.add(&title_or_address(&b.title, &b.url), move || {
                if Mods::now().ctrl {
                    tabs::new_tab_from(&w, &u, false);
                } else if let Some(t) = w.active() {
                    tabs::go(&t, &u, true);
                }
            });
        }
    }
}

fn ask(w: &Window, text: &str) -> bool {
    unsafe { MessageBoxW(Some(w.hwnd()), &HSTRING::from(text), &HSTRING::from(NAME), MB_YESNO | MB_ICONQUESTION) == IDYES }
}
pub fn bring_front(h: HWND) {
    unsafe {
        if IsIconic(h).as_bool() {
            let _ = ShowWindow(h, SW_RESTORE);
        }
        let _ = SetForegroundWindow(h);
    }
}
/// Shows a window of a profile: one that's open, or a new one.
pub fn open_profile(p: &Rc<Profile>) {
    let open = app().windows().into_iter().find(|x| x.profile.id == p.id && !x.incognito && !x.popup);
    match open {
        Some(x) => bring_front(x.hwnd()),
        None => drop(tabs::new_tab(&app().new_window(p, false), "", true)),
    }
}
fn incognito(w: &Window, url: &str) {
    tabs::new_tab(&app().new_window(&w.profile, true), url, true);
}

const STORE: &str = "https://chromewebstore.google.com/";

impl Window {
    /// Makes a menu action that gets this window.
    fn does(self: &Rc<Self>, f: impl FnOnce(&Rc<Window>) + 'static) -> impl FnOnce() + 'static {
        let w = self.clone();
        move || f(&w)
    }
    /// ... that does what a shortcut does.
    fn key(self: &Rc<Self>, vk: VIRTUAL_KEY, m: Mods) -> impl FnOnce() + 'static {
        self.does(move |w| { keys::handle(w, vk, m, false); })
    }
    fn page(self: &Rc<Self>, name: &'static str) -> impl FnOnce() + 'static {
        self.does(move |w| pages::open(w, name))
    }

    pub fn main_menu(self: &Rc<Self>, at: POINT) {
        let (w, t) = (self, self.active());
        let has_page = t.as_ref().is_some_and(|t| t.has_page());
        let m = Menu::new();
        m.add("New &tab\tCtrl+T", w.does(|w| drop(tabs::new_tab(w, "", true))));
        m.add("&New window\tCtrl+N", w.does(|w| drop(tabs::new_tab(&app().new_window(&w.profile, false), "", true))));
        m.add("New &incognito window\tCtrl+Shift+N", w.does(|w| incognito(w, "")));
        m.line();
        if !w.incognito {
            let h = m.part();
            let closed = app().closed.borrow();
            h.add("History\tCtrl+H", w.page("history"));
            h.add_if(!closed.is_empty(), "Reopen closed tab\tCtrl+Shift+T", w.does(tabs::reopen_closed));
            match last::count() {
                0 => {}
                1 => h.add("Reopen last time’s tab", w.does(last::reopen)),
                n => h.add(&format!("Reopen last time’s {n} tabs"), w.does(last::reopen)),
            }
            h.line();
            for c in closed.iter().rev().take(8) {
                let u = c.url.clone();
                h.add(&title_or_address(&c.title, &c.url), w.does(move |w| drop(tabs::new_tab(w, &u, true))));
            }
            m.sub("&History", h);
        }
        m.add("&Downloads\tCtrl+J", w.does(|w| tabs::show_downloads(w)));

        let b = m.part();
        b.add_if(t.as_ref().is_some_and(|t| !t.url.borrow().is_empty()), "Bookmark this tab\tCtrl+D", w.does(keys::bookmark_page));
        b.add("Bookmark all tabs\tCtrl+Shift+D", w.does(keys::bookmark_all));
        b.add("Bookmark manager\tCtrl+Shift+O", w.page("bookmarks"));
        b.item("Show bookmarks bar\tCtrl+Shift+B", true, app().set.borrow().bookmarks_bar, keys::toggle_bookmarks_bar);
        b.line();
        fill_folder(&b, &w.profile.bookmarks.borrow().bar, w, &mut 200);
        m.sub("&Bookmarks", b);

        let e = m.part();
        e.add("Manage extensions", w.page("extensions"));
        e.add("Chrome Web Store", w.does(|w| drop(tabs::new_tab(w, STORE, true))));
        e.add("Import from Chrome…", w.page("import"));
        m.sub("&Extensions", e);
        m.add("&Clear browsing data…\tCtrl+Shift+Del", w.page("clear"));
        if let Some(t) = t.clone().filter(|t| !self.incognito && t.url().starts_with("http") && app().set.borrow().adblock) {
            m.item("Bloc&k ads on this site", true, !adblock::allowed(&t.url()), move || adblock::switch(&t));
        }
        m.line();

        let mut f = 1.0;
        if let Some(c) = t.as_ref().and_then(|t| t.ctrl()) {
            let _ = unsafe { c.ZoomFactor(&mut f) };
        }
        let z = m.part();
        z.add("Zoom in\tCtrl++", w.key(VK_ADD, CTRL));
        z.add("Zoom out\tCtrl+-", w.key(VK_SUBTRACT, CTRL));
        z.add("Actual size\tCtrl+0", w.key(VK_0, CTRL));
        z.add("Full screen\tF11", w.does(|w| w.set_full(!w.full.get())));
        m.sub(&format!("&Zoom ({:.0}%)", f * 100.0), z);
        m.add_if(has_page, "&Print…\tCtrl+P", w.key(VK_P, CTRL));
        m.add_if(has_page, "&Find in page\tCtrl+F", w.key(VK_F, CTRL));
        let k = m.part();
        k.add_if(has_page, "Save page as…\tCtrl+S", w.key(VK_S, CTRL));
        k.add_if(has_page, "View page source\tCtrl+U", w.key(VK_U, CTRL));
        k.add_if(has_page, "Developer tools\tCtrl+Shift+I", w.key(VK_I, CTRL_SHIFT));
        k.add_if(has_page, "Task manager\tShift+Esc", w.key(VK_ESCAPE, Mods { shift: true, ..Mods::default() }));
        k.add("Memory", w.page("memory"));
        k.add("Free up memory now", w.does(|w| {
            let n = memory::free_background();
            w.toast(if n > 0 { "Background tabs are giving their memory back. They open again when you pick them." } else { "No background tabs are using memory." });
        }));
        m.sub("More too&ls", k);
        m.line();
        m.add("&Settings", w.page("settings"));
        m.add("Hel&p and shortcuts\tF1", w.page("help"));
        m.line();
        m.add("E&xit", || app().quit());
        m.run(w.hwnd(), at, true);
    }

    pub fn tab_menu(self: &Rc<Self>, i: usize, at: POINT) {
        let w = self;
        let (t, n) = {
            let l = w.tabs.borrow();
            let Some(t) = l.get(i).cloned() else { return };
            (t, l.len())
        };
        let id = t.id;
        // The tab may be gone by the time something is picked.
        let with = |f: fn(&Rc<Window>, &Rc<Tab>)| {
            let w = w.clone();
            move || app().tab(id).iter().for_each(|t| f(&w, t))
        };
        let m = Menu::new();
        m.add("&New tab to the right", with(|w, t| drop(tabs::open_tab(w, "", true, w.index(t).map(|i| i + 1), None, None))));
        if n > 1 {
            m.add("&Move to new window", with(|w, t| tabs::move_to_window(t, &app().new_window(&w.profile, w.incognito), Some(0))));
        }
        m.line();
        m.add_if(t.state.get() != TabState::Empty, "&Reload\tCtrl+R", with(|_, t| tabs::reload(t, false)));
        m.add("&Duplicate", with(|w, t| {
            let n = tabs::open_tab(w, &t.url(), true, w.index(t).map(|i| i + 1), None, None);
            n.back.replace(t.back.borrow().clone());
        }));
        m.add(if t.pinned.get() { "Un&pin" } else { "&Pin" }, with(|w, t| tabs::set_pinned(w, t, !t.pinned.get())));
        m.add(if t.muted.get() { "Unmute site" } else { "Mute site" }, with(|_, t| tabs::set_muted(t, !t.muted.get())));
        m.add_if(!t.fronts() && t.has_page(), "&Free this tab's memory", with(|_, t| memory::free(t, true)));
        let host = url_host(&t.url.borrow());
        if !host.is_empty() && t.url.borrow().starts_with("http") {
            let never = app().set.borrow().never_sleep.contains(&host);
            m.item("Always keep this site awake", true, never, move || {
                let mut s = app().set.borrow_mut();
                if never { s.never_sleep.retain(|h| *h != host) } else { s.never_sleep.push(host) }
                s.save();
            });
        }
        m.line();
        m.add("&Close\tCtrl+W", with(|_, t| tabs::close(t, true)));
        m.add_if(n > 1, "Close &other tabs", with(|w, t| {
            tabs::activate(w, t);
            let l = w.tabs.borrow().clone();
            l.iter().filter(|x| x.id != t.id && !x.pinned.get()).for_each(|x| tabs::close(x, true));
        }));
        m.add_if(i + 1 < n, "Close tabs to the right", with(|w, t| {
            let Some(i) = w.index(t) else { return };
            if w.active().and_then(|a| w.index(&a)).is_some_and(|a| a > i) {
                tabs::activate(w, t);
            }
            let l = w.tabs.borrow()[i + 1..].to_vec();
            l.iter().for_each(|x| tabs::close(x, true));
        }));
        m.line();
        m.add_if(!app().closed.borrow().is_empty() || last::count() > 0, "Reopen closed tab\tCtrl+Shift+T", w.does(tabs::reopen_closed));
        m.add("Bookmark all tabs…\tCtrl+Shift+D", w.does(keys::bookmark_all));
        m.run(w.hwnd(), at, false);
    }

    fn open_options(self: &Rc<Self>, id: &str, options: &str) -> impl FnOnce() + 'static {
        let u = format!("chrome-extension://{id}/{options}");
        self.does(move |w| drop(tabs::new_tab(w, &u, true)))
    }
    fn flip_pin(self: &Rc<Self>, id: &str) -> impl FnOnce() + 'static {
        let id = id.to_string();
        self.does(move |w| extensions::set_pinned(&w.profile, &id, None))
    }

    pub fn ext_item_menu(self: &Rc<Self>, id: &str, at: POINT) {
        let w = self;
        let Some(e) = w.profile.ext(id) else { return };
        let m = Menu::new();
        if !e.popup.is_empty() {
            let id = id.to_string();
            m.add("Open", w.does(move |w| {
                let mut q = at;
                let _ = unsafe { ScreenToClient(w.hwnd(), &mut q) };
                extensions::show_popup(w, &id, rect(q.x - 10, q.y - 10, q.x, w.strip_h() + w.tool_h() - w.s(6)));
            }));
        }
        if !e.options.is_empty() {
            m.add("Options", w.open_options(id, &e.options));
        }
        m.add(if e.pinned { "Unpin from toolbar" } else { "Pin to toolbar" }, w.flip_pin(id));
        let i = id.to_string();
        m.add("Turn off", w.does(move |w| extensions::enable(&w.profile, &i, false)));
        let (i, name) = (id.to_string(), e.name.clone());
        m.add("Remove…", w.does(move |w| {
            if ask(w, &format!("Remove {name} from Feather?")) {
                extensions::remove(&w.profile, &i);
            }
        }));
        m.line();
        m.add("Manage extensions", w.page("extensions"));
        m.run(w.hwnd(), at, false);
    }

    pub fn ext_menu(self: &Rc<Self>, at: POINT) {
        let w = self;
        let m = Menu::new();
        let a = w.place(Hit::Puzzle);
        let exts = w.profile.exts.borrow().clone();
        for e in exts.iter().filter(|e| e.enabled) {
            let s = m.part();
            let id = e.id.clone();
            s.add_if(!e.popup.is_empty(), "Open", w.does(move |w| extensions::show_popup(w, &id, a)));
            s.add_if(!e.options.is_empty(), "Options", w.open_options(&e.id, &e.options));
            s.item("Pin to toolbar", true, e.pinned, w.flip_pin(&e.id));
            m.sub(&label(&e.name), s);
        }
        if !exts.iter().any(|e| e.enabled) {
            m.note("No extensions yet");
        }
        m.line();
        m.add("Import from Chrome…", w.page("import"));
        m.add("Chrome Web Store", w.does(|w| drop(tabs::new_tab(w, STORE, true))));
        m.add("Manage extensions", w.page("extensions"));
        m.run(w.hwnd(), at, true);
    }

    pub fn avatar_menu(self: &Rc<Self>, at: POINT) {
        let w = self;
        let m = Menu::new();
        if !w.incognito {
            m.add("Sign in to Google…", w.does(|w| drop(tabs::new_tab_from(w, "https://accounts.google.com/", true))));
            m.add("Passwords", w.page("passwords"));
            m.line();
        }
        for p in app().profiles.borrow().iter() {
            let q = p.clone();
            m.item(&label(&p.name.borrow()), true, p.id == w.profile.id && !w.incognito, move || open_profile(&q));
        }
        m.line();
        m.add("Add or change profiles…", w.page("profiles"));
        m.add("New incognito window\tCtrl+Shift+N", w.does(|w| incognito(w, "")));
        m.run(w.hwnd(), at, true);
    }

    pub fn bookmark_menu(self: &Rc<Self>, id: i64, at: POINT) {
        let w = self;
        let Some(b) = w.profile.bookmarks.borrow().find(id).cloned() else { return };
        let m = Menu::new();
        if !b.folder {
            let (u, u2, u3) = (b.url.clone(), b.url.clone(), b.url.clone());
            m.add("Open in new tab", w.does(move |w| drop(tabs::new_tab_from(w, &u, false))));
            m.add("Open in new window", w.does(move |w| drop(tabs::new_tab(&app().new_window(&w.profile, false), &u2, true))));
            m.add("Open in incognito window", w.does(move |w| incognito(w, &u3)));
            m.line();
        }
        m.add("Edit…", w.page("bookmarks"));
        let full = b.folder && !b.kids.is_empty();
        m.add(if b.folder { "Remove folder and its bookmarks…" } else { "Remove bookmark" }, w.does(move |w| {
            if full && !ask(w, "Remove this folder and everything in it?") {
                return;
            }
            {
                let mut b = w.profile.bookmarks.borrow_mut();
                b.remove(id);
                b.save();
            }
            app().refresh();
        }));
        m.line();
        m.add("Bookmark manager\tCtrl+Shift+O", w.page("bookmarks"));
        m.item("Show bookmarks bar\tCtrl+Shift+B", true, app().set.borrow().bookmarks_bar, keys::toggle_bookmarks_bar);
        m.run(w.hwnd(), at, false);
    }

    pub fn folder_menu(self: &Rc<Self>, f: &Bookmark, at: POINT) {
        let m = Menu::new();
        fill_folder(&m, f, self, &mut 400);
        if f.kids.is_empty() {
            m.note("(empty)");
        }
        m.run(self.hwnd(), at, false);
    }

    pub fn pick_menu(&self, items: Vec<(String, Action)>, at: POINT) {
        let m = Menu::new();
        for (name, f) in items {
            m.add(&label(&name), f);
        }
        m.run(self.hwnd(), at, true);
    }

    /// The pages behind the back or forward button.
    pub fn history_menu(self: &Rc<Self>, back: bool, at: POINT) {
        let Some(t) = self.active() else { return };
        let (id, h) = (t.id, self.hwnd());
        let show = move |live: Vec<NavEntry>| {
            let Some(t) = app().tab(id) else { return };
            let mut all = if back { t.back.borrow().clone() } else { live.clone() };
            all.extend(if back { live } else { t.forward.borrow().iter().rev().cloned().collect() });
            if back {
                all.reverse();
            }
            let m = Menu::new();
            for e in all.into_iter().take(12) {
                m.add(&title_or_address(&e.title, &e.url), move || app().tab(id).iter().for_each(|t| tabs::go(t, &e.url, false)));
            }
            m.run(h, at, false);
        };
        match t.web() {
            None => show(vec![]),
            Some(web) => tabs::page_history(&web, move |b: Vec<NavEntry>, f: Vec<NavEntry>| post(move || show(if back { b } else { f }))),
        }
    }
}

