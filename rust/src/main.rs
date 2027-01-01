//! Feather: a small, fast web browser for Windows, written in Rust.
#![cfg_attr(not(test), windows_subsystem = "windows")]
mod adblock;
mod app;
mod cookies;
mod crx;
mod engine;
mod extensions;
mod find;
mod gfx;
mod import;
mod keys;
mod last;
mod memory;
mod menus;
mod omnibox;
mod pages;
mod paint;
mod passwords;
mod store;
mod tabs;
mod util;
mod window;

use std::path::PathBuf;

use windows::Win32::Foundation::*;
use windows::Win32::System::Com::{COINIT_APARTMENTTHREADED, CoInitializeEx};
use windows::Win32::System::DataExchange::COPYDATASTRUCT;
use windows::Win32::System::Diagnostics::Debug::{EXCEPTION_POINTERS, RtlCaptureStackBackTrace, SetUnhandledExceptionFilter};
use windows::Win32::System::Threading::{CreateMutexW, ExitProcess};
use windows::Win32::UI::Input::KeyboardAndMouse::VIRTUAL_KEY;
use windows::Win32::UI::WindowsAndMessaging::*;
use windows::core::{HSTRING, PCWSTR, w};

use app::{App, app, post, run_posted};
use keys::Mods;
use util::*;

const MSG_CLASS: PCWSTR = w!("FeatherRustMessages");
const TICK: usize = 1;
const SAVE: usize = 2;

#[derive(Default)]
struct Args {
    urls: Vec<String>,
    incognito: bool,
    new_window: bool,
    profile: String,
    data: String,
    engine: String,
    chrome: String,
}
impl Args {
    fn parse(args: impl Iterator<Item = String>) -> Args {
        let mut a = Args::default();
        for s in args {
            if s == "--incognito" {
                a.incognito = true;
            } else if s == "--new-window" {
                a.new_window = true;
            } else if let Some((k, v)) = s.split_once('=').filter(|_| s.starts_with("--")) {
                match k {
                    "--profile" => a.profile = v.into(),
                    "--data-dir" => a.data = v.into(),
                    "--engine-args" => a.engine = v.into(),
                    "--chrome-dir" => a.chrome = v.into(),
                    _ => {}
                }
            } else if !s.starts_with("--") {
                let file = if s.contains("://") { None } else { std::path::absolute(&s).ok().filter(|f| f.exists()) };
                let url = fix_url(&file.map_or(s, |f| path_str(&f)));
                // Other programs may only hand us ordinary addresses.
                if ["http", "https", "file"].contains(&url_scheme(&url).as_str()) {
                    a.urls.push(url);
                }
            }
        }
        a
    }
}

fn open(a: &Args, first: bool) {
    let g = app();
    let named = g.profile(&a.profile);
    let front = g.front().filter(|_| !first);
    let p = named.or_else(|| front.as_ref().map(|w| w.profile.clone())).unwrap_or_else(|| g.profiles.borrow()[0].clone());
    let fits = |w: &std::rc::Rc<window::Window>| !w.incognito && !w.popup && w.profile.id == p.id;
    let mut w = None;
    if !a.incognito && !a.new_window && !first {
        w = front.filter(fits).or_else(|| g.windows().into_iter().find(fits));
    }
    let reopen = first && !a.incognito && g.set.borrow().reopen;
    let restored = reopen && matches!(load_json(&g.data_dir.join("session.json")), Some(serde_json::Value::Array(l)) if g.open_session(&l, None));
    if restored {
        w = g.windows().into_iter().rfind(|w| !w.incognito);
    }
    let fresh = w.is_none();
    let w = w.unwrap_or_else(|| if first { g.first_window(&p, a.incognito) } else { g.new_window(&p, a.incognito) });
    let start = g.set.borrow().start_pages.clone();
    if first && a.urls.is_empty() && !restored && !a.incognito && !start.is_empty() {
        for (i, u) in start.iter().enumerate() {
            tabs::new_tab(&w, u, i == 0);
        }
    } else if a.urls.is_empty() && !restored && (fresh || !first) {
        tabs::new_tab(&w, "", true);
    }
    for u in &a.urls {
        tabs::new_tab(&w, u, true);
    }
    if first {
        w.offer_last();
    } else {
        menus::bring_front(w.hwnd());
    }
}

unsafe extern "system" fn message_proc(h: HWND, m: u32, wp: WPARAM, lp: LPARAM) -> LRESULT {
    if run_posted(m, lp) {
        return LRESULT(0);
    }
    match m {
        WM_TIMER => {
            if wp.0 == TICK {
                memory::tick();
                cookies::tick();
            } else if wp.0 == SAVE && app().session_dirty.get() && !app().quitting.get() {
                app().save_session();
            }
            LRESULT(0)
        }
        WM_COPYDATA => {
            // Windows copies these from the other process for as long as this message lasts.
            let c = unsafe { &*(lp.0 as *const COPYDATASTRUCT) };
            if c.dwData != 1 || c.lpData.is_null() {
                return LRESULT(0);
            }
            let text = unsafe { std::slice::from_raw_parts(c.lpData as *const u8, c.cbData as usize) };
            if let Ok(list) = serde_json::from_slice::<Vec<String>>(text) {
                post(move || open(&Args::parse(list.into_iter()), false));
            }
            LRESULT(1)
        }
        _ => unsafe { DefWindowProcW(h, m, wp, lp) },
    }
}

