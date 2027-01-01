//! Tabs and their pages: opening, switching, moving, and what happens when a page tells us something.
use std::cell::{Cell, RefCell};
use std::rc::{Rc, Weak};

use serde_json::Value;
use webview2_com::Microsoft::Web::WebView2::Win32::*;
use windows::Win32::Foundation::{HWND, RECT};
use windows::Win32::System::Com::{IStream, STREAM_SEEK_SET};
use windows::Win32::System::SystemInformation::GetTickCount64;
use windows::Win32::UI::Input::KeyboardAndMouse::*;
use windows::Win32::UI::Shell::SHCreateMemStream;
use windows::Win32::UI::WindowsAndMessaging::*;
use windows::core::{HSTRING, Interface, w};

use crate::app::*;
use crate::gfx::{Picture, rgb};
use crate::util::*;
use crate::window::Window;
use crate::{cookies, extensions, find, keys, last, pages};
use crate::{on, once};

/// Where a tab is in its life. Only `Live` and `Asleep` tabs have a web page in memory.
#[derive(Clone, Copy, PartialEq, Debug)]
pub enum TabState {
    Empty,   // the new tab page: drawn by us, uses no engine memory
    Loading, // its web view is being created
    Live,
    Asleep, // page frozen: no processor time, memory handed back to Windows
    Freed,  // page closed; opens again when picked
}

#[derive(Clone, Default, Debug)]
pub struct NavEntry {
    pub url: String,
    pub title: String,
}

pub struct Tab {
    pub id: i32,
    win: RefCell<Weak<Window>>,
    pub state: Cell<TabState>,
    pub url: RefCell<String>,
    pub title: RefCell<String>,
    pub icon: RefCell<Option<Rc<Picture>>>,
    pub pinned: Cell<bool>,
    pub muted: Cell<bool>,
    pub audible: Cell<bool>,
    pub loading: Cell<bool>,
    pub fullscreen: Cell<bool>,
    pub crashed: Cell<bool>,
    pub uses_camera: Cell<bool>,
    pub dirty: Cell<bool>,   // something has been typed into the page
    pub checked: Cell<bool>, // `dirty` and `scroll` are up to date
    pub own: Cell<bool>,     // its view shows the browser's own pages, in an engine profile without extensions
    pub own_navigation: Cell<bool>,   // the next navigation was started by us, not by a page
    stack_navigation: Cell<bool>, // ... and moves through the back/forward list
    pub navigation: Cell<u64>, // the engine's number for the newest one
    pub going: RefCell<String>, // and where it's going
    typed_next: Cell<i64>,
    pub scroll: Cell<i64>,
    pub zoom: Cell<f64>,
    pub hidden_since: Cell<u64>, // tick count; 0 while in front
    pub back: RefCell<Vec<NavEntry>>, // kept when a tab is freed
    pub forward: RefCell<Vec<NavEntry>>,
    pub unfinished: RefCell<Option<String>>, // what was being typed in the address bar when the tab was left
    pub opener: Cell<i32>,
    ctrl: RefCell<Option<ICoreWebView2Controller>>,
    web: RefCell<Option<ICoreWebView2>>,
}

impl Drop for Tab {
    fn drop(&mut self) {
        self.close_view();
    }
}

impl Tab {
    pub fn new(w: &Rc<Window>, url: &str) -> Rc<Tab> {
        Rc::new(Tab {
            id: app().new_id(),
            win: RefCell::new(Rc::downgrade(w)),
            state: Cell::new(TabState::Empty),
            url: RefCell::new(if url == "feather://newtab" { String::new() } else { url.into() }),
            title: RefCell::default(),
            icon: RefCell::default(),
            pinned: Cell::default(),
            muted: Cell::default(),
            audible: Cell::default(),
            loading: Cell::default(),
            fullscreen: Cell::default(),
            crashed: Cell::default(),
            uses_camera: Cell::default(),
            dirty: Cell::default(),
            checked: Cell::default(),
            own: Cell::default(),
            own_navigation: Cell::default(),
            stack_navigation: Cell::default(),
            navigation: Cell::default(),
            going: RefCell::default(),
            typed_next: Cell::default(),
            scroll: Cell::default(),
            zoom: Cell::new(1.0),
            hidden_since: Cell::default(),
            back: RefCell::default(),
            forward: RefCell::default(),
            unfinished: RefCell::default(),
            opener: Cell::default(),
            ctrl: RefCell::default(),
            web: RefCell::default(),
        })
    }
    /// The window it is in. None only while that window is being taken down.
    pub fn win(&self) -> Option<Rc<Window>> {
        self.win.borrow().upgrade()
    }
    pub fn url(&self) -> String {
        self.url.borrow().clone()
    }
    pub fn title(&self) -> String {
        self.title.borrow().clone()
    }
    pub fn web(&self) -> Option<ICoreWebView2> {
        self.web.borrow().clone()
    }
    /// The page, as a later version of its interface; None when there is no page or the engine is too old.
    pub fn web_as<T: Interface>(&self) -> Option<T> {
        self.web().and_then(|w| w.cast().ok())
    }
    pub fn ctrl(&self) -> Option<ICoreWebView2Controller> {
        self.ctrl.borrow().clone()
    }
    pub fn has_page(&self) -> bool {
        self.web.borrow().is_some()
    }
    pub fn fronts(&self) -> bool {
        self.win().is_some_and(|w| w.active().is_some_and(|t| t.id == self.id))
    }
    pub fn rest_now(&self) {
        self.hidden_since.set(unsafe { GetTickCount64() });
    }
    pub fn focus_page(&self) {
        if let Some(c) = self.ctrl() {
            let _ = unsafe { c.MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC) };
        }
    }
    fn redraw(&self) {
        if let Some(w) = self.win() {
            w.redraw(false);
        }
    }
    /// The engine crashes if a view is closed while one of its own events is being handled (Ctrl+W typed in a
    /// page is one), so views always close from the message loop.
    fn close_view(&self) {
        let last = cookies::last_page(self);
        let web = self.web.take();
        if let Some(c) = self.ctrl.take() {
            let _ = unsafe { c.SetIsVisible(false) };
            let close = move || post(move || drop(unsafe { c.Close() }));
            match (last, web) {
                // The engine goes with it, and the session's cookies with the engine.
                (Some(p), Some(web)) => post(move || cookies::keep(&p, &web, close)),
                _ => close(),
            }
        }
    }
    /// Frees the page and keeps the tab.
    pub fn free(&self) {
        if self.ctrl().is_none() {
            return;
        }
        self.close_view();
        self.state.set(TabState::Freed);
        self.loading.set(false);
        self.audible.set(false);
        self.redraw();
    }
    /// The engine itself went away, and the page with it.
    pub fn lost_engine(&self) {
        if self.state.get() == TabState::Empty {
            return;
        }
        self.web.take();
        self.ctrl.take();
        self.state.set(TabState::Freed);
        self.loading.set(false);
        self.audible.set(false);
    }
    pub fn window_title(&self) -> String {
        match (self.title.borrow().as_str(), self.url.borrow().as_str()) {
            ("", "") => format!("New tab - {NAME}"),
            ("", _) => NAME.into(),
            (t, _) => format!("{t} - {NAME}"),
        }
    }
}

