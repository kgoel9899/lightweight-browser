//! What the whole browser shares: the settings, profiles and windows, and passing work between threads.
//!
//! Everything with a window or a page lives on one thread, the main one. It is reached through `app()`, and
//! what changes is kept in `Cell`s and `RefCell`s that are only ever borrowed for a moment, never across a
//! call into Windows or the engine, because both can call straight back into us.
use std::any::Any;
use std::cell::{Cell, OnceCell, RefCell};
use std::collections::HashMap;
use std::path::{Path, PathBuf};
use std::rc::Rc;

use serde_json::{Value, json};
use webview2_com::Microsoft::Web::WebView2::Win32::ICoreWebView2Environment;
use windows::Win32::Foundation::{HWND, LPARAM, RECT, WPARAM};
use windows::Win32::UI::Shell::ShellExecuteW;
use windows::Win32::UI::WindowsAndMessaging::*;
use windows::core::{HSTRING, w};

use crate::extensions::ExtInfo;
use crate::gfx::Picture;
use crate::store::{Bookmarks, History, Settings};
use crate::tabs::{NavEntry, Tab, TabState};
use crate::util::*;
use crate::window::Window;
use crate::{engine, extensions, tabs};

pub const NAME: &str = "Feather";
pub const VERSION: &str = env!("CARGO_PKG_VERSION");

pub struct Profile {
    pub id: String,
    pub name: RefCell<String>,
    pub color: i64,
    pub dir: PathBuf,
    pub history: RefCell<History>,
    pub bookmarks: RefCell<Bookmarks>,
    pub exts: RefCell<Vec<ExtInfo>>,
    pub logins: crate::passwords::Known,
    pub zooms: RefCell<Value>, // by site, as in Chrome
    pub ad_waiting: RefCell<Option<Vec<Job>>>, // what waits while the engine is being made to fit
    pub ad_until: Cell<Option<std::time::Instant>>, // until then, pages may fail because of it
    pub ad_job: Cell<u32>, // counts the ad blocker's changes: see adblock.rs
    pub synced: Cell<bool>, // settings and extensions have been handed to the engine
    pub cookies: crate::cookies::Kept,
    pub helper: crate::extensions::Helper,
    icons: RefCell<HashMap<String, Option<Rc<Picture>>>>, // site pictures by host
}

#[derive(Clone, Default)]
pub struct ClosedTab {
    pub url: String,
    pub title: String,
    pub back: Vec<NavEntry>,
    pub window: bool,
    pub rest: Vec<NavEntry>,
    pub profile: String,
}

type Job = Box<dyn FnOnce()>;
type Waiting = Box<dyn FnOnce(Box<dyn Any>)>;

pub struct App {
    pub data_dir: PathBuf,
    pub chrome_dir: Option<PathBuf>, // tests only: a Chrome folder other than the real one
    pub engine_args: String,         // tests only
    pub msg: Cell<HWND>,             // hidden window for posted work and messages from a second copy
    pub set: RefCell<Settings>,
    pub profiles: RefCell<Vec<Rc<Profile>>>,
    pub windows: RefCell<Vec<Rc<Window>>>,
    pub closed: RefCell<Vec<ClosedTab>>,
    pub last: crate::last::Last,
    pub env: RefCell<Option<ICoreWebView2Environment>>,
    pub engine_version: RefCell<String>,
    engine_starting: Cell<bool>,
    when_engine: RefCell<Vec<Job>>,
    pub quitting: Cell<bool>,
    pub session_dirty: Cell<bool>,
    pub in_menu: Cell<bool>,
    pub memory_mb: Cell<usize>,
    next_id: Cell<i32>,
    pub front: Cell<HWND>, // the last ordinary window that was in front
    waiting: RefCell<HashMap<u64, Waiting>>, // what to do with the results of background work
    next_job: Cell<u64>,
}

thread_local!(static APP: OnceCell<&'static App> = const { OnceCell::new() });

pub fn app() -> &'static App {
    APP.with(|a| *a.get().expect("the app runs on the main thread"))
}

const WM_JOB: u32 = WM_APP + 1; // lparam: Box<Job>
const WM_RESULT: u32 = WM_APP + 2; // lparam: Box<Done>
struct Done(u64, Box<dyn Any + Send>);