/// Another copy is already running: give it what we were asked to open, and leave.
fn hand_over(tag: &HSTRING, args: &[String]) -> bool {
    let absolute = args.iter().map(|s| if s.starts_with("--") || s.contains("://") { s.clone() } else { std::path::absolute(s).ok().filter(|f| f.exists()).map_or(s.clone(), |f| path_str(&f)) });
    let text = serde_json::to_vec(&absolute.collect::<Vec<_>>()).unwrap_or_default();
    for _ in 0..40 {
        if let Ok(o) = unsafe { FindWindowExW(Some(HWND_MESSAGE), None, MSG_CLASS, tag) } {
            let d = COPYDATASTRUCT { dwData: 1, cbData: text.len() as u32, lpData: text.as_ptr() as *mut _ };
            let (mut pid, mut r) = (0, 0);
            unsafe {
                GetWindowThreadProcessId(o, Some(&mut pid));
                let _ = AllowSetForegroundWindow(pid);
                SendMessageTimeoutW(o, WM_COPYDATA, WPARAM(0), LPARAM(&d as *const _ as isize), SMTO_ABORTIFHUNG, 5000, Some(&mut r));
            }
            return r != 0;
        }
        std::thread::sleep(std::time::Duration::from_millis(50));
    }
    false
}

fn main() {
    let list: Vec<String> = std::env::args_os().skip(1).map(|a| a.to_string_lossy().into_owned()).collect();
    let a = Args::parse(list.iter().cloned());
    let testing = !a.data.is_empty();
    let data = if testing { PathBuf::from(&a.data) } else { local_app_data().join("Feather Rust") };
    let _ = std::fs::create_dir_all(&data);
    let hash: String = sha256(path_str(&data).to_lowercase().as_bytes())[..8].iter().map(|b| format!("{b:02x}")).collect();
    let tag = HSTRING::from(format!("FeatherRust{hash}"));
    let _only_one = unsafe { CreateMutexW(None, false, &tag) };
    if unsafe { GetLastError() } == ERROR_ALREADY_EXISTS && hand_over(&tag, &list) {
        return;
    }
    if unsafe { CoInitializeEx(None, COINIT_APARTMENTTHREADED) }.is_err() {
        return;
    }
    gfx::start_gdiplus();
    let (engine, chrome) = if testing { (a.engine.clone(), Some(PathBuf::from(&a.chrome)).filter(|_| !a.chrome.is_empty())) } else { Default::default() };
    let g = App::install(data, chrome, engine);
    unsafe {
        let c = WNDCLASSW { lpfnWndProc: Some(message_proc), hInstance: window::instance(), lpszClassName: MSG_CLASS, ..Default::default() };
        RegisterClassW(&c);
        let h = CreateWindowExW(WINDOW_EX_STYLE(0), MSG_CLASS, &tag, WINDOW_STYLE(0), 0, 0, 0, 0, Some(HWND_MESSAGE), None, Some(window::instance()), None);
        g.msg.set(h.unwrap_or_default());
    }
    // A bug that stops the browser leaves a line in the log saying where it was.
    std::panic::set_hook(Box::new(|p| app::log(&format!("stopped: {p}").replace('\n', " "))));
    unsafe { SetUnhandledExceptionFilter(Some(crashed)) };
    g.load_profiles();
    last::take();
    open(&a, true);
    g.with_engine(|| {}); // warm the engine up while the first page is being picked
    unsafe {
        SetCoalescableTimer(Some(g.msg.get()), TICK, 5000, None, 2000);
        SetCoalescableTimer(Some(g.msg.get()), SAVE, 15000, None, 5000);
        let mut m = MSG::default();
        while GetMessageW(&mut m, None, 0, 0).0 > 0 {
            if (m.message == WM_KEYDOWN || m.message == WM_SYSKEYDOWN) && shortcut(&m) {
                continue;
            }
            let _ = TranslateMessage(&m);
            DispatchMessageW(&m);
        }
    }
    g.env.take();
    g.profiles.borrow().iter().for_each(|p| p.history.borrow_mut().compact());
    // Everything is saved; let Windows take the rest back at once rather than tidying up slowly.
    unsafe { ExitProcess(0) }
}

/// The same for a crash inside Windows or the engine: what it was, and the calls that led there as offsets into
/// this program.
unsafe extern "system" fn crashed(e: *const EXCEPTION_POINTERS) -> i32 {
    let mut frames = [std::ptr::null_mut(); 40];
    let base = window::instance().0 as usize;
    unsafe {
        let r = &*(*e).ExceptionRecord;
        let n = RtlCaptureStackBackTrace(0, &mut frames, None) as usize;
        let ours: Vec<String> = frames[..n].iter().map(|f| (*f as usize).wrapping_sub(base)).filter(|f| *f < 1 << 24).map(|f| format!("{f:x}")).collect();
        app::log(&format!("crashed: {:08x} at {:x}, called from {}", r.ExceptionCode.0, (r.ExceptionAddress as usize).wrapping_sub(base), ours.join(" ")));
    }
    0 // Windows takes it from here
}

/// Keys pressed while the window or the address bar has the focus. Those pressed in a page come from the engine.
fn shortcut(m: &MSG) -> bool {
    let Some(w) = app().window(tabs::root_of(m.hwnd)) else { return false };
    if ![w.hwnd(), w.edit(), w.find.edit.get()].contains(&m.hwnd) {
        return false;
    }
    let (vk, mods) = (VIRTUAL_KEY(m.wParam.0 as u16), Mods::now());
    if (m.hwnd == w.edit() && w.address_key(vk, mods)) || (m.hwnd == w.find.edit.get() && w.find_key(vk, mods)) {
        return true;
    }
     !mods.alt_gr && keys::handle(&w, vk, mods, false)
}