/// Runs `f` with a tab and its window, if both are still there.
fn with(id: i32, f: impl FnOnce(&Rc<Tab>, &Rc<Window>)) {
    if let Some(t) = app().tab(id) {
        if let Some(w) = t.win() {
            f(&t, &w);
        }
    }
}

// ---------------------------------------------------------------- creating a page

/// A page that asked for a new window: the engine waits for `finish` to say which view to use.
#[derive(Clone)]
struct Asked(Option<(ICoreWebView2NewWindowRequestedEventArgs, ICoreWebView2Deferral)>);
impl Asked {
    fn finish(&self, web: Option<&ICoreWebView2>) {
        if let Some((args, deferral)) = &self.0 {
            unsafe {
                if let Some(web) = web {
                    let _ = args.SetNewWindow(web);
                }
                let _ = args.SetHandled(true);
                let _ = deferral.Complete();
            }
        }
    }
}

fn create_view(t: &Rc<Tab>, asked: Asked) {
    t.state.set(TabState::Loading);
    t.own.set(asked.0.is_none() && pages::is_own(&t.url.borrow()));
    let id = t.id;
    app().with_engine(move || {
        let (Some(t), Some(env)) = (app().tab(id), app().env()) else { return asked.finish(None) };
        let Some(w) = t.win() else { return asked.finish(None) };
        let asked2 = asked.clone();
        let done = once!(CreateCoreWebView2ControllerCompletedHandler, |r, c| { view_ready(id, r, c, asked2) });
        // The browser's own pages get an engine profile to themselves. No extension is ever installed there, so
        // none can read them or press their buttons.
        let made = unsafe {
            env.cast::<ICoreWebView2Environment10>().and_then(|e| {
                let o = e.CreateCoreWebView2ControllerOptions()?;
                o.SetProfileName(&HSTRING::from(if t.own.get() { "FeatherPages" } else { &w.profile.id }))?;
                o.SetIsInPrivateModeEnabled(w.incognito && !t.own.get())?;
                e.CreateCoreWebView2ControllerWithOptions(w.hwnd(), &o, done)
            })
        };
        if made.is_err() {
            asked.finish(None);
            view_failed(&t);
        }
    });
}
fn view_failed(t: &Tab) {
    t.state.set(TabState::Freed);
    t.crashed.set(true);
    t.loading.set(false);
    if let Some(w) = t.win() {
        w.redraw(true);
    }
}

fn view_ready(id: i32, r: windows::core::Result<()>, c: Option<ICoreWebView2Controller>, asked: Asked) {
    let t = app().tab(id);
    let (Some(t), Some(c), Ok(())) = (t.clone(), c.clone(), r.clone()) else {
        if let Some(c) = c {
            let _ = unsafe { c.Close() };
        }
        asked.finish(None);
        if let Some(t) = t {
            log(&format!("web view failed: {r:?}"));
            view_failed(&t);
        }
        return;
    };
    let Some(w) = t.win() else { return };
    let Ok(web) = (unsafe { c.CoreWebView2() }) else { return view_failed(&t) };
    t.ctrl.replace(Some(c.clone()));
    t.web.replace(Some(web.clone()));
    t.state.set(TabState::Live);
    wire(&t, &w, &c, &web);
    find::wire(&t);
    asked.finish(Some(&web));
    if asked.0.is_none() {
        // A new view starts on an empty page. Going somewhere before that page is up makes the engine forget the
        // first address once a second one opens, and "back" would miss it. So ask the empty page for an answer first.
        let ready = once!(ExecuteScriptCompletedHandler, |_, _| {
            if let Some(t) = app().tab(id).filter(|t| t.has_page()) {
                cookies::restore(&t, move || {
                    if let Some(t) = app().tab(id).filter(|t| t.has_page()) {
                        crate::adblock::when_ready(&t.clone(), move || {
                            if t.has_page() {
                                open_pending(&t);
                            }
                        });
                    }
                });
            }
        });
        if unsafe { web.ExecuteScript(w!("1"), ready) }.is_err() {
            open_pending(&t);
        }
    }
    if !w.incognito && !t.own.get() {
        extensions::sync_profile(&w.profile);
    }
    w.layout();
    let front = t.fronts();
    unsafe {
        let _ = c.SetIsVisible(front && !IsIconic(w.hwnd()).as_bool());
        if !front && t.hidden_since.get() == 0 {
            t.rest_now();
        }
        if front && !w.omni.editing.get() && GetForegroundWindow() == w.hwnd() {
            t.focus_page();
        }
    }
}