/// Runs `f` on the main thread a little later, from the message loop. Used to get out of an engine event
/// before doing something it doesn't allow there, such as closing the page the event came from.
pub fn post(f: impl FnOnce() + 'static) {
    let job: Box<Job> = Box::new(Box::new(f));
    let _ = unsafe { PostMessageW(Some(app().msg.get()), WM_JOB, WPARAM(0), LPARAM(Box::into_raw(job) as isize)) };
}

/// Runs `job` on another thread, then `then` with its result on this one.
pub fn background<T: Send + 'static>(job: impl FnOnce() -> T + Send + 'static, then: impl FnOnce(T) + 'static) {
    let a = app();
    let id = a.next_job.get() + 1;
    a.next_job.set(id);
    a.waiting.borrow_mut().insert(id, Box::new(move |r| if let Ok(r) = r.downcast::<T>() { then(*r) }));
    let to = a.msg.get().0 as isize;
    std::thread::spawn(move || {
        let done = Box::new(Done(id, Box::new(job())));
        let _ = unsafe { PostMessageW(Some(HWND(to as *mut _)), WM_RESULT, WPARAM(0), LPARAM(Box::into_raw(done) as isize)) };
    });
}
/// Runs `f` on the main thread after a while.
pub fn later(ms: u64, f: impl FnOnce() + 'static) {
    background(move || std::thread::sleep(std::time::Duration::from_millis(ms)), move |_| f());
}
/// Handles the two messages above. True when it was one of them.
pub fn run_posted(m: u32, lp: LPARAM) -> bool {
    match m {
        // Both pointers were made by Box::into_raw above and are used exactly once.
        WM_JOB => (unsafe { Box::from_raw(lp.0 as *mut Job) })(),
        WM_RESULT => {
            let done = unsafe { Box::from_raw(lp.0 as *mut Done) };
            let then = app().waiting.borrow_mut().remove(&done.0);
            if let Some(f) = then {
                f(done.1);
            }
        }
        _ => return false,
    }
    true
}

