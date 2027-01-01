//! The browser window: its state, what the mouse does in it, and its window procedure. `paint.rs` draws it.
use std::cell::{Cell, OnceCell, RefCell};
use std::rc::Rc;

use windows::Win32::Foundation::*;
use windows::Win32::Graphics::Dwm::*;
use windows::Win32::Graphics::Gdi::*;
use windows::Win32::System::LibraryLoader::GetModuleHandleW;
use windows::Win32::System::SystemServices::*;
use windows::Win32::UI::Controls::*;
use windows::Win32::UI::HiDpi::{GetDpiForWindow, GetSystemMetricsForDpi};
use windows::Win32::UI::Input::KeyboardAndMouse::*;
use windows::Win32::UI::Shell::{DragAcceptFiles, DragFinish, DragQueryFileW, HDROP, SetWindowSubclass};
use windows::Win32::UI::WindowsAndMessaging::*;
use windows::core::{BOOL, HSTRING, PCWSTR, PWSTR, w};

use crate::app::*;
use crate::find::Find;
use crate::gfx::*;
use crate::keys;
use crate::omnibox::Omni;
use crate::store::Bookmark;
use crate::tabs::{self, Tab, TabState};
use crate::util::*;
use crate::{adblock, extensions, omnibox, pages, passwords};

pub const CLASS: PCWSTR = w!("FeatherRustWindow");

#[derive(Clone, Copy, PartialEq, Eq, Default, Debug)]
#[rustfmt::skip]
pub enum Hit {
    #[default] None, Tab, TabClose, TabSound, NewTab, Min, Max, Close, Back, Forward, Reload, Home, Address, Lock, Star, Key, Shield, Store,
    Ext, Puzzle, Memory, Avatar, Menu, Bookmark, BookmarkMore, Tile, Retry, NewTabSearch,
    FindNext, FindPrevious, FindClose,
}
/// Something that can be pointed at: where it was drawn, what it is, and which one.
#[derive(Clone, Copy, Default)]
pub struct Hot {
    pub r: RECT,
    pub h: Hit,
    pub i: usize,
}

#[derive(Clone, Copy, Default)]
pub struct Fonts {
    pub normal: HFONT,
    pub bold: HFONT,
    pub small: HFONT,
    pub big: HFONT,
    pub edit: HFONT,
}

pub struct Window {
    hwnd: Cell<HWND>,
    edit: Cell<HWND>,
    tip: Cell<HWND>,
    pub profile: Rc<Profile>,
    pub incognito: bool,
    pub popup: bool, // a page's own small window, without tabs
    pub tabs: RefCell<Vec<Rc<Tab>>>,
    active: RefCell<Option<Rc<Tab>>>,
    pub dpi: Cell<i32>,
    pub full: Cell<bool>, // F11 or a page's full screen
    before: Cell<WINDOWPLACEMENT>,
    style_before: Cell<i32>,
    pub fonts: Cell<Fonts>,
    pub theme: Cell<Theme>,
    pub hots: RefCell<Vec<Hot>>, // filled while drawing, so what's shown and what's clickable can't disagree
    pub hot: Cell<(Hit, usize)>,
    pub down: Cell<(Hit, usize)>,
    pub tab_scroll: Cell<i32>,
    pub tab_w: Cell<i32>,
    pub dragging: Cell<bool>,
    pub address_end: Cell<i32>, // where the buttons inside the address bar begin
    down_at: Cell<POINT>,
    drag_dx: Cell<i32>,
    pub drag_x: Cell<i32>,
    tip_text: RefCell<Vec<u16>>,
    pub tiles: RefCell<Vec<String>>, // addresses on the new tab page
    pub omni: Omni,
    pub find: Find,
    pub offer: crate::last::Offer,
}

thread_local! {
    static CREATING: RefCell<Option<Rc<Window>>> = const { RefCell::new(None) };
    static CLASS_MADE: OnceCell<()> = const { OnceCell::new() };
    static TOAST: Cell<HWND> = const { Cell::new(HWND(std::ptr::null_mut())) };
    static TOAST_TEXT: RefCell<(String, HFONT)> = RefCell::new((String::new(), HFONT::default()));
}

pub fn instance() -> HINSTANCE {
    unsafe { GetModuleHandleW(None) }.map(|m| m.into()).unwrap_or_default()
}
pub fn point(lp: LPARAM) -> POINT {
    POINT { x: lp.0 as i16 as i32, y: (lp.0 >> 16) as i16 as i32 }
}

impl Window {
    pub fn hwnd(&self) -> HWND {
        self.hwnd.get()
    }
    pub fn edit(&self) -> HWND {
        self.edit.get()
    }
    pub fn active(&self) -> Option<Rc<Tab>> {
        self.active.borrow().clone()
    }
    pub fn set_active(&self, t: Option<Rc<Tab>>) {
        self.active.replace(t);
    }
    pub fn index(&self, t: &Tab) -> Option<usize> {
        self.tabs.borrow().iter().position(|x| x.id == t.id)
    }
    /// A length at this screen's scaling.
    pub fn s(&self, v: i32) -> i32 {
        (v * self.dpi.get() + 48).div_euclid(96)
    }
    pub fn set_title(&self, s: &str) {
        let _ = unsafe { SetWindowTextW(self.hwnd(), &HSTRING::from(s)) };
    }
    pub fn client(&self) -> RECT {
        let mut r = RECT::default();
        let _ = unsafe { GetClientRect(self.hwnd(), &mut r) };
        r
    }
    pub fn to_screen(&self, x: i32, y: i32) -> POINT {
        let mut p = POINT { x, y };
        let _ = unsafe { ClientToScreen(self.hwnd(), &mut p) };
        p
    }
    pub fn placement(&self) -> WINDOWPLACEMENT {
        if self.full.get() {
            return self.before.get();
        }
        let mut p = WINDOWPLACEMENT { length: size_of::<WINDOWPLACEMENT>() as u32, ..Default::default() };
        let _ = unsafe { GetWindowPlacement(self.hwnd(), &mut p) };
        p
    }

    // ------------------------------------------------------------ sizes