/// Called once a fresh view is ready to show the tab's address.
fn open_pending(t: &Rc<Tab>) {
    let url = t.url();
    let Some(web) = t.web() else { return };
    if url.is_empty() {
        return;
    }
    if t.own.get() != pages::is_own(&url) {
        return switch_view(t, &url); // changed while the view was being made
    }
    t.own_navigation.set(true);
    unsafe {
        if web.Navigate(&HSTRING::from(pages::to_engine(&url))).is_err() {
            let search = app().set.borrow().search_url(&url); // not an address after all
            let _ = web.Navigate(&HSTRING::from(search));
        }
    }
}

// ---------------------------------------------------------------- what the engine tells us

fn wire(t: &Rc<Tab>, w: &Rc<Window>, ctrl: &ICoreWebView2Controller, web: &ICoreWebView2) {
    let id = t.id;
    let own = t.own.get();
    unsafe {
        if let Ok(s) = web.Settings() {
            let _ = s.SetAreHostObjectsAllowed(false);
            if let Ok(s) = s.cast::<ICoreWebView2Settings4>() {
                let _ = s.SetIsPasswordAutosaveEnabled(app().set.borrow().passwords && !w.incognito);
                let _ = s.SetIsGeneralAutofillEnabled(true);
            }
            if let Ok(s) = s.cast::<ICoreWebView2Settings6>() {
                let _ = s.SetIsSwipeNavigationEnabled(true);
            }
        }
        if let Ok(c) = ctrl.cast::<ICoreWebView2Controller2>() {
            let th = w.theme.get();
            let p = if own { th.page } else if th.dark { rgb(32, 33, 36) } else { rgb(255, 255, 255) }.0;
            let _ = c.SetDefaultBackgroundColor(COREWEBVIEW2_COLOR { A: 255, R: p as u8, G: (p >> 8) as u8, B: (p >> 16) as u8 });
        }
        let zoom = w.profile.zoom_for(&t.url.borrow());
        if t.zoom.replace(zoom) != zoom || zoom != 1.0 {
            let _ = ctrl.SetZoomFactor(zoom);
        }
    }

    on!(ctrl, add_AcceleratorKeyPressed, AcceleratorKeyPressedEventHandler, |_, a| {
        let Some(a) = a else { return Ok(()) };
        let (mut kind, mut vk) = (COREWEBVIEW2_KEY_EVENT_KIND::default(), 0);
        unsafe {
            a.KeyEventKind(&mut kind)?;
            a.VirtualKey(&mut vk)?;
        }
        if kind != COREWEBVIEW2_KEY_EVENT_KIND_KEY_DOWN && kind != COREWEBVIEW2_KEY_EVENT_KIND_SYSTEM_KEY_DOWN {
            return Ok(());
        }
        let m = keys::Mods::now();
        let mut used = false;
        // AltGr types characters on many keyboards; it isn't Ctrl+Alt.
        with(id, |_, w| used = !m.alt_gr && keys::handle(w, VIRTUAL_KEY(vk as u16), m, true));
        if used {
            unsafe { a.SetHandled(true)? };
        }
    });
    on!(ctrl, add_MoveFocusRequested, MoveFocusRequestedEventHandler, |_, a| {
        with(id, |_, w| w.focus_address(true));
        if let Some(a) = a {
            unsafe { a.SetHandled(true)? };
        }
    });
    on!(ctrl, add_GotFocus, FocusChangedEventHandler, |_, _| {
        with(id, |_, w| w.hide_list());
        extensions::hide_popup();
    });

    on!(web, add_NavigationStarting, NavigationStartingEventHandler, |_, a| {
        let Some(a) = a else { return Ok(()) };
        let url = pages::from_engine(&get_str(|p| unsafe { a.Uri(p) }));
        let mut ok = true;
        with(id, |t, w| {
            // A website can't open the browser's own pages, and those hand websites over to an ordinary view.
            if t.own.get() != pages::is_own(&url) {
                ok = false;
                if t.own.get() && url.starts_with("http") {
                    let url = url.clone();
                    post(move || with(id, |t, _| go(t, &url, false)));
                }
                return;
            }
            let _ = unsafe { a.NavigationId(t.navigation.as_ptr()) };
            t.going.replace(url.clone());
            let redirected = get_bool(|p| unsafe { a.IsRedirected(p) });
            if !redirected && !t.stack_navigation.get() && !t.own_navigation.get() {
                t.forward.borrow_mut().clear();
            }
            if t.fronts() {
                w.close_find();
            }
            t.loading.set(true);
            t.crashed.set(false);
            t.checked.set(false);
            t.uses_camera.set(false);
            w.redraw(false);
        });
        if !ok {
            unsafe { a.SetCancel(true)? };
        }
    });
    on!(web, add_SourceChanged, SourceChangedEventHandler, |web, _| {
        let Some(web) = web else { return Ok(()) };
        let url = pages::from_engine(&get_str(|p| unsafe { web.Source(p) }));
        with(id, |t, w| {
            if (url.is_empty() || url == "about:blank") && !t.url.borrow().is_empty() && t.own_navigation.get() {
                return;
            }
            let old = t.url.replace(url.clone());
            if url_host(&old) != url_host(&url) {
                t.icon.take();
                keys::apply_zoom(t, w);
            }
            if t.fronts() {
                if t.unfinished.borrow().is_none() {
                    w.show_url(false);
                }
                w.layout(); // the buttons in the address bar depend on the address
                w.redraw(false);
            }
            app().session_dirty.set(true);
        });
    });
    on!(web, add_DocumentTitleChanged, DocumentTitleChangedEventHandler, |web, _| {
        let Some(web) = web else { return Ok(()) };
        let title = get_str(|p| unsafe { web.DocumentTitle(p) });
        with(id, |t, w| {
            t.title.replace(title.clone());
            if !w.incognito {
                w.profile.history.borrow_mut().set_title(&t.url.borrow(), &title);
            }
            if t.fronts() {
                w.set_title(&t.window_title());
            }
            w.redraw(false);
            app().session_dirty.set(true);
        });
    });
    on!(web, add_HistoryChanged, HistoryChangedEventHandler, |_, _| { with(id, |_, w| w.redraw(false)) });
    on!(web, add_NavigationCompleted, NavigationCompletedEventHandler, |_, a| {
        let Some(a) = a else { return Ok(()) };
        let ok = get_bool(|p| unsafe { a.IsSuccess(p) });
        let mut n = 0;
        unsafe { a.NavigationId(&mut n)? };
        // Not one that a newer one replaced, nor the empty page a new view starts on.
        let mut why = COREWEBVIEW2_WEB_ERROR_STATUS::default();
        let _ = unsafe { a.WebErrorStatus(&mut why) };
        with(id, |t, w| {
            if n == t.navigation.get() && (ok || !crate::adblock::ask_again(t, w, why.0)) {
                after_navigation(t, w, ok);
            }
        });
    });
    on!(web, add_NewWindowRequested, NewWindowRequestedEventHandler, |_, a| {
        let Some(a) = a else { return Ok(()) };
        unsafe { a.SetHandled(true)? };
        with(id, |t, w| on_new_window(t, w, &a));
    });
    on!(web, add_WindowCloseRequested, WindowCloseRequestedEventHandler, |_, _| { post(move || with(id, |t, _| close(t, true))) });
    on!(web, add_ContainsFullScreenElementChanged, ContainsFullScreenElementChangedEventHandler, |web, _| {
        let full = web.is_some_and(|w| get_bool(|p| unsafe { w.ContainsFullScreenElement(p) }));
        with(id, |t, w| {
            t.fullscreen.set(full);
            if t.fronts() {
                w.set_full(full);
            }
        });
    });
    on!(web, add_ProcessFailed, ProcessFailedEventHandler, |_, a| {
        let mut kind = COREWEBVIEW2_PROCESS_FAILED_KIND::default();
        if let Some(a) = a {
            unsafe { a.ProcessFailedKind(&mut kind)? };
        }
        log(&format!("process failed, kind {}", kind.0));
        if kind == COREWEBVIEW2_PROCESS_FAILED_KIND_BROWSER_PROCESS_EXITED {
            post(engine_exited);
        } else if kind == COREWEBVIEW2_PROCESS_FAILED_KIND_RENDER_PROCESS_EXITED {
            post(move || {
                with(id, |t, _| {
                    t.close_view();
                    view_failed(t);
                })
            });
        }
    });
    on!(web, add_PermissionRequested, PermissionRequestedEventHandler, |_, a| {
        // The engine asks the person itself. We only remember not to put a call to sleep.
        let mut kind = COREWEBVIEW2_PERMISSION_KIND::default();
        if let Some(a) = a {
            unsafe { a.PermissionKind(&mut kind)? };
        }
        if kind == COREWEBVIEW2_PERMISSION_KIND_CAMERA || kind == COREWEBVIEW2_PERMISSION_KIND_MICROPHONE {
            with(id, |t, _| t.uses_camera.set(true));
        }
    });

    if own {
        wire_own_pages(id, web);
    }

    if let Ok(web) = web.cast::<ICoreWebView2_8>() {
        let _ = unsafe { web.SetIsMuted(t.muted.get()) };
        on!(web, add_IsDocumentPlayingAudioChanged, IsDocumentPlayingAudioChangedEventHandler, |web, _| {
            let playing = web.and_then(|w| w.cast::<ICoreWebView2_8>().ok()).is_some_and(|w| get_bool(|p| unsafe { w.IsDocumentPlayingAudio(p) }));
            with(id, |t, w| {
                t.audible.set(playing);
                if !playing && t.hidden_since.get() != 0 {
                    t.rest_now(); // its rest starts when the sound stops
                }
                w.redraw(false);
            });
        });
    }
    if let Ok(web) = web.cast::<ICoreWebView2_15>() {
        on!(web, add_FaviconChanged, FaviconChangedEventHandler, |web, _| {
            let Some(web) = web.and_then(|w| w.cast::<ICoreWebView2_15>().ok()) else { return Ok(()) };
            unsafe {
                web.GetFavicon(
                    COREWEBVIEW2_FAVICON_IMAGE_FORMAT_PNG,
                    once!(GetFaviconCompletedHandler, |_, s| {
                        let png = s.map(|s| read_stream(&s)).unwrap_or_default();
                        with(id, |t, w| set_icon(t, w, &png));
                    }),
                )?
            };
        });
    }
    if let Ok(web) = web.cast::<ICoreWebView2_9>() {
        let _ = unsafe { web.SetDefaultDownloadDialogCornerAlignment(COREWEBVIEW2_DEFAULT_DOWNLOAD_DIALOG_CORNER_ALIGNMENT_TOP_RIGHT) };
    }
    if let Ok(web) = web.cast::<ICoreWebView2_11>() {
        on!(web, add_ContextMenuRequested, ContextMenuRequestedEventHandler, |_, a| {
            if let Some(a) = a {
                with(id, |t, w| drop(context_menu(t, w, &a)));
            }
        });
    }
}