/// A short log for problem reports. No addresses, titles or anything typed.
pub fn log(text: &str) {
    use std::io::Write;
    let f = app().data_dir.join("feather.log");
    let big = std::fs::metadata(&f).is_ok_and(|m| m.len() > 512 * 1024);
    let file = std::fs::OpenOptions::new().create(true).append(!big).write(true).truncate(big).open(f);
    if let Ok(mut file) = file {
        let t = unsafe { windows::Win32::System::SystemInformation::GetLocalTime() };
        let _ = writeln!(file, "{:04}-{:02}-{:02} {:02}:{:02}:{:02}  {text}\r", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    }
}

pub fn shell_open(what: &str) {
    unsafe { ShellExecuteW(None, w!("open"), &HSTRING::from(what), None, None, SW_SHOWNORMAL) };
}

impl App {
    pub fn install(data_dir: PathBuf, chrome_dir: Option<PathBuf>, engine_args: String) -> &'static App {
        let a = App {
            set: RefCell::new(Settings::load(&data_dir.join("settings.json"))),
            data_dir,
            chrome_dir,
            engine_args,
            msg: Cell::default(),
            profiles: RefCell::default(),
            windows: RefCell::default(),
            closed: RefCell::default(),
            last: Default::default(),
            env: RefCell::default(),
            engine_version: RefCell::default(),
            engine_starting: Cell::default(),
            when_engine: RefCell::default(),
            quitting: Cell::default(),
            session_dirty: Cell::default(),
            in_menu: Cell::default(),
            memory_mb: Cell::default(),
            next_id: Cell::default(),
            front: Cell::default(),
            waiting: RefCell::default(),
            next_job: Cell::default(),
        };
        APP.with(|c| *c.get_or_init(|| Box::leak(Box::new(a))))
    }
    pub fn new_id(&self) -> i32 {
        self.next_id.set(self.next_id.get() + 1);
        self.next_id.get()
    }
    pub fn windows(&self) -> Vec<Rc<Window>> {
        self.windows.borrow().clone()
    }
    pub fn window(&self, h: HWND) -> Option<Rc<Window>> {
        self.windows.borrow().iter().find(|w| w.hwnd() == h && !h.is_invalid()).cloned()
    }
    pub fn front(&self) -> Option<Rc<Window>> {
        self.window(self.front.get())
    }
    pub fn tabs(&self) -> Vec<Rc<Tab>> {
        self.windows.borrow().iter().flat_map(|w| w.tabs.borrow().clone()).collect()
    }
    pub fn tab(&self, id: i32) -> Option<Rc<Tab>> {
        self.windows.borrow().iter().find_map(|w| w.tabs.borrow().iter().find(|t| t.id == id).cloned())
    }
    /// Lays out and redraws every window, after a change that shows in all of them.
    pub fn refresh(&self) {
        for w in self.windows() {
            w.layout();
            w.redraw(true);
        }
    }
    pub fn env(&self) -> Option<ICoreWebView2Environment> {
        self.env.borrow().clone()
    }

    // ------------------------------------------------------------ profiles

    pub fn profile(&self, id: &str) -> Option<Rc<Profile>> {
        self.profiles.borrow().iter().find(|p| p.id == id).cloned()
    }
    pub fn add_profile(&self, id: &str, name: &str, color: i64) -> Rc<Profile> {
        let dir = self.data_dir.join("Profiles").join(id);
        let _ = std::fs::create_dir_all(&dir);
        let p = Rc::new(Profile {
            id: id.into(),
            name: RefCell::new(name.into()),
            color,
            history: RefCell::new(History::open(dir.join("history.tsv"))),
            bookmarks: RefCell::new(Bookmarks::open(dir.join("bookmarks.json"))),
            exts: RefCell::new(extensions::load(&dir)),
            logins: Default::default(),
            zooms: RefCell::new(load_json(&dir.join("zoom.json")).filter(Value::is_object).unwrap_or(json!({}))),
            ad_waiting: RefCell::default(),
            ad_until: Cell::new(None),
            ad_job: Cell::new(0),
            synced: Cell::new(false),
            helper: Default::default(),
            cookies: Default::default(),
            icons: RefCell::default(),
            dir,
        });
        self.profiles.borrow_mut().push(p.clone());
        p
    }
    pub fn load_profiles(&self) {
        for j in load_json(&self.data_dir.join("profiles.json")).as_ref().and_then(Value::as_array).into_iter().flatten() {
            let id = j.str("id");
            if !id.is_empty() && id.len() < 40 && id.bytes().all(|b| b.is_ascii_alphanumeric()) && self.profile(&id).is_none() {
                let name = j["name"].as_str().unwrap_or(&id);
                self.add_profile(&id, name, j.int("color", 0));
            }
        }
        if self.profiles.borrow().is_empty() {
            self.add_profile("Default", "Person 1", 0);
            self.save_profiles();
        }
    }
    pub fn save_profiles(&self) {
        let l: Vec<Value> = self.profiles.borrow().iter().map(|p| json!({"id": p.id, "name": *p.name.borrow(), "color": p.color})).collect();
        save_json(&self.data_dir.join("profiles.json"), &Value::Array(l));
    }

    // ------------------------------------------------------------ the saved session

    pub fn save_session(&self) {
        self.session_dirty.set(false);
        let mut out = vec![];
        for w in self.windows() {
            if w.incognito || w.popup {
                continue;
            }
            let p = w.placement();
            let r = p.rcNormalPosition;
            let tabs = w.tabs.borrow().clone();
            let active = tabs.iter().position(|t| t.fronts()).unwrap_or(0);
            let tabs: Vec<Value> = tabs.iter().map(|t| if t.pinned.get() { json!({"url": t.url(), "title": t.title(), "pinned": true}) } else { json!({"url": t.url(), "title": t.title()}) }).collect();
            let max = p.showCmd == SW_SHOWMAXIMIZED.0 as u32 || p.flags.contains(WPF_RESTORETOMAXIMIZED);
            out.push(json!({"profile": w.profile.id, "x": r.left, "y": r.top, "w": r.right - r.left, "h": r.bottom - r.top, "max": max, "active": active, "tabs": tabs}));
        }
        if !out.is_empty() {
            // With only incognito windows left, the last ordinary session is kept.
            save_json(&self.data_dir.join("session.json"), &Value::Array(out));
        }
    }

    fn window_at(p: &Rc<Profile>, j: &Value) -> Rc<Window> {
        let n = |k: &str, or| j.int(k, or) as i32;
        let r = RECT { left: n("x", 0), top: n("y", 0), right: n("x", 0) + n("w", 1100).max(400), bottom: n("y", 0) + n("h", 760).max(300) };
        Window::open(p.clone(), false, false, Some(r), if j.truth("max", false) { SW_SHOWMAXIMIZED } else { SW_SHOWNORMAL })
    }
    /// The first window of a start: where it was last time.
    pub fn first_window(&self, p: &Rc<Profile>, incognito: bool) -> Rc<Window> {
        match self.last.place.take().filter(|_| !incognito) {
            Some(j) => Self::window_at(p, &j),
            None => self.new_window(p, incognito),
        }
    }

    /// Opens windows as `save_session` wrote them. `into` takes the first one's tabs, and its empty tab goes.
    pub fn open_session(&self, list: &[Value], mut into: Option<&Rc<Window>>) -> bool {
        let mut any = false;
        for j in list {
            let Some(p) = self.profile(&j.str("profile")) else { continue };
            let tabs = j.list("tabs");
            if tabs.is_empty() {
                continue;
            }
            let used = if into.is_some_and(|w| !w.incognito && !w.popup && w.profile.id == p.id) { into.take() } else { None };
            let w = used.cloned().unwrap_or_else(|| Self::window_at(&p, j));
            let blank = w.tabs.borrow().first().filter(|t| w.tabs.borrow().len() == 1 && t.state.get() == TabState::Empty).cloned();
            // Only the tab in front loads its page. The rest open when they're picked.
            let new: Vec<Rc<Tab>> = tabs.iter().map(|k| {
                let t = add_resting(&w, &k.str("url"), &k.str("title"));
                t.pinned.set(k.truth("pinned", false));
                t
            }).collect();
            if used.is_some() {
                w.tabs.borrow_mut().sort_by_key(|t| !t.pinned.get());
            }
            tabs::activate(&w, &new[(j.int("active", 0).max(0) as usize).min(new.len() - 1)]);
            if let Some(t) = blank {
                tabs::close(&t, false);
            }
            any = true;
        }
        any
    }

    // ------------------------------------------------------------ the engine

    /// Runs `f` once the engine is up, starting it if needed.
    pub fn with_engine(&self, f: impl FnOnce() + 'static) {
        if self.env.borrow().is_some() {
            return f();
        }
        self.when_engine.borrow_mut().push(Box::new(f));
        if self.engine_starting.replace(true) {
            return;
        }
        // One process per site instead of one per tab, and no spare process kept waiting. Sites are still kept
        // apart from each other: Chromium's site isolation stays on.
        let mut args = "--process-per-site --disable-features=SpareRendererForSitePerProcess".to_string();
        if !self.engine_args.is_empty() {
            args = format!("{args} {}", self.engine_args);
        }
        let started = engine::start(&self.data_dir.join("Engine"), &args, |r| {
            let a = app();
            match r {
                Ok(env) => {
                    a.engine_starting.set(false);
                    a.engine_version.replace(get_str(|p| unsafe { env.BrowserVersionString(p) }));
                    a.env.replace(Some(env));
                    let jobs = a.when_engine.take();
                    jobs.into_iter().for_each(|f| f());
                }
                Err(e) => post(move || app().no_engine(e)),
            }
        });
        if let Err(e) = started {
            post(move || app().no_engine(e));
        }
    }
    fn no_engine(&self, e: windows::core::Error) {
        self.engine_starting.set(false);
        let h = self.windows().first().map(|w| w.hwnd());
        if engine::installed() {
            let text = format!("The web engine couldn't start (error 0x{:08X}).", e.code().0);
            unsafe { MessageBoxW(h, &HSTRING::from(text), &HSTRING::from(NAME), MB_ICONERROR) };
        } else {
            let text = "Feather uses the Microsoft Edge WebView2 Runtime to show pages. It comes with Windows 11 and up-to-date Windows 10, but it wasn't found on this PC.\n\nOpen Microsoft's download page?";
            if unsafe { MessageBoxW(h, &HSTRING::from(text), &HSTRING::from(NAME), MB_YESNO | MB_ICONWARNING) } == IDYES {
                shell_open("https://developer.microsoft.com/microsoft-edge/webview2/");
            }
        }
    }

    // ------------------------------------------------------------ windows

    pub fn new_window(&self, p: &Rc<Profile>, incognito: bool) -> Rc<Window> {
        let mut at = None;
        if let Some(f) = self.front() {
            let h = f.hwnd();
            if !f.full.get() && !f.popup && unsafe { !IsZoomed(h).as_bool() && !IsIconic(h).as_bool() } {
                let mut r = RECT::default();
                let _ = unsafe { GetWindowRect(h, &mut r) };
                at = Some(RECT { left: r.left + 24, top: r.top + 24, right: r.right + 24, bottom: r.bottom + 24 });
            }
        }
        Window::open(p.clone(), incognito, false, at, SW_SHOWNORMAL)
    }

    pub fn close_window(&self, w: &Rc<Window>) {
        let ordinary = |w: &Window| !w.incognito && !w.popup;
        if ordinary(w) {
            let mut l = w.tabs.borrow().iter().filter(|t| !t.url().is_empty()).cloned().collect::<Vec<_>>().into_iter();
            if let Some(first) = l.next() {
                let rest = l.map(|t| NavEntry { url: t.url(), title: t.title() }).collect();
                self.closed.borrow_mut().push(ClosedTab { url: first.url(), title: first.title(), back: first.back.borrow().clone(), window: true, rest, profile: w.profile.id.clone() });
            }
        }
        // The tabs of the last ordinary window are what the next start offers.
        let last = ordinary(w) && self.windows().iter().filter(|x| ordinary(x)).count() == 1;
        if last {
            self.save_session();
            self.quitting.set(self.windows.borrow().len() == 1);
        } else {
            self.session_dirty.set(true);
        }
        extensions::hide_popup();
        let h = w.hwnd();
        let _ = unsafe { ShowWindow(h, SW_HIDE) };
        // Never from inside an event of one of its pages: see `post`.
        let destroy = move || {
            if unsafe { IsWindow(Some(h)) }.as_bool() {
                let _ = unsafe { DestroyWindow(h) };
            }
        };
        if self.quitting.get() { crate::cookies::keep_all(destroy) } else { post(destroy) }
    }
    pub fn quit(&self) {
        self.save_session();
        self.quitting.set(true);
        for w in self.windows() {
            let _ = unsafe { ShowWindow(w.hwnd(), SW_HIDE) };
        }
        crate::cookies::keep_all(|| {
            for w in app().windows() {
                let _ = unsafe { DestroyWindow(w.hwnd()) };
            }
        });
    }
}

