//! Keyboard shortcuts: the same as Chrome's on Windows.
use std::rc::Rc;

use webview2_com::Microsoft::Web::WebView2::Win32::*;
use windows::Win32::Foundation::{LPARAM, WPARAM};
use windows::Win32::UI::Controls::Dialogs::*;
use windows::Win32::UI::Input::KeyboardAndMouse::*;
use windows::Win32::UI::WindowsAndMessaging::{PostMessageW, SetWindowTextW, WM_CLOSE};
use windows::core::{PCWSTR, PWSTR, w};

use crate::app::app;
use crate::pages;
use crate::store::Bookmark;
use crate::tabs::{self, Tab};
use crate::util::*;
use crate::window::{Hit, Window};

#[derive(Clone, Copy, Default)]
pub struct Mods {
    pub ctrl: bool,
    pub shift: bool,
    pub alt: bool,
    pub alt_gr: bool,
}
impl Mods {
    pub fn now() -> Mods {
        let down = |k: VIRTUAL_KEY| unsafe { GetKeyState(k.0 as i32) } < 0;
        let (ctrl, alt) = (down(VK_CONTROL), down(VK_MENU));
        Mods { ctrl, alt, shift: down(VK_SHIFT), alt_gr: ctrl && alt && down(VK_RMENU) }
    }
}
pub const CTRL: Mods = Mods { ctrl: true, shift: false, alt: false, alt_gr: false };
pub const CTRL_SHIFT: Mods = Mods { ctrl: true, shift: true, alt: false, alt_gr: false };

/// Finding goes through our own bar. False hands the key to the page, whose engine then opens its own.
fn find(w: &Rc<Window>, dir: i32, from_page: bool) -> bool {
    if w.find(dir) {
        return true;
    }
    if !from_page {
        w.active().iter().for_each(|t| t.focus_page());
    }
    !from_page
}

/// What the person last used on this site.
pub fn apply_zoom(t: &Tab, w: &Window) {
    let z = w.profile.zoom_for(&t.url.borrow());
    if let Some(c) = t.ctrl().filter(|_| t.zoom.replace(z) != z) {
        let _ = unsafe { c.SetZoomFactor(z) };
    }
}
pub fn zoom(t: &Tab, dir: i32) {
    const STEPS: [f64; 17] = [0.25, 0.33, 0.5, 0.67, 0.75, 0.8, 0.9, 1.0, 1.1, 1.25, 1.5, 1.75, 2.0, 2.5, 3.0, 4.0, 5.0];
    let Some(c) = t.ctrl() else { return };
    let mut z = 1.0;
    let _ = unsafe { c.ZoomFactor(&mut z) };
    let to = match dir {
        1 => STEPS.into_iter().find(|v| *v > z + 0.01).unwrap_or(5.0),
        -1 => STEPS.into_iter().rev().find(|v| *v < z - 0.01).unwrap_or(0.25),
        _ => 1.0,
    };
    t.zoom.set(to);
    let _ = unsafe { c.SetZoomFactor(to) };
    let (host, Some(w)) = (url_host(&t.url.borrow()), t.win()) else { return };
    if w.incognito || host.is_empty() {
        return;
    }
    if let Some(o) = w.profile.zooms.borrow_mut().as_object_mut() {
        if to == 1.0 { o.remove(&host) } else { o.insert(host.clone(), to.into()) };
    }
    w.profile.save_zooms();
    for x in app().tabs().iter().filter(|x| x.id != t.id && url_host(&x.url.borrow()) == host) {
        if let Some(v) = x.win().filter(|v| !v.incognito && v.profile.id == w.profile.id) {
            apply_zoom(x, &v);
        }
    }
}

/// Windows' own "open file" box. `filter` is pairs of names and patterns, each ending in a zero.
pub fn pick_file(w: &Window, filter: PCWSTR) -> Option<String> {
    let mut f = [0u16; 4096];
    let mut o = OPENFILENAMEW { lStructSize: size_of::<OPENFILENAMEW>() as u32, hwndOwner: w.hwnd(), lpstrFile: PWSTR(f.as_mut_ptr()), nMaxFile: 4096, lpstrFilter: filter, Flags: OFN_FILEMUSTEXIST | OFN_NOCHANGEDIR, ..Default::default() };
    unsafe { GetOpenFileNameW(&mut o) }.as_bool().then(|| narrow(&f))
}