/// The browser's own pages are answered from inside the app; nothing goes to the network.
fn wire_own_pages(id: i32, web: &ICoreWebView2) {
    #[allow(deprecated)]
    let _ = unsafe { web.AddWebResourceRequestedFilter(w!("*"), COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL) };
    on!(web, add_WebResourceRequested, WebResourceRequestedEventHandler, |_, a| {
        let (Some(a), Some(env)) = (a, app().env()) else { return Ok(()) };
        unsafe {
            let rq = a.Request()?;
            let url = pages::from_engine(&get_str(|p| rq.Uri(p)));
            let png = app().tab(id).and_then(|t| t.win()).and_then(|w| pages::picture(&w.profile, &url));
            let page = png.as_deref().or(pages::source(&url).map(str::as_bytes));
            let (code, reason) = if page.is_some() { (200, w!("OK")) } else { (404, w!("Not Found")) };
            let (kind, keep) = if png.is_some() { ("image/png", "max-age=600") } else { ("text/html; charset=utf-8", "no-store") };
            let head = format!("Content-Type: {kind}\r\nCache-Control: {keep}\r\nContent-Security-Policy: default-src 'none'; style-src 'unsafe-inline'; script-src 'unsafe-inline'; img-src 'self' data:; frame-ancestors 'none'");
            let body = SHCreateMemStream(Some(page.unwrap_or_default()));
            a.SetResponse(&env.CreateWebResourceResponse(body.as_ref(), code, reason, &HSTRING::from(head))?)?;
        }
    });
    on!(web, add_WebMessageReceived, WebMessageReceivedEventHandler, |_, a| {
        let Some(a) = a else { return Ok(()) };
        // Only our own pages may give the browser orders.
        if !pages::is_own(&pages::from_engine(&get_str(|p| unsafe { a.Source(p) }))) {
            return Ok(());
        }
        let text = get_str(|p| unsafe { a.WebMessageAsJson(p) });
        if let Ok(m) = serde_json::from_str::<Value>(&text) {
            post(move || {
                with(id, |t, w| {
                    if t.own.get() {
                        pages::message(t, w, &m);
                    }
                })
            });
        }
    });
}