    pub fn strip_h(&self) -> i32 {
        self.s(if self.popup { 34 } else { 40 })
    }
    pub fn tool_h(&self) -> i32 {
        self.s(if self.popup { 36 } else { 44 })
    }
    pub fn bar_h(&self) -> i32 {
        let on_new_tab = || self.active().is_some_and(|t| t.state.get() == TabState::Empty) && !self.profile.bookmarks.borrow().bar.kids.is_empty();
        if !self.popup && (app().set.borrow().bookmarks_bar || on_new_tab()) { self.s(32) } else { 0 }
    }
    pub fn find_h(&self) -> i32 {
        if self.find.open.get() { self.s(40) } else { 0 }
    }
    pub fn top_h(&self) -> i32 {
        self.find_h() + if self.full.get() { 0 } else { self.strip_h() + self.tool_h() + self.bar_h() }
    }
    pub fn content(&self) -> RECT {
        let r = self.client();
        RECT { top: self.top_h().min(r.bottom), ..r }
    }

    fn make_fonts(&self) {
        let old = self.fonts.get();
        for f in [old.normal, old.bold, old.small, old.big, old.edit] {
            let _ = unsafe { DeleteObject(f.into()) };
        }
        let mk = |px: i32, weight: FONT_WEIGHT| unsafe { CreateFontW(-self.s(px), 0, 0, 0, weight.0 as i32, 0, 0, 0, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, 0, w!("Segoe UI")) };
        let f = Fonts { normal: mk(12, FW_NORMAL), bold: mk(12, FW_SEMIBOLD), small: mk(11, FW_NORMAL), big: mk(30, FW_SEMIBOLD), edit: mk(14, FW_NORMAL) };
        self.fonts.set(f);
        for e in [self.edit(), self.find.edit.get()].into_iter().filter(|e| !e.is_invalid()) {
            unsafe { SendMessageW(e, WM_SETFONT, Some(WPARAM(f.edit.0 as usize)), Some(LPARAM(1))) };
        }
    }
    pub fn pick_colors(&self) {
        let theme = app().set.borrow().theme;
        let t = Theme::new(theme == 2 || (theme == 0 && system_dark()), self.incognito);
        self.theme.set(t);
        let dark = BOOL::from(t.dark);
        let _ = unsafe { DwmSetWindowAttribute(self.hwnd(), DWMWA_USE_IMMERSIVE_DARK_MODE, &dark as *const BOOL as *const _, 4) };
        for e in [self.edit(), self.find.edit.get()].into_iter().filter(|e| !e.is_invalid()) {
            let _ = unsafe { InvalidateRect(Some(e), None, true) };
        }
    }

    /// Asks Windows to draw again: only the tabs and toolbar, or everything.
    pub fn redraw(&self, all: bool) {
        let mut r = self.client();
        if !all && !self.active().is_some_and(|t| t.state.get() == TabState::Empty || t.crashed.get()) {
            r.bottom = self.top_h();
        }
        let _ = unsafe { InvalidateRect(Some(self.hwnd()), Some(&r), false) };
    }