pub fn bookmark_page(w: &Rc<Window>) {
    let Some(t) = w.active().filter(|t| !t.url.borrow().is_empty()) else { return };
    let url = t.url();
    let saved = w.profile.bookmarks.borrow().find_url(&url).map(|b| b.id);
    if let Some(id) = saved {
        return w.bookmark_menu(id, w.below(Hit::Star, false));
    }
    {
        let mut b = w.profile.bookmarks.borrow_mut();
        let id = b.new_id();
        b.bar.kids.push(Bookmark::link(id, &t.title.borrow(), &url));
        b.save();
    }
    w.redraw(true);
    w.toast("Added to bookmarks. Press Ctrl+D again to change it.");
}
pub fn bookmark_all(w: &Rc<Window>) {
    let tabs = w.tabs.borrow().clone();
    let n = {
        let mut b = w.profile.bookmarks.borrow_mut();
        let id = b.new_id();
        let mut f = Bookmark::folder(id, "Tabs");
        for t in tabs.iter().filter(|t| !t.url.borrow().is_empty()) {
            let id = b.new_id();
            f.kids.push(Bookmark::link(id, &t.title.borrow(), &t.url.borrow()));
        }
        let n = f.kids.len();
        if n > 0 {
            b.bar.kids.push(f);
            b.save();
        }
        n
    };
    if n > 0 {
        w.redraw(true);
        w.toast(&format!("Bookmarked {n} tabs in a folder called Tabs."));
    }
}

pub fn home() -> String {
    let h = app().set.borrow().home.clone();
    if h.is_empty() { "feather://newtab".into() } else { h }
}
pub fn toggle_bookmarks_bar() {
    {
        let mut s = app().set.borrow_mut();
        s.bookmarks_bar = !s.bookmarks_bar;
        s.save();
    }
    app().refresh();
}
pub fn print(t: &Tab, system: bool) {
    if let Some(x) = t.web_as::<ICoreWebView2_16>() {
        let _ = unsafe { x.ShowPrintUI(if system { COREWEBVIEW2_PRINT_DIALOG_KIND_SYSTEM } else { COREWEBVIEW2_PRINT_DIALOG_KIND_BROWSER }) };
    }
}
pub fn dev_tools(t: &Tab) {
    if let Some(x) = t.web() {
        let _ = unsafe { x.OpenDevToolsWindow() };
    }
}