fn read_stream(s: &IStream) -> Vec<u8> {
    let (mut out, mut b) = (vec![], [0u8; 4096]);
    unsafe {
        let _ = s.Seek(0, STREAM_SEEK_SET, None);
        loop {
            let mut n = 0;
            if s.Read(b.as_mut_ptr() as *mut _, b.len() as u32, Some(&mut n)).is_err() || n == 0 || out.len() > 1_000_000 {
                return out;
            }
            out.extend_from_slice(&b[..n as usize]);
        }
    }
}
fn set_icon(t: &Tab, w: &Window, png: &[u8]) {
    let icon = Picture::from_png(png, 32).map(Rc::new);
    if icon.is_some() && !w.incognito {
        w.profile.save_icon(&t.url.borrow(), png);
    }
    t.icon.replace(icon);
    w.redraw(false);
}

/// The whole engine went (a crash, or Windows updating it): start it again.
fn engine_exited() {
    let a = app();
    if a.quitting.get() || a.env.take().is_none() {
        return;
    }
    a.profiles.borrow().iter().for_each(|p| p.synced.set(false));
    extensions::hide_popup();
    a.tabs().iter().for_each(|t| t.lost_engine());
    for w in a.windows() {
        if let Some(t) = w.active().filter(|t| t.state.get() == TabState::Freed) {
            activate(&w, &t);
        }
        w.redraw(true);
    }
}

fn after_navigation(t: &Rc<Tab>, w: &Rc<Window>, ok: bool) {
    if let Some(web) = t.web() {
        let s = pages::from_engine(&get_str(|p| unsafe { web.Source(p) }));
        if !s.is_empty() && s != "about:blank" {
            t.url.replace(s);
        }
        if ok && t.scroll.get() > 0 && t.own_navigation.get() && !t.stack_navigation.get() {
            let _ = unsafe { web.ExecuteScript(&HSTRING::from(format!("scrollTo(0,{})", t.scroll.get())), None) };
        }
    }
    t.loading.set(false);
    let url = t.url();
    if ok && !w.incognito && ["http", "https", "file"].contains(&url_scheme(&url).as_str()) {
        w.profile.history.borrow_mut().add(&url, &t.title.borrow(), now(), if t.stack_navigation.get() { 0 } else { 1 }, t.typed_next.get());
    }
    t.scroll.set(0);
    t.typed_next.set(0);
    t.own_navigation.set(false);
    t.stack_navigation.set(false);
    w.redraw(false);
    app().session_dirty.set(true);
}

/// A page asks for a new tab or window: a link with a target, `window.open`, or a click with Ctrl or Shift.
fn on_new_window(from: &Rc<Tab>, w: &Rc<Window>, a: &ICoreWebView2NewWindowRequestedEventArgs) {
    let url = get_str(|p| unsafe { a.Uri(p) });
    if !get_bool(|p| unsafe { a.IsUserInitiated(p) }) {
        return; // the pop-up blocker
    }
    if from.own.get() || pages::is_own(&pages::from_engine(&url)) {
        return;
    }
    let held = |k: VIRTUAL_KEY| unsafe { GetKeyState(k.0 as i32) < 0 || GetAsyncKeyState(k.0 as i32) < 0 };
    let middle = unsafe { GetAsyncKeyState(VK_MBUTTON.0 as i32) } as u16 & 0x8001 != 0;
    let (ctrl, shift) = (held(VK_CONTROL), held(VK_SHIFT));
    let f = unsafe { a.WindowFeatures() }.ok();
    let sized = f.as_ref().is_some_and(|f| get_bool(|p| unsafe { f.HasSize(p) }));
    if sized && !(ctrl || shift || middle) {
        // A small window of its own, such as "Sign in with ...".
        let (mut cw, mut ch, mut r) = (500, 600, RECT::default());
        unsafe {
            if let Some(f) = f {
                let _ = f.Width(&mut cw);
                let _ = f.Height(&mut ch);
            }
            let _ = GetWindowRect(w.hwnd(), &mut r);
        }
        let (cw, ch) = (w.s(cw.clamp(200, 3000) as i32), w.s(ch.clamp(150, 2000) as i32 + 80));
        let (x, y) = (r.left + (r.right - r.left - cw) / 2, r.top.max(r.top + (r.bottom - r.top - ch) / 2));
        let n = Window::open(w.profile.clone(), w.incognito, true, Some(RECT { left: x, top: y, right: x + cw, bottom: y + ch }), SW_SHOWNORMAL);
        open_tab(&n, &url, true, None, Some(from), Some(a));
        return;
    }
    if shift && !ctrl && !middle {
        open_tab(&app().new_window(&w.profile, w.incognito), &url, true, None, Some(from), Some(a));
        return;
    }
    let mut host = w.clone();
    if w.popup {
        // Links in a small window open in a normal one.
        let other = app().windows().into_iter().rev().find(|x| !x.popup && x.incognito == w.incognito && x.profile.id == w.profile.id);
        host = other.unwrap_or_else(|| app().new_window(&w.profile, w.incognito));
    }
    open_tab(&host, &url, !(ctrl || middle) || shift, None, Some(from), Some(a));
}