    /// Places the page and the address box.
    pub fn layout(&self) {
        let h = self.hwnd();
        if h.is_invalid() {
            return;
        }
        let c = self.content();
        if let Some(ctrl) = self.active().and_then(|t| t.ctrl()) {
            let mut old = RECT::default();
            unsafe {
                let _ = ctrl.Bounds(&mut old);
                if old != c {
                    let _ = ctrl.SetBounds(c);
                }
            }
        }
        // Drawing once, out of sight, says where everything is.
        unsafe {
            let dc = GetDC(Some(h));
            let m = CreateCompatibleDC(Some(dc));
            let b = CreateCompatibleBitmap(dc, 1, 1);
            let old = SelectObject(m, b.into());
            self.paint(m);
            SelectObject(m, old);
            let _ = DeleteObject(b.into());
            let _ = DeleteDC(m);
            ReleaseDC(Some(h), dc);
        }
        let pill = self.place(Hit::Address);
        let right = self.address_end.get();
        unsafe {
            if self.full.get() || pill.right <= pill.left {
                let _ = ShowWindow(self.edit(), SW_HIDE);
            } else {
                let (hh, x) = (self.s(20), pill.left + self.s(34));
                let y = pill.top + (pill.bottom - pill.top - hh) / 2;
                let _ = SetWindowPos(self.edit(), None, x, y, (right - x - self.s(6)).max(10), hh, SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
            }
        }
        let (find, y) = (self.find.edit.get(), self.top_h() - self.find_h());
        if self.find.open.get() {
            let _ = unsafe { SetWindowPos(find, None, self.s(42), y + self.s(10), (self.find_w() - self.s(98)).max(10), self.s(20), SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW) };
        } else if !find.is_invalid() {
            let _ = unsafe { ShowWindow(find, SW_HIDE) };
        }
        if self.list_open() {
            self.show_list();
        }
        self.place_offer();
    }

    pub fn find_w(&self) -> i32 {
        self.s(280).min(self.client().right - self.s(150))
    }

    pub fn at(&self, p: POINT) -> Hot {
        // Close and sound buttons are listed before the tab they sit on.
        self.hots.borrow().iter().find(|h| inside(&h.r, p.x, p.y)).copied().unwrap_or_default()
    }
    /// Where something is in the window. Empty when it isn't shown.
    pub fn place(&self, h: Hit) -> RECT {
        self.hots.borrow().iter().find(|k| k.h == h).map(|k| k.r).unwrap_or_default()
    }
    /// The point on the screen just under it, where its menu goes.
    pub fn below(&self, h: Hit, right: bool) -> POINT {
        let r = self.place(h);
        self.to_screen(if right { r.right } else { r.left }, r.bottom + self.s(2))
    }
    /// Opens a button's menu from the message loop: a menu runs a loop of its own, which may not happen inside
    /// an event of the engine.
    pub fn menu_later(&self, h: Hit) {
        let me = self.hwnd();
        post(move || {
            if let Some(w) = app().window(me) {
                let at = w.below(h, true);
                if h == Hit::Avatar { w.avatar_menu(at) } else { w.main_menu(at) }
            }
        });
    }

    // ------------------------------------------------------------ tooltips and short messages

    fn update_tip(&self, h: Hot) {
        let tab = || self.tabs.borrow().get(h.i).cloned();
        let s = match h.h {
            Hit::Tab => tab().map_or(String::new(), |t| {
                let mut s = if t.title.borrow().is_empty() { "New tab".to_string() } else { t.title() };
                if !t.url.borrow().is_empty() {
                    s = s + "\n" + &url_host(&t.url.borrow());
                }
                match t.state.get() {
                    TabState::Asleep => s += "\nAsleep to save memory",
                    TabState::Freed => s += "\nNot using memory. Opens when you pick it",
                    _ => {}
                }
                if t.audible.get() {
                    s += "\nPlaying sound";
                }
                s
            }),
            Hit::TabClose => "Close (Ctrl+W)".into(),
            Hit::TabSound => if tab().is_some_and(|t| t.muted.get()) { "Unmute this tab" } else { "Mute this tab" }.into(),
            Hit::NewTab => "New tab (Ctrl+T)".into(),
            Hit::Back => "Back (Alt+Left). Right-click for history".into(),
            Hit::Forward => "Forward (Alt+Right). Right-click for history".into(),
            Hit::Reload => if self.active().is_some_and(|t| t.loading.get()) { "Stop (Esc)" } else { "Reload (Ctrl+R)" }.into(),
            Hit::Home => "Home (Alt+Home)".into(),
            Hit::Star => "Bookmark this page (Ctrl+D)".into(),
            Hit::Key => "Fill in your saved password".into(),
            Hit::Shield => if self.active().is_some_and(|t| adblock::allowed(&t.url())) { "Ads are allowed on this site. Click to block them" } else { "Blocking ads and trackers. Click to allow them on this site" }.into(),
            Hit::Puzzle => "Extensions".into(),
            Hit::Ext => self.profile.exts.borrow().get(h.i).map(|e| e.name.clone()).unwrap_or_default(),
            Hit::Memory => "Memory all of Feather is using. Click for details".into(),
            Hit::Avatar => if self.incognito { "Incognito".into() } else { self.profile.name.borrow().clone() },
            Hit::Menu => "Menu (Alt+F)".into(),
            Hit::FindPrevious => "Previous (Shift+Enter)".into(),
            Hit::FindNext => "Next (Enter)".into(),
            Hit::FindClose => "Close (Esc)".into(),
            Hit::Lock => match self.active().map(|t| url_scheme(&t.url.borrow())).as_deref() {
                Some("https") => "The connection to this site is encrypted".into(),
                Some("http") => "Not secure: others on the network can read or change this page".into(),
                _ => String::new(),
            },
            Hit::Bookmark => self.profile.bookmarks.borrow().bar.kids.get(h.i).map(|b| if b.folder { b.title.clone() } else { format!("{}\n{}", b.title, clip(&b.url, 200)) }).unwrap_or_default(),
            Hit::Tile => self.tiles.borrow().get(h.i).map(|u| clip(u, 200)).unwrap_or_default(),
            _ => String::new(),
        };
        let s = wide(&s);
        if *self.tip_text.borrow() == s {
            return;
        }
        self.tip_text.replace(s);
        let ti = self.tool_info(h.r, PWSTR(self.tip_text.borrow().as_ptr() as *mut u16));
        let lp = Some(LPARAM(&ti as *const TTTOOLINFOW as isize));
        unsafe {
            SendMessageW(self.tip.get(), TTM_POP, None, None);
            SendMessageW(self.tip.get(), TTM_UPDATETIPTEXTW, None, lp);
            SendMessageW(self.tip.get(), TTM_NEWTOOLRECTW, None, lp);
        }
    }
    fn tool_info(&self, rect: RECT, text: PWSTR) -> TTTOOLINFOW {
        // Without the last field, which only newer tooltip controls accept.
        TTTOOLINFOW { cbSize: std::mem::offset_of!(TTTOOLINFOW, lpReserved) as u32, uFlags: TTF_SUBCLASS, hwnd: self.hwnd(), uId: 1, rect, lpszText: text, ..Default::default() }
    }

    /// A line at the bottom of the window that goes away by itself.
    pub fn toast(&self, text: &str) {
        let old = TOAST.get();
        if !old.is_invalid() {
            let _ = unsafe { DestroyWindow(old) };
        }
        let font = self.fonts.get().normal;
        TOAST_TEXT.replace((text.into(), font));
        let c = self.client();
        unsafe {
            let dc = GetDC(Some(self.hwnd()));
            let tw = Canvas::new(dc).text_width(text, font) + self.s(36);
            ReleaseDC(Some(self.hwnd()), dc);
            let p = self.to_screen((c.right - tw) / 2, c.bottom - self.s(64));
            let Ok(h) = CreateWindowExW(WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW, w!("FeatherRustToast"), None, WS_POPUP, p.x, p.y, tw, self.s(38), Some(self.hwnd()), None, Some(instance()), None) else { return };
            TOAST.set(h);
            SetWindowRgn(h, Some(CreateRoundRectRgn(0, 0, tw + 1, self.s(38) + 1, self.s(18), self.s(18))), false);
            let _ = ShowWindow(h, SW_SHOWNOACTIVATE);
            SetTimer(Some(h), 1, 4500, None);
        }
    }

    // ------------------------------------------------------------ clicks

    fn click(self: &Rc<Self>, k: Hot, middle: bool, ctrl: bool, shift: bool) {
        let a = app();
        let t = self.active();
        let tab = || self.tabs.borrow().get(k.i).cloned();
        let below = self.to_screen(k.r.left, k.r.bottom + self.s(2));
        let below_r = self.to_screen(k.r.right, k.r.bottom + self.s(2));
        let open = |url: &str| {
            if url.is_empty() {
            } else if shift && !ctrl {
                tabs::new_tab(&a.new_window(&self.profile, self.incognito), url, true);
            } else if middle || ctrl {
                tabs::new_tab_from(self, url, false);
            } else if let Some(t) = &t {
                tabs::go(t, url, true);
            }
        };
        match k.h {
            Hit::TabClose => tab().iter().for_each(|t| tabs::close(t, true)),
            Hit::Tab if middle => tab().iter().for_each(|t| tabs::close(t, true)),
            Hit::TabSound => tab().iter().for_each(|t| tabs::set_muted(t, !t.muted.get())),
            Hit::NewTab if !middle => drop(tabs::new_tab(self, "", true)),
            Hit::Back => t.iter().for_each(tabs::go_back),
            Hit::Forward => t.iter().for_each(tabs::go_forward),
            Hit::Reload => t.iter().for_each(|t| if t.loading.get() && t.has_page() { tabs::stop(t) } else { tabs::reload(t, ctrl || shift) }),
            Hit::Home => open(&keys::home()),
            Hit::Address | Hit::Lock | Hit::NewTabSearch => self.focus_address(true),
            Hit::Star => keys::bookmark_page(self),
            Hit::Key => passwords::press(self, below_r),
            Hit::Shield => t.iter().for_each(adblock::switch),
            Hit::Store => {
                let id = t.map(|t| extensions::store_id(&t.url.borrow())).unwrap_or_default();
                self.toast("Adding the extension…");
                let h = self.hwnd();
                extensions::install_from_store(&self.profile, &id, move |r| {
                    let Some(w) = app().window(h) else { return };
                    w.toast(&match r {
                        Ok(name) => format!("{name} was added. Find it under the puzzle button."),
                        Err(e) => {
                            crate::app::log(&format!("adding an extension from the store: {e}"));
                            e
                        }
                    });
                    app().refresh();
                });
            }
            Hit::Ext => {
                let id = self.profile.exts.borrow().get(k.i).map(|e| e.id.clone());
                if let Some(id) = id {
                    extensions::show_popup(self, &id, k.r);
                }
            }
            Hit::Puzzle => self.ext_menu(below_r),
            Hit::Memory => pages::open(self, "memory"),
            Hit::Avatar => self.avatar_menu(below_r),
            Hit::Menu => self.main_menu(below_r),
            Hit::Bookmark => {
                let b = self.profile.bookmarks.borrow().bar.kids.get(k.i).cloned();
                match b {
                    Some(b) if b.folder => self.folder_menu(&b, below),
                    Some(b) => open(&b.url),
                    None => {}
                }
            }
            Hit::BookmarkMore => {
                let kids = self.profile.bookmarks.borrow().bar.kids.get(k.i..).map(|k| k.to_vec()).unwrap_or_default();
                self.folder_menu(&Bookmark { kids, ..Bookmark::folder(0, "") }, below_r);
            }
            Hit::Tile => {
                let u = self.tiles.borrow().get(k.i).cloned().unwrap_or_default();
                open(&u);
            }
            Hit::FindPrevious => drop(self.find(-1)),
            Hit::FindNext => drop(self.find(1)),
            Hit::FindClose => self.close_find(),
            Hit::Retry => t.iter().for_each(|t| tabs::reload(t, false)),
            _ => {}
        }
    }

    pub fn set_full(&self, on: bool) {
        if self.full.get() == on {
            return;
        }
        let h = self.hwnd();
        unsafe {
            if on {
                self.before.set(self.placement());
                self.full.set(true);
                self.style_before.set(GetWindowLongW(h, GWL_STYLE));
                let r = monitor(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST)).rcMonitor;
                SetWindowLongW(h, GWL_STYLE, self.style_before.get() & !((WS_CAPTION | WS_THICKFRAME).0 as i32));
                let _ = SetWindowPos(h, Some(HWND_TOP), r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
            } else {
                self.full.set(false);
                if let Some(t) = self.active() {
                    t.fullscreen.set(false);
                }
                SetWindowLongW(h, GWL_STYLE, self.style_before.get());
                let _ = SetWindowPlacement(h, &self.before.get());
                let _ = SetWindowPos(h, None, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
            }
        }
        self.layout();
        self.redraw(true);
    }

    /// A page that can't be seen shouldn't cost anything: a minimised window hides it.
    fn follow_minimised(&self) {
        let Some(t) = self.active() else { return };
        if unsafe { IsIconic(self.hwnd()) }.as_bool() {
            tabs::hide(&t);
            t.hidden_since.set(0);
        } else {
            tabs::show(&t);
        }
    }

    // ------------------------------------------------------------ making one

    pub fn open(profile: Rc<Profile>, incognito: bool, popup: bool, at: Option<RECT>, show: SHOW_WINDOW_CMD) -> Rc<Window> {
        CLASS_MADE.with(|c| *c.get_or_init(register_classes));
        let w = Rc::new(Window {
            hwnd: Cell::default(),
            edit: Cell::default(),
            tip: Cell::default(),
            profile,
            incognito,
            popup,
            tabs: RefCell::default(),
            active: RefCell::default(),
            dpi: Cell::new(96),
            full: Cell::default(),
            before: Cell::default(),
            style_before: Cell::default(),
            fonts: Cell::default(),
            theme: Cell::default(),
            hots: RefCell::default(),
            hot: Cell::default(),
            down: Cell::default(),
            tab_scroll: Cell::default(),
            tab_w: Cell::default(),
            dragging: Cell::default(),
            address_end: Cell::default(),
            down_at: Cell::default(),
            drag_dx: Cell::default(),
            drag_x: Cell::default(),
            tip_text: RefCell::default(),
            tiles: RefCell::default(),
            omni: Omni::default(),
            find: Find::default(),
            offer: Default::default(),
        });
        app().windows.borrow_mut().push(w.clone());
        w.create(at, show);
        w
    }

    fn create(self: &Rc<Self>, at: Option<RECT>, show: SHOW_WINDOW_CMD) {
        unsafe {
            let at = at.filter(|r| !MonitorFromRect(r, MONITOR_DEFAULTTONULL).is_invalid());
            let (x, y, ww, hh) = at.map_or((CW_USEDEFAULT, CW_USEDEFAULT, 1200, 800), |r| (r.left, r.top, r.right - r.left, r.bottom - r.top));
            CREATING.replace(Some(self.clone()));
            let _ = CreateWindowExW(WINDOW_EX_STYLE(0), CLASS, &HSTRING::from(NAME), WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, x, y, ww, hh, None, None, Some(instance()), None);
            CREATING.take();
            let h = self.hwnd();
            self.dpi.set(match GetDpiForWindow(h) { 0 => 96, d => d as i32 });
            if at.is_none() {
                // A comfortable size at this screen's scaling, but never bigger than the screen.
                let mut r = RECT::default();
                let _ = GetWindowRect(h, &mut r);
                let m = monitor(MonitorFromWindow(h, MONITOR_DEFAULTTONEAREST)).rcWork;
                let _ = SetWindowPos(h, None, 0, 0, self.s(1200).min(m.right - r.left), self.s(800).min(m.bottom - r.top), SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
            }
            self.pick_colors();
            let edit = CreateWindowExW(WINDOW_EX_STYLE(0), w!("EDIT"), None, WS_CHILD | WINDOW_STYLE(ES_AUTOHSCROLL as u32), 0, 0, 10, 10, Some(h), Some(HMENU(1 as _)), Some(instance()), None).unwrap_or_default();
            self.edit.set(edit);
            SendMessageW(edit, EM_LIMITTEXT, Some(WPARAM(30000)), None);
            SendMessageW(edit, EM_SETMARGINS, Some(WPARAM((EC_LEFTMARGIN | EC_RIGHTMARGIN) as usize)), Some(LPARAM(0)));
            let _ = SetWindowSubclass(edit, Some(omnibox::edit_proc), 1, h.0 as usize);
            let tip = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, None, WS_POPUP | WINDOW_STYLE(TTS_ALWAYSTIP | TTS_NOPREFIX), 0, 0, 0, 0, Some(h), None, Some(instance()), None).unwrap_or_default();
            self.tip.set(tip);
            let empty = [0u16];
            let ti = self.tool_info(RECT::default(), PWSTR(empty.as_ptr() as *mut u16));
            SendMessageW(tip, TTM_ADDTOOLW, None, Some(LPARAM(&ti as *const _ as isize)));
            SendMessageW(tip, TTM_SETMAXTIPWIDTH, None, Some(LPARAM(self.s(360) as isize)));
            SendMessageW(tip, TTM_SETDELAYTIME, Some(WPARAM(TTDT_INITIAL as usize)), Some(LPARAM(600)));
            self.make_fonts();
            DragAcceptFiles(h, true);
            // A thin shadow, now that the title bar is gone.
            let _ = DwmExtendFrameIntoClientArea(h, &MARGINS { cyBottomHeight: 1, ..Default::default() });
            let _ = SetWindowPos(h, None, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_FRAMECHANGED);
            let _ = ShowWindow(h, show);
            let _ = UpdateWindow(h);
            let _ = SetForegroundWindow(h);
            if !self.popup {
                app().front.set(h);
            }
        }
    }

    // ------------------------------------------------------------ dragging tabs

    fn drag_to(&self, p: POINT) {
        let from = self.down.get().1;
        self.drag_x.set(p.x - self.drag_dx.get());
        // Swap once the dragged tab is over the middle of its neighbour.
        let mid = self.drag_x.get() + self.tab_w.get() / 2;
        let near = self.s(4);
        let to = self.hots.borrow().iter().filter(|k| k.h == Hit::Tab).find_map(|k| {
            let km = (k.r.left + k.r.right) / 2;
            ((k.i + 1 == from && mid < km + near) || (k.i == from + 1 && mid > km - near)).then_some(k.i)
        });
        if let Some(to) = to {
            let same = {
                let t = self.tabs.borrow();
                t[to].pinned.get() == t[from].pinned.get()
            };
            if same {
                tabs::move_tab(self, from, to);
                self.down.set((Hit::Tab, to));
            }
        }
        self.redraw(false);
    }
    /// Dropped away from the strip: into another window's tabs, or a new window.
    fn drop_tab(self: &Rc<Self>, i: usize, p: POINT) {
        let Some(t) = self.tabs.borrow().get(i).cloned() else { return };
        let sp = self.to_screen(p.x, p.y);
        let over = app().window(tabs::root_of(unsafe { WindowFromPoint(sp) })).filter(|x| {
            let mut q = sp;
            let _ = unsafe { ScreenToClient(x.hwnd(), &mut q) };
            x.hwnd() != self.hwnd() && !x.popup && q.y < x.strip_h() + x.s(20)
        });
        if let Some(x) = over {
            tabs::move_to_window(&t, &x, None);
        } else if self.tabs.borrow().len() > 1 {
            let mut r = RECT::default();
            let _ = unsafe { GetWindowRect(self.hwnd(), &mut r) };
            let (x, y) = (sp.x - self.s(120), sp.y - self.s(20));
            let n = Window::open(self.profile.clone(), self.incognito, false, Some(rect(x, y, x + r.right - r.left, y + r.bottom - r.top)), SW_SHOWNORMAL);
            tabs::move_to_window(&t, &n, Some(0));
        }
    }

    // ------------------------------------------------------------ messages

    /// Some(answer) when the message has been dealt with; None hands it to Windows.
    fn message(self: &Rc<Self>, m: u32, wp: WPARAM, lp: LPARAM) -> Option<isize> {
        let h = self.hwnd();
        let pt = point(lp);
        let def = || unsafe { DefWindowProcW(h, m, wp, lp) }.0;
        match m {
            WM_NCCALCSIZE if wp.0 != 0 => {
                // Our tabs go where the title bar would be; Windows keeps the borders for resizing.
                if self.full.get() {
                    return Some(0);
                }
                // Windows passes a pointer to these for this message.
                let p = unsafe { &mut *(lp.0 as *mut NCCALCSIZE_PARAMS) };
                let top = p.rgrc[0].top;
                def();
                p.rgrc[0].top = top;
                if self.placement().showCmd == SW_SHOWMAXIMIZED.0 as u32 || unsafe { IsZoomed(h) }.as_bool() {
                    p.rgrc[0].top += unsafe {
                        let d = GetDpiForWindow(h).max(96);
                        GetSystemMetricsForDpi(SM_CYFRAME, d) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, d)
                    };
                }
                Some(0)
            }
            WM_NCHITTEST => {
                let r = def();
                if r != HTCLIENT as isize || self.full.get() {
                    return Some(r);
                }
                let mut p = pt;
                let _ = unsafe { ScreenToClient(h, &mut p) };
                let on = match self.at(p).h {
                    Hit::Tab | Hit::TabClose | Hit::TabSound | Hit::NewTab => HTCLIENT,
                    _ if p.y < self.s(5) && !unsafe { IsZoomed(h) }.as_bool() => HTTOP,
                    Hit::Max => HTMAXBUTTON, // gives Windows 11's snap layouts
                    Hit::Min => HTMINBUTTON,
                    Hit::Close => HTCLOSE,
                    Hit::None if p.y < self.strip_h() => HTCAPTION,
                    _ => HTCLIENT,
                };
                Some(on as isize)
            }
            WM_NCMOUSEMOVE => {
                let k = caption_button(wp);
                if self.hot.get().0 != k {
                    self.hot.set((k, 0));
                    self.redraw(false);
                    self.update_tip(Hot::default());
                }
                track_leave(h, TME_LEAVE | TME_NONCLIENT);
                None
            }
            WM_NCMOUSELEAVE => {
                if matches!(self.hot.get().0, Hit::Max | Hit::Min | Hit::Close) {
                    self.hot.set((Hit::None, 0));
                    self.redraw(false);
                }
                None
            }
            WM_NCLBUTTONDOWN | WM_NCLBUTTONDBLCLK => {
                let k = caption_button(wp);
                if k != Hit::None {
                    self.down.set((k, 0));
                    return Some(0);
                }
                extensions::hide_popup();
                None
            }
            WM_NCLBUTTONUP => {
                let d = self.down.replace((Hit::None, 0)).0;
                if d == Hit::None || d != caption_button(wp) {
                    return None;
                }
                unsafe {
                    match d {
                        Hit::Max => drop(ShowWindow(h, if IsZoomed(h).as_bool() { SW_RESTORE } else { SW_MAXIMIZE })),
                        Hit::Min => drop(ShowWindow(h, SW_MINIMIZE)),
                        _ => drop(PostMessageW(Some(h), WM_CLOSE, WPARAM(0), LPARAM(0))),
                    }
                }
                Some(0)
            }
            WM_NCRBUTTONUP if wp.0 == HTCAPTION as usize => {
                unsafe {
                    let c = TrackPopupMenu(GetSystemMenu(h, false), TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, None, h, None);
                    if c.0 != 0 {
                        let _ = PostMessageW(Some(h), WM_SYSCOMMAND, WPARAM(c.0 as usize), LPARAM(0));
                    }
                }
                Some(0)
            }
            WM_NCACTIVATE => Some(unsafe { DefWindowProcW(h, m, wp, LPARAM(-1)) }.0), // no classic title bar
            WM_SYSCOMMAND if wp.0 & 0xFFF0 == SC_KEYMENU as usize && lp.0 == 0 => Some(0), // a lone Alt does nothing
            WM_ERASEBKGND => Some(1),
            WM_PAINT => {
                let mut ps = PAINTSTRUCT::default();
                unsafe {
                    let dc = BeginPaint(h, &mut ps);
                    let mut r = self.client();
                    if ps.rcPaint.bottom <= self.top_h() {
                        r.bottom = self.top_h().max(1);
                    }
                    buffered(dc, r, ps.rcPaint, |dc| self.paint(dc));
                    let _ = EndPaint(h, &ps);
                    if self.tabs.borrow().iter().any(|t| t.loading.get()) && !IsIconic(h).as_bool() {
                        SetTimer(Some(h), 1, 60, None);
                    } else {
                        let _ = KillTimer(Some(h), 1);
                    }
                }
                Some(0)
            }
            WM_TIMER if wp.0 == 1 => {
                let r = rect(0, 0, 1 << 20, if self.full.get() { 0 } else { self.strip_h() });
                let _ = unsafe { InvalidateRect(Some(h), Some(&r), false) };
                Some(0)
            }
            WM_SIZE => {
                if wp.0 != SIZE_MINIMIZED as usize {
                    self.layout();
                    self.redraw(true);
                }
                extensions::hide_popup();
                self.hide_list();
                self.follow_minimised();
                app().session_dirty.set(true);
                Some(0)
            }
            WM_MOVE | WM_MOVING => {
                if let Some(c) = self.active().and_then(|t| t.ctrl()) {
                    let _ = unsafe { c.NotifyParentWindowPositionChanged() };
                }
                self.hide_list();
                self.place_offer();
                app().session_dirty.set(true);
                None
            }
            WM_GETMINMAXINFO => {
                let i = unsafe { &mut *(lp.0 as *mut MINMAXINFO) };
                i.ptMinTrackSize = POINT { x: self.s(if self.popup { 260 } else { 420 }), y: self.s(240) };
                None
            }
            WM_DPICHANGED => {
                self.dpi.set((wp.0 >> 16) as i32);
                self.make_fonts();
                let r = unsafe { *(lp.0 as *const RECT) };
                let _ = unsafe { SetWindowPos(h, None, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE) };
                self.layout();
                self.redraw(true);
                Some(0)
            }
            WM_SETTINGCHANGE => {
                if lp.0 != 0 && unsafe { PCWSTR(lp.0 as *const u16).to_string() }.is_ok_and(|s| s == "ImmersiveColorSet") {
                    self.pick_colors();
                    self.redraw(true);
                }
                None
            }
            WM_ACTIVATE => {
                if wp.0 & 0xFFFF == WA_INACTIVE as usize {
                    self.hide_list();
                } else if !self.popup {
                    app().front.set(h);
                }
                None
            }
            WM_SETFOCUS => {
                if let Some(t) = self.active().filter(|_| !app().in_menu.get()) {
                    t.focus_page();
                }
                Some(0)
            }
            WM_CTLCOLOREDIT => {
                let (dc, th) = (HDC(wp.0 as *mut _), self.theme.get());
                let bg = if lp.0 == self.find.edit.get().0 as isize { th.pill } else if self.omni.in_edit.get() { if th.dark { th.pill } else { WHITE } } else if self.hot.get().0 == Hit::Address { th.pill_hover } else { th.pill };
                unsafe {
                    SetTextColor(dc, th.text);
                    SetBkColor(dc, bg);
                    SetDCBrushColor(dc, bg);
                    Some(GetStockObject(DC_BRUSH).0 as isize)
                }
            }
            WM_COMMAND if (wp.0 >> 16) as u32 == EN_CHANGE && lp.0 == self.edit().0 as isize => {
                self.address_changed();
                Some(0)
            }
            WM_COMMAND if (wp.0 >> 16) as u32 == EN_CHANGE && lp.0 == self.find.edit.get().0 as isize => {
                self.find_changed();
                Some(0)
            }
            WM_MOUSEMOVE => {
                let (d, di) = self.down.get();
                let far = (pt.x - self.down_at.get().x).abs() + (pt.y - self.down_at.get().y).abs() > self.s(6);
                if d == Hit::Tab && far && wp.0 as u32 & MK_LBUTTON.0 != 0 {
                    self.dragging.set(true);
                }
                if self.dragging.get() && di < self.tabs.borrow().len() {
                    self.drag_to(pt);
                    return Some(0);
                }
                let k = self.at(pt);
                let old = self.hot.replace((k.h, k.i));
                if old != (k.h, k.i) {
                    self.redraw(k.h == Hit::Tile || old.0 == Hit::Tile);
                    if k.h == Hit::Address || old.0 == Hit::Address {
                        let _ = unsafe { InvalidateRect(Some(self.edit()), None, true) };
                    }
                    self.update_tip(k);
                }
                track_leave(h, TME_LEAVE);
                Some(0)
            }
            WM_MOUSELEAVE => {
                if !self.dragging.get() && self.hot.replace((Hit::None, 0)).0 != Hit::None {
                    self.redraw(false);
                    let _ = unsafe { InvalidateRect(Some(self.edit()), None, true) };
                }
                Some(0)
            }
            WM_LBUTTONDOWN | WM_LBUTTONDBLCLK => {
                let was_open = extensions::hide_popup();
                let k = self.at(pt);
                if was_open && k.h == Hit::Ext {
                    return Some(0); // a second click on its button closes it
                }
                self.down.set((k.h, k.i));
                self.down_at.set(pt);
                unsafe { SetCapture(h) };
                let tab = self.tabs.borrow().get(k.i).cloned().filter(|_| k.h == Hit::Tab);
                if let Some(t) = tab {
                    self.drag_dx.set(pt.x - k.r.left);
                    tabs::activate(self, &t);
                } else if matches!(k.h, Hit::NewTab | Hit::TabClose | Hit::TabSound | Hit::Back | Hit::Forward | Hit::Reload | Hit::Home) && unsafe { GetFocus() } == self.edit() {
                    let _ = unsafe { SetFocus(Some(h)) };
                }
                self.redraw(false);
                Some(0)
            }
            WM_LBUTTONUP => {
                let (d, di) = self.down.replace((Hit::None, 0));
                let dragged = self.dragging.replace(false);
                unsafe {
                    if GetCapture() == h {
                        let _ = ReleaseCapture();
                    }
                }
                self.redraw(false);
                if dragged {
                    if pt.y < -self.s(40) || pt.y > self.strip_h() + self.s(60) || pt.x < -self.s(60) {
                        self.drop_tab(di, pt);
                    }
                    return Some(0);
                }
                let k = self.at(pt);
                if (k.h, k.i) == (d, di) {
                    self.click(k, false, wp.0 as u32 & MK_CONTROL.0 != 0, wp.0 as u32 & MK_SHIFT.0 != 0);
                }
                Some(0)
            }
            WM_CAPTURECHANGED => {
                if self.dragging.replace(false) {
                    self.down.set((Hit::None, 0));
                    self.redraw(false);
                }
                Some(0)
            }
            WM_MBUTTONUP => {
                let mut k = self.at(pt);
                if k.h == Hit::TabSound {
                    k.h = Hit::Tab;
                }
                if matches!(k.h, Hit::Tab | Hit::TabClose | Hit::Bookmark | Hit::Tile | Hit::Home) {
                    self.click(k, true, false, false);
                }
                Some(0)
            }
            WM_RBUTTONUP => {
                let k = self.at(pt);
                let sp = self.to_screen(pt.x, pt.y);
                match k.h {
                    Hit::Tab | Hit::TabClose | Hit::TabSound => self.tab_menu(k.i, sp),
                    Hit::Back | Hit::Forward => self.history_menu(k.h == Hit::Back, sp),
                    Hit::Bookmark => {
                        let id = self.profile.bookmarks.borrow().bar.kids.get(k.i).map(|b| b.id);
                        id.into_iter().for_each(|id| self.bookmark_menu(id, sp));
                    }
                    Hit::Ext => {
                        let id = self.profile.exts.borrow().get(k.i).map(|e| e.id.clone());
                        id.iter().for_each(|id| self.ext_item_menu(id, sp));
                    }
                    _ => {}
                }
                Some(0)
            }
            WM_MOUSEWHEEL => {
                let mut p = pt;
                let _ = unsafe { ScreenToClient(h, &mut p) };
                if (0..self.strip_h()).contains(&p.y) {
                    let turn = (wp.0 >> 16) as i16 as i32;
                    self.tab_scroll.set((self.tab_scroll.get() - turn * self.s(60) / 120).max(0));
                    self.hot.set((Hit::Tab, usize::MAX));
                    self.redraw(false);
                }
                Some(0)
            }
            WM_APPCOMMAND => {
                let t = self.active()?;
                match (lp.0 >> 16) as u32 & 0xFFF {
                    1 => tabs::go_back(&t),
                    2 => tabs::go_forward(&t),
                    _ => return None,
                }
                Some(1)
            }
            WM_XBUTTONUP => {
                if let Some(t) = self.active() {
                    if (wp.0 >> 16) as u16 == XBUTTON1 { tabs::go_back(&t) } else { tabs::go_forward(&t) }
                }
                Some(1)
            }
            WM_DROPFILES => {
                let d = HDROP(wp.0 as *mut _);
                let mut f = [0u16; 2048];
                let n = unsafe { DragQueryFileW(d, 0, Some(&mut f)) };
                unsafe { DragFinish(d) };
                if let Some(t) = self.active().filter(|_| n > 0) {
                    tabs::go(&t, &fix_url(&narrow(&f)), false);
                }
                Some(0)
            }
            WM_QUERYENDSESSION => {
                app().save_session();
                Some(1)
            }
            WM_CLOSE => {
                app().close_window(self);
                Some(0)
            }
            WM_DESTROY => {
                self.set_active(None);
                self.tabs.take();
                self.destroy_list();
                self.close_offer();
                Some(0)
            }
            WM_NCDESTROY => {
                let f = self.fonts.take();
                for f in [f.normal, f.bold, f.small, f.big, f.edit] {
                    let _ = unsafe { DeleteObject(f.into()) };
                }
                let a = app();
                a.windows.borrow_mut().retain(|x| x.hwnd() != h);
                if a.windows.borrow().is_empty() {
                    unsafe { PostQuitMessage(0) };
                } else if a.front().is_none() {
                    a.front.set(a.windows().iter().find(|x| !x.popup).map(|x| x.hwnd()).unwrap_or_default());
                }
                Some(0)
            }
            _ => None,
        }
    }
}

fn caption_button(wp: WPARAM) -> Hit {
    match wp.0 as u32 {
        HTMAXBUTTON => Hit::Max,
        HTMINBUTTON => Hit::Min,
        HTCLOSE => Hit::Close,
        _ => Hit::None,
    }
}
fn track_leave(h: HWND, flags: TRACKMOUSEEVENT_FLAGS) {
    let mut t = TRACKMOUSEEVENT { cbSize: size_of::<TRACKMOUSEEVENT>() as u32, dwFlags: flags, hwndTrack: h, dwHoverTime: 0 };
    let _ = unsafe { TrackMouseEvent(&mut t) };
}
pub fn monitor(m: HMONITOR) -> MONITORINFO {
    let mut i = MONITORINFO { cbSize: size_of::<MONITORINFO>() as u32, ..Default::default() };
    let _ = unsafe { GetMonitorInfoW(m, &mut i) };
    i
}
/// Draws out of sight and copies the result over at once, so nothing flickers.
pub fn buffered(dc: HDC, size: RECT, show: RECT, draw: impl FnOnce(HDC)) {
    if size.right <= 0 || size.bottom <= 0 {
        return;
    }
    unsafe {
        let m = CreateCompatibleDC(Some(dc));
        let b = CreateCompatibleBitmap(dc, size.right, size.bottom);
        let old = SelectObject(m, b.into());
        draw(m);
        let _ = BitBlt(dc, show.left, show.top, show.right - show.left, show.bottom - show.top, Some(m), show.left, show.top, SRCCOPY);
        SelectObject(m, old);
        let _ = DeleteObject(b.into());
        let _ = DeleteDC(m);
    }
}

fn register_classes() {
    unsafe {
        let i = instance();
        let icon = |cx, cy| LoadImageW(Some(i), PCWSTR(1 as _), IMAGE_ICON, GetSystemMetrics(cx), GetSystemMetrics(cy), LR_DEFAULTCOLOR).map(|h| HICON(h.0)).unwrap_or_default();
        let c = WNDCLASSEXW {
            cbSize: size_of::<WNDCLASSEXW>() as u32,
            style: CS_DBLCLKS,
            lpfnWndProc: Some(window_proc),
            hInstance: i,
            hCursor: LoadCursorW(None, IDC_ARROW).unwrap_or_default(),
            hIcon: icon(SM_CXICON, SM_CYICON),
            hIconSm: icon(SM_CXSMICON, SM_CYSMICON),
            lpszClassName: CLASS,
            ..Default::default()
        };
        RegisterClassExW(&c);
        simple_class(w!("FeatherRustToast"), toast_proc, WNDCLASS_STYLES(0));
        simple_class(omnibox::LIST_CLASS, omnibox::list_proc, CS_DROPSHADOW);
        simple_class(crate::last::OFFER_CLASS, crate::last::offer_proc, CS_DROPSHADOW);
        simple_class(extensions::POPUP_CLASS, extensions::popup_proc, CS_DROPSHADOW);
    }
}
type Proc = unsafe extern "system" fn(HWND, u32, WPARAM, LPARAM) -> LRESULT;
fn simple_class(name: PCWSTR, f: Proc, style: WNDCLASS_STYLES) {
    unsafe {
        let c = WNDCLASSW { style, lpfnWndProc: Some(f), hInstance: instance(), lpszClassName: name, hCursor: LoadCursorW(None, IDC_ARROW).unwrap_or_default(), ..Default::default() };
        RegisterClassW(&c);
    }
}

unsafe extern "system" fn window_proc(h: HWND, m: u32, wp: WPARAM, lp: LPARAM) -> LRESULT {
    if m == WM_NCCREATE {
        CREATING.with_borrow(|w| w.iter().for_each(|w| w.hwnd.set(h)));
    }
    let done = app().window(h).and_then(|w| w.message(m, wp, lp));
    done.map_or_else(|| unsafe { DefWindowProcW(h, m, wp, lp) }, LRESULT)
}

unsafe extern "system" fn toast_proc(h: HWND, m: u32, wp: WPARAM, lp: LPARAM) -> LRESULT {
    match m {
        WM_PAINT => unsafe {
            let mut ps = PAINTSTRUCT::default();
            let dc = BeginPaint(h, &mut ps);
            let mut r = RECT::default();
            let _ = GetClientRect(h, &mut r);
            {
                let g = Canvas::new(dc);
                g.fill(r, rgb(40, 46, 46));
                TOAST_TEXT.with_borrow(|t| g.text(&t.0, r, rgb(240, 244, 243), t.1, Align::Center));
            }
            let _ = EndPaint(h, &ps);
            return LRESULT(0);
        },
        WM_TIMER | WM_LBUTTONDOWN => {
            let _ = unsafe { DestroyWindow(h) };
            return LRESULT(0);
        }
        WM_DESTROY if TOAST.get() == h => TOAST.set(HWND::default()),
        WM_MOUSEACTIVATE => return LRESULT(MA_NOACTIVATE as isize),
        _ => {}
    }
    unsafe { DefWindowProcW(h, m, wp, lp) }
}