/// Does what a shortcut is for. False for keys that the page or the address bar should get.
pub fn handle(w: &Rc<Window>, vk: VIRTUAL_KEY, m: Mods, from_page: bool) -> bool {
    let t = w.active();
    let on = |f: &dyn Fn(&Rc<Tab>)| t.iter().for_each(f);
    let n = w.tabs.borrow().len();
    let at = t.as_ref().and_then(|t| w.index(t)).unwrap_or(0);
    let show = |i: usize| {
        let x = w.tabs.borrow().get(i).cloned();
        if let Some(x) = x {
            tabs::activate(w, &x);
        }
    };
    let close_window = || drop(unsafe { PostMessageW(Some(w.hwnd()), WM_CLOSE, WPARAM(0), LPARAM(0)) });
    let Mods { ctrl, shift, alt, .. } = m;

    if !ctrl && !alt {
        match vk {
            VK_F1 => drop(tabs::new_tab(w, "feather://help", true)),
            VK_F3 => return find(w, if shift { -1 } else { 1 }, from_page),
            VK_F5 => on(&|t| tabs::reload(t, shift)),
            VK_F6 if unsafe { GetFocus() } == w.edit() && t.as_ref().is_some_and(|t| t.ctrl().is_some()) => on(&|t| t.focus_page()),
            VK_F6 => w.focus_address(true),
            VK_F10 => w.menu_later(Hit::Menu),
            VK_F11 if !shift => w.set_full(!w.full.get()),
            VK_F12 => on(&|t| dev_tools(t)),
            VK_BROWSER_BACK => on(&tabs::go_back),
            VK_BROWSER_FORWARD => on(&tabs::go_forward),
            VK_BROWSER_REFRESH => on(&|t| tabs::reload(t, false)),
            VK_BROWSER_HOME => on(&|t| tabs::go(t, &home(), false)),
            VK_ESCAPE if shift => match t.as_ref().and_then(|t| t.web_as::<ICoreWebView2_6>()) {
                Some(x) => drop(unsafe { x.OpenTaskManagerWindow() }),
                None => pages::open(w, "memory"),
            },
            VK_ESCAPE if w.full.get() && t.as_ref().is_some_and(|t| !t.fullscreen.get()) => w.set_full(false),
            VK_ESCAPE if t.as_ref().is_some_and(|t| t.loading.get() && t.has_page()) => on(&|t| tabs::stop(t)),
            _ => return false,
        }
        return true;
    }

    if alt && !ctrl {
        match vk {
            VK_LEFT => on(&tabs::go_back),
            VK_RIGHT => on(&tabs::go_forward),
            VK_HOME => on(&|t| tabs::go(t, &home(), false)),
            VK_D => w.focus_address(true),
            VK_E | VK_F => w.menu_later(Hit::Menu),
            VK_T if shift => w.focus_address(true),
            VK_F4 => close_window(),
            _ => return false,
        }
        return true;
    }
    if alt {
        return false;
    }

    match vk {
        VK_T if shift => tabs::reopen_closed(w),
        VK_T if w.popup => {}
        VK_T => drop(tabs::new_tab(w, "", true)),
        VK_N => drop(tabs::new_tab(&app().new_window(&w.profile, shift || w.incognito), "", true)),
        VK_W if shift => close_window(),
        VK_W | VK_F4 => on(&|t| tabs::close(t, true)),
        VK_TAB => show((at + if shift { n - 1 } else { 1 }) % n),
        VK_NEXT if shift => tabs::move_tab(w, at, at + 1),
        VK_NEXT => show((at + 1) % n),
        VK_PRIOR if shift => tabs::move_tab(w, at, at.wrapping_sub(1)),
        VK_PRIOR => show((at + n - 1) % n),
        k if !shift && (VK_1.0..=VK_8.0).contains(&k.0) => show((vk.0 - VK_1.0) as usize),
        VK_9 if !shift => show(n - 1),
        k if (VK_NUMPAD1.0..=VK_NUMPAD8.0).contains(&k.0) => show((vk.0 - VK_NUMPAD1.0) as usize),
        VK_NUMPAD9 => show(n - 1),
        VK_L if !shift => w.focus_address(true),
        VK_K | VK_E if !shift => {
            w.focus_address(true);
            let _ = unsafe { SetWindowTextW(w.edit(), w!("")) };
        }
        VK_R => on(&|t| tabs::reload(t, shift)),
        VK_F5 => on(&|t| tabs::reload(t, true)),
        VK_D if shift => bookmark_all(w),
        VK_D => bookmark_page(w),
        VK_H if !shift => pages::open(w, "history"),
        VK_J if shift => on(&|t| dev_tools(t)),
        VK_J => tabs::show_downloads(w),
        VK_I if shift => on(&|t| dev_tools(t)),
        VK_O if shift => pages::open(w, "bookmarks"),
        VK_O => {
            let f = pick_file(w, w!("Pages and documents\0*.htm;*.html;*.pdf;*.svg;*.txt;*.png;*.jpg;*.jpeg;*.gif;*.webp;*.mp4;*.webm;*.json;*.xml\0All files\0*.*\0"));
            if let (Some(f), Some(t)) = (f, w.active()) {
                tabs::go(&t, &fix_url(&f), false);
            }
        }
        VK_B if shift => toggle_bookmarks_bar(),
        VK_M if shift => w.menu_later(Hit::Avatar),
        VK_DELETE if shift => pages::open(w, "clear"),
        VK_U if !shift => on(&|t| {
            let url = t.url();
            if url.starts_with("http") {
                tabs::new_tab_from(w, &format!("view-source:{url}"), true);
            }
        }),
        VK_S if !shift => on(&|t| {
            if let Some(x) = t.web_as::<ICoreWebView2_25>() {
                let _ = unsafe { x.ShowSaveAsUI(None) };
            }
        }),
        VK_F if !shift => return find(w, 0, from_page),
        VK_G => return find(w, if shift { -1 } else { 1 }, from_page),
        VK_P if !from_page || shift => on(&|t| print(t, shift)),
        VK_ADD | VK_OEM_PLUS => on(&|t| zoom(t, 1)),
        VK_SUBTRACT | VK_OEM_MINUS => on(&|t| zoom(t, -1)),
        VK_0 | VK_NUMPAD0 => on(&|t| zoom(t, 0)),
        _ => return false,
    }
    true
}