/// The right-click menu: Chrome's choices for links and selected text, on top of the engine's own.
fn context_menu(t: &Rc<Tab>, w: &Rc<Window>, a: &ICoreWebView2ContextMenuRequestedEventArgs) -> windows::core::Result<()> {
    unsafe {
        let env = app().env().ok_or(windows::Win32::Foundation::E_FAIL)?.cast::<ICoreWebView2Environment9>()?;
        let (target, items) = (a.ContextMenuTarget()?, a.MenuItems()?);
        let mut n = 0;
        items.Count(&mut n)?;
        for i in (0..n).rev() {
            let item = items.GetValueAtIndex(i)?;
            if ["openLinkInNewWindow", "webSearch"].contains(&get_str(|p| item.Name(p)).as_str()) {
                items.RemoveValueAtIndex(i)?; // replaced by the ones below
            }
        }
        let at = Cell::new(0);
        let id = t.id;
        let add = |label: &str, f: Rc<dyn Fn(&Rc<Tab>, &Rc<Window>)>| -> windows::core::Result<()> {
            let item = env.CreateContextMenuItem(&HSTRING::from(label), None, COREWEBVIEW2_CONTEXT_MENU_ITEM_KIND_COMMAND)?;
            on!(item, add_CustomItemSelected, CustomItemSelectedEventHandler, |_, _| {
                let f = f.clone();
                post(move || with(id, |t, w| f(t, w)));
            });
            items.InsertValueAtIndex(at.replace(at.get() + 1), &item)
        };
        if get_bool(|p| target.HasLinkUri(p)) {
            let url = get_str(|p| target.LinkUri(p));
            if !["javascript", "feather"].contains(&url_scheme(&url).as_str()) {
                let u = url.clone();
                add("Open link in new tab", Rc::new(move |t, w| drop(open_tab(w, &u, false, None, Some(t), None))))?;
                let u = url.clone();
                add("Open link in new window", Rc::new(move |_, w| drop(new_tab(&app().new_window(&w.profile, w.incognito), &u, true))))?;
                if !w.incognito {
                    add("Open link in incognito window", Rc::new(move |_, w| drop(new_tab(&app().new_window(&w.profile, true), &url, true))))?;
                }
            }
        }
        if get_bool(|p| target.HasSelection(p)) {
            let sel = get_str(|p| target.SelectionText(p)).trim().to_string();
            if !sel.is_empty() {
                let mut shown = clip(&sel, 30).replace(['\n', '\r', '\t'], " ").replace('&', "&&");
                if sel.chars().count() > 30 {
                    shown.push('…');
                }
                let label = format!("Search {} for “{shown}”", app().set.borrow().search_name);
                add(&label, Rc::new(move |t, w| {
                    let u = app().set.borrow().search_url(&sel);
                    open_tab(w, &u, true, None, Some(t), None);
                }))?;
            }
        }
    }
    Ok(())
}

// ---------------------------------------------------------------- tab operations

pub fn new_tab(w: &Rc<Window>, url: &str, front: bool) -> Rc<Tab> {
    open_tab(w, url, front, None, None, None)
}
/// A tab opened from the page in front, which it goes next to and returns to when it is closed.
pub fn new_tab_from(w: &Rc<Window>, url: &str, front: bool) -> Rc<Tab> {
    open_tab(w, url, front, None, w.active().as_ref(), None)
}

pub fn open_tab(w: &Rc<Window>, url: &str, front: bool, at: Option<usize>, opener: Option<&Rc<Tab>>, asked: Option<&ICoreWebView2NewWindowRequestedEventArgs>) -> Rc<Tab> {
    let t = Tab::new(w, url);
    let opener_id = opener.map_or(0, |o| o.id);
    t.opener.set(opener_id);
    {
        let mut tabs = w.tabs.borrow_mut();
        let at = at.unwrap_or_else(|| match tabs.iter().position(|x| x.id == opener_id) {
            // Like Chrome: a tab opened from a page goes next to it, after its other children.
            Some(i) => i + 1 + tabs[i + 1..].iter().take_while(|x| x.opener.get() == opener_id).count(),
            None => tabs.len(),
        });
        let pins = tabs.iter().filter(|x| x.pinned.get()).count();
        let at = at.max(pins).min(tabs.len());
        tabs.insert(at, t.clone());
    }
    if let Some(a) = asked {
        t.loading.set(true);
        create_view(&t, Asked(unsafe { a.GetDeferral() }.ok().map(|d| (a.clone(), d))));
    } else if !t.url.borrow().is_empty() {
        t.icon.replace(w.profile.icon_for(&t.url()));
        if front {
            t.state.set(TabState::Freed); // `activate` opens it
        } else {
            t.loading.set(true);
            create_view(&t, Asked(None));
        }
    }
    if front || w.active().is_none() {
        activate(w, &t);
    } else {
        t.rest_now();
        w.layout();
        w.redraw(false);
    }
    app().session_dirty.set(true);
    t
}

pub fn hide(t: &Tab) {
    t.rest_now();
    if let Some(c) = t.ctrl() {
        unsafe {
            let _ = c.SetIsVisible(false);
            if let Some(w) = t.web_as::<ICoreWebView2_19>() {
                let _ = w.SetMemoryUsageTargetLevel(COREWEBVIEW2_MEMORY_USAGE_TARGET_LEVEL_LOW);
            }
        }
    }
}
pub fn show(t: &Tab) {
    if let Some(c) = t.ctrl() {
        unsafe {
            if let Some(w) = t.web_as::<ICoreWebView2_19>() {
                let _ = w.SetMemoryUsageTargetLevel(COREWEBVIEW2_MEMORY_USAGE_TARGET_LEVEL_NORMAL);
            }
            let _ = c.SetIsVisible(true); // also wakes a frozen page
        }
        if t.state.get() == TabState::Asleep {
            t.state.set(TabState::Live);
        }
    }
}