/// A tab that loads its page when it's picked.
pub fn add_resting(w: &Rc<Window>, url: &str, title: &str) -> Rc<Tab> {
    let t = Tab::new(w, url);
    t.title.replace(title.into());
    t.state.set(if url.is_empty() { TabState::Empty } else { TabState::Freed });
    t.rest_now();
    t.icon.replace(w.profile.icon_for(url));
    w.tabs.borrow_mut().push(t.clone());
    t
}

pub fn icon_file(profile_dir: &Path, host: &str) -> PathBuf {
    let name: String = sha256(host.as_bytes())[..8].iter().map(|b| format!("{b:02x}")).collect();
    profile_dir.join("Icons").join(name + ".png")
}

impl Profile {
    /// Looks again for the pictures that weren't there.
    pub fn retry_icons(&self) {
        self.icons.borrow_mut().retain(|_, p| p.is_some());
    }
    pub fn zoom_for(&self, url: &str) -> f64 {
        self.zooms.borrow()[url_host(url)].as_f64().filter(|z| (0.25..=5.0).contains(z)).unwrap_or(1.0)
    }
    pub fn save_zooms(&self) {
        save_json(&self.dir.join("zoom.json"), &self.zooms.borrow());
    }
    /// The picture of the site at `url`, if one has been seen.
    pub fn icon_for(&self, url: &str) -> Option<Rc<Picture>> {
        let h = url_host(url);
        if h.is_empty() {
            return None;
        }
        if let Some(p) = self.icons.borrow().get(&h) {
            return p.clone();
        }
        let p = std::fs::read(icon_file(&self.dir, &h)).ok().and_then(|png| Picture::from_png(&png, 32)).map(Rc::new);
        let mut icons = self.icons.borrow_mut();
        if icons.len() > 300 {
            icons.clear();
        }
        icons.insert(h, p.clone());
        p
    }
    pub fn save_icon(&self, url: &str, png: &[u8]) {
        let h = url_host(url);
        if h.is_empty() || !url.starts_with("http") {
            return;
        }
        let f = icon_file(&self.dir, &h);
        if std::fs::read(&f).is_ok_and(|old| old == png) {
            return;
        }
        let _ = std::fs::create_dir_all(self.dir.join("Icons"));
        write_all(&f, png);
        self.icons.borrow_mut().remove(&h);
    }
    pub fn forget_icons(&self) {
        remove_tree(&self.dir.join("Icons"));
        self.icons.borrow_mut().clear();
    }
}

pub fn remove_tree(dir: &Path) {
    let _ = std::fs::remove_dir_all(dir); // a link inside is removed itself; what it points to is never touched
}