/// Brings a tab to the front, opening its page if it has none.
pub fn activate(w: &Rc<Window>, t: &Rc<Tab>) {
    if let Some(old) = w.active().filter(|o| o.id != t.id) {
        w.close_find();
        // Keep what was being typed in the address bar with its tab.
        if w.omni.editing.get() {
            old.unfinished.replace(Some(w.edit_text()));
            w.stop_editing();
        }
        hide(&old);
    }
    w.set_active(Some(t.clone()));
    t.hidden_since.set(0);
    t.checked.set(false);
    w.hide_list();
    extensions::hide_popup();
    let h = w.hwnd();
    if t.state.get() == TabState::Freed && !t.crashed.get() && !t.url.borrow().is_empty() {
        t.loading.set(true);
        create_view(t, Asked(None));
    } else if !unsafe { IsIconic(h) }.as_bool() {
        show(t);
    }
    if w.full.get() != t.fullscreen.get() {
        w.set_full(t.fullscreen.get());
    }
    w.show_url(true);
    w.layout();
    w.redraw(true);
    w.set_title(&t.window_title());
    if t.state.get() == TabState::Empty {
        w.focus_address(true);
    } else if t.ctrl().is_some() && unsafe { GetForegroundWindow() } == h {
        t.focus_page();
    } else if unsafe { GetFocus() } == w.edit() {
        let _ = unsafe { SetFocus(Some(h)) };
    }
    app().session_dirty.set(true);
}

pub fn close(t: &Rc<Tab>, remember: bool) {
    let Some(w) = t.win() else { return };
    let Some(i) = w.index(t) else { return };
    let a = app();
    let tabs = w.tabs.borrow().clone();
    if tabs.len() == 1 {
        return a.close_window(&w);
    }
    if remember && !w.incognito && !w.popup && !t.url.borrow().is_empty() {
        let mut c = a.closed.borrow_mut();
        c.push(ClosedTab { url: t.url(), title: t.title(), back: t.back.borrow().clone(), profile: w.profile.id.clone(), ..ClosedTab::default() });
        if c.len() > 25 {
            c.remove(0);
        }
    }
    let mut next = None;
    if t.fronts() {
        // Back to the page that opened it, else the tab that takes its place.
        let from = t.opener.get();
        next = tabs.iter().find(|x| from != 0 && x.id == from).cloned();
        if let Some(n) = tabs.get(i + 1).filter(|n| next.is_none() || n.opener.get() == from) {
            next = Some(n.clone());
        }
        next = next.or_else(|| tabs.get(if i > 0 { i - 1 } else { 1 }).cloned());
        w.set_active(None);
    }
    w.tabs.borrow_mut().remove(i);
    match next {
        Some(n) => activate(&w, &n),
        None => {
            w.layout();
            w.redraw(false);
        }
    }
    a.session_dirty.set(true);
}

pub fn move_tab(w: &Window, from: usize, to: usize) {
    {
        let mut tabs = w.tabs.borrow_mut();
        if from == to || from >= tabs.len() || to >= tabs.len() || tabs[from].pinned.get() != tabs[to].pinned.get() {
            return;
        }
        let t = tabs.remove(from);
        tabs.insert(to, t);
    }
    w.redraw(false);
    app().session_dirty.set(true);
}

pub fn set_pinned(w: &Window, t: &Rc<Tab>, on: bool) {
    let Some(i) = w.index(t) else { return };
    {
        let mut tabs = w.tabs.borrow_mut();
        tabs.remove(i);
        let pins = tabs.iter().filter(|x| x.pinned.get()).count();
        t.pinned.set(on);
        tabs.insert(pins, t.clone());
    }
    w.redraw(false);
    app().session_dirty.set(true);
}

pub fn move_to_window(t: &Rc<Tab>, to: &Rc<Window>, at: Option<usize>) {
    let Some(from) = t.win() else { return };
    let Some(i) = from.index(t) else { return };
    if from.hwnd() == to.hwnd() || from.incognito != to.incognito || from.profile.id != to.profile.id {
        return;
    }
    let was_front = t.fronts();
    from.tabs.borrow_mut().remove(i);
    let left = from.tabs.borrow().clone();
    if was_front {
        from.set_active(None);
    }
    t.win.replace(Rc::downgrade(to));
    t.opener.set(0);
    if let Some(c) = t.ctrl() {
        let _ = unsafe { c.SetParentWindow(to.hwnd()) };
    }
    {
        let mut tabs = to.tabs.borrow_mut();
        let at = at.unwrap_or(tabs.len()).min(tabs.len());
        tabs.insert(at, t.clone());
    }
    activate(to, t);
    if left.is_empty() {
        app().close_window(&from);
    } else if was_front {
        activate(&from, &left[i.min(left.len() - 1)]);
    } else {
        from.redraw(false);
    }
}

/// Our own pages and websites live in different engine profiles, so going between them needs a new view.
fn switch_view(t: &Rc<Tab>, url: &str) {
    t.close_view();
    t.url.replace(url.into());
    t.title.take();
    t.audible.set(false);
    t.crashed.set(false);
    t.loading.set(true);
    t.icon.take();
    create_view(t, Asked(None));
    if let Some(w) = t.win() {
        w.show_url(true);
        w.layout();
        w.redraw(true);
    }
}

pub fn go(t: &Rc<Tab>, url: &str, typed: bool) {
    let Some(w) = t.win() else { return };
    if !url.is_empty() {
        w.close_offer(); // the person has moved on
    }
    match url {
        "" => return,
        "feather://downloads" => return show_downloads(&w),
        "feather://newtab" => {
            if t.state.get() != TabState::Empty {
                t.close_view();
                t.state.set(TabState::Empty);
                t.url.take();
                t.title.take();
                t.icon.take();
                t.loading.set(false);
                t.audible.set(false);
                activate(&w, t);
            }
            return;
        }
        _ => {}
    }
    t.typed_next.set(typed as i64);
    t.crashed.set(false);
    t.unfinished.take();
    let Some(web) = t.web() else {
        let creating = t.state.get() == TabState::Loading;
        t.url.replace(url.into());
        t.title.take();
        t.loading.set(true);
        if !creating {
            create_view(t, Asked(None));
        }
        w.show_url(true);
        w.layout();
        w.redraw(true);
        return;
    };
    if t.own.get() != pages::is_own(url) {
        if !t.url.borrow().is_empty() {
            t.back.borrow_mut().push(NavEntry { url: t.url(), title: t.title() });
        }
        t.forward.borrow_mut().clear();
        return switch_view(t, url);
    }
    t.own_navigation.set(true);
    t.scroll.set(0);
    unsafe {
        if web.Navigate(&HSTRING::from(pages::to_engine(url))).is_err() {
            t.own_navigation.set(false);
            if typed {
                let search = app().set.borrow().search_url(url);
                let _ = web.Navigate(&HSTRING::from(search));
            }
        }
    }
    t.focus_page();
}

/// Back or forward: through the page's own history first, then through what was saved from an earlier life of the tab.
pub fn go_back(t: &Rc<Tab>) {
    let can = t.web().filter(|w| get_bool(|p| unsafe { w.CanGoBack(p) }));
    match can {
        Some(w) => {
            t.stack_navigation.set(true);
            let _ = unsafe { w.GoBack() };
        }
        None => through_saved(t, &t.back, &t.forward),
    }
}
pub fn go_forward(t: &Rc<Tab>) {
    let can = t.web().filter(|w| get_bool(|p| unsafe { w.CanGoForward(p) }));
    match can {
        Some(w) => {
            t.stack_navigation.set(true);
            let _ = unsafe { w.GoForward() };
        }
        None => through_saved(t, &t.forward, &t.back),
    }
}
fn through_saved(t: &Rc<Tab>, from: &RefCell<Vec<NavEntry>>, to: &RefCell<Vec<NavEntry>>) {
    let Some(e) = from.borrow_mut().pop() else { return };
    to.borrow_mut().push(NavEntry { url: t.url(), title: t.title() });
    t.own_navigation.set(true);
    t.stack_navigation.set(true);
    match t.web() {
        Some(_) if t.own.get() != pages::is_own(&e.url) => switch_view(t, &e.url),
        Some(w) => drop(unsafe { w.Navigate(&HSTRING::from(pages::to_engine(&e.url))) }),
        None => {
            t.url.replace(e.url);
            if let Some(w) = t.win() {
                activate(&w, t);
            }
        }
    }
}

pub fn reload(t: &Rc<Tab>, hard: bool) {
    t.crashed.set(false);
    match t.web() {
        Some(w) if hard => drop(unsafe { w.CallDevToolsProtocolMethod(w!("Page.reload"), w!("{\"ignoreCache\":true}"), None) }),
        Some(w) => drop(unsafe { w.Reload() }),
        None if !t.url.borrow().is_empty() && t.state.get() != TabState::Loading => {
            t.state.set(TabState::Freed);
            if let Some(w) = t.win() {
                activate(&w, t);
            }
        }
        None => {}
    }
}
pub fn stop(t: &Tab) {
    if let Some(w) = t.web() {
        let _ = unsafe { w.Stop() };
    }
}
pub fn set_muted(t: &Tab, on: bool) {
    t.muted.set(on);
    if let Some(w) = t.web_as::<ICoreWebView2_8>() {
        let _ = unsafe { w.SetIsMuted(on) };
    }
    t.redraw();
}

pub fn reopen_closed(w: &Rc<Window>) {
    let a = app();
    let c = a.closed.borrow_mut().pop();
    let Some(c) = c else {
        if last::count() > 0 {
            last::reopen(w);
        }
        return;
    };
    let p = a.profile(&c.profile).unwrap_or_else(|| w.profile.clone());
    let w = if c.window || w.incognito || w.popup || w.profile.id != p.id { a.new_window(&p, false) } else { w.clone() };
    let t = new_tab(&w, &c.url, true);
    t.title.replace(c.title);
    t.back.replace(c.back);
    for e in c.rest {
        let x = new_tab(&w, "", false);
        x.url.replace(e.url);
        x.title.replace(e.title);
        x.state.set(TabState::Freed);
    }
    w.redraw(true);
}

pub fn show_downloads(w: &Window) {
    match w.active().and_then(|t| t.web_as::<ICoreWebView2_9>()) {
        Some(web) => unsafe {
            let open = get_bool(|p| web.IsDefaultDownloadDialogOpen(p));
            let _ = if open { web.CloseDefaultDownloadDialog() } else { web.OpenDefaultDownloadDialog() };
        },
        // No page open to show the list over: open the folder.
        None => shell_open(&path_str(&known_folder(&windows::Win32::UI::Shell::FOLDERID_Downloads))),
    }
}

/// A page's history, split at the page being shown.
pub fn page_history(web: &ICoreWebView2, then: impl FnOnce(Vec<NavEntry>, Vec<NavEntry>) + 'static) {
    let done = once!(CallDevToolsProtocolMethodCompletedHandler, |_, text| {
        let j: Value = serde_json::from_str(&text).unwrap_or_default();
        let at = j.int("currentIndex", 0).max(0) as usize;
        let (mut back, mut forward) = (vec![], vec![]);
        for (i, e) in j.list("entries").iter().enumerate() {
            let n = NavEntry { url: pages::from_engine(&e.str("url")), title: e.str("title") };
            if i != at && !n.url.is_empty() && n.url != "about:blank" {
                if i < at { back.push(n) } else { forward.push(n) }
            }
        }
        then(back, forward);
    });
    let _ = unsafe { web.CallDevToolsProtocolMethod(w!("Page.getNavigationHistory"), w!("{}"), done) };
}

pub fn root_of(h: HWND) -> HWND {
    unsafe { GetAncestor(h, GA_ROOT) }
}
