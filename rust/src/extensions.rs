//! Chrome extensions: installing, updating, and their toolbar pop-ups.
//!
//! The engine runs the extensions themselves. It has no buttons or pop-ups for them, so those are here.
use std::cell::{Cell, RefCell};
use std::collections::HashSet;
use std::path::{Path, PathBuf};
use std::rc::Rc;
use std::sync::atomic::{AtomicU32, Ordering};

use serde_json::{Value, json};
use webview2_com::Microsoft::Web::WebView2::Win32::*;
use windows::Win32::Foundation::*;
use windows::Win32::Globalization::GetUserDefaultLocaleName;
use windows::Win32::Graphics::Gdi::*;
use windows::Win32::UI::Input::KeyboardAndMouse::VK_ESCAPE;
use windows::Win32::UI::WindowsAndMessaging::*;
use windows::core::{HSTRING, Interface, PCWSTR, w};

use crate::app::*;
use crate::gfx::{Picture, rect};
use crate::util::*;
use crate::window::{Window, instance, monitor};
use crate::{crx, tabs};
use crate::{on, once};

#[derive(Clone, Default)]
pub struct ExtInfo {
    pub id: String,
    pub name: String,
    pub version: String,
    pub description: String,
    pub dir: PathBuf,
    pub popup: String,
    pub options: String,
    pub icon: String,
    pub enabled: bool,
    pub pinned: bool,
    pub from_store: bool,
    pub picture: Option<Rc<Picture>>,
}

// ---------------------------------------------------------------- what's installed

impl ExtInfo {
    fn load_picture(&mut self) {
        self.picture = None;
        if !self.icon.is_empty() {
            self.picture = std::fs::read(self.dir.join(self.icon.replace('/', "\\"))).ok().and_then(|png| Picture::from_png(&png, 36)).map(Rc::new);
        }
    }
}
pub fn load(profile_dir: &Path) -> Vec<ExtInfo> {
    let file = load_json(&profile_dir.join("extensions.json"));
    file.as_ref()
        .and_then(Value::as_array)
        .into_iter()
        .flatten()
        .filter_map(|j| {
            let dir = j.str("dir");
            let mut e = read_manifest(Path::new(&dir)).ok().filter(|_| !dir.is_empty())?;
            e.id = j.str("id");
            e.enabled = j.truth("enabled", true);
            e.pinned = j.truth("pinned", false);
            e.from_store = j.truth("store", false);
            e.load_picture();
            Some(e)
        })
        .collect()
}
impl Profile {
    pub fn ext(&self, id: &str) -> Option<ExtInfo> {
        self.exts.borrow().iter().find(|e| e.id == id).cloned()
    }
    fn save_exts(&self) {
        let l: Vec<Value> = self
            .exts
            .borrow()
            .iter()
            .map(|e| json!({"id": e.id, "dir": path_str(&e.dir), "name": e.name, "enabled": e.enabled, "pinned": e.pinned, "store": e.from_store}))
            .collect();
        save_json(&self.dir.join("extensions.json"), &Value::Array(l));
    }
    fn change_ext(&self, id: &str, f: impl FnOnce(&mut ExtInfo)) {
        if let Some(e) = self.exts.borrow_mut().iter_mut().find(|e| e.id == id) {
            f(e);
        }
        self.save_exts();
    }
}
/// Shows or hides an extension's button; None flips it.
pub fn set_pinned(p: &Profile, id: &str, on: Option<bool>) {
    p.change_ext(id, |e| e.pinned = on.unwrap_or(!e.pinned));
    app().refresh();
}

/// "__MSG_name__" stands for a translated text in _locales.
fn translate(dir: &Path, default: &str, s: &str) -> String {
    let Some(key) = s.strip_prefix("__MSG_").and_then(|k| k.strip_suffix("__")) else { return s.into() };
    let mut b = [0u16; 85];
    unsafe { GetUserDefaultLocaleName(&mut b) };
    let mine = narrow(&b).replace('-', "_");
    let short = mine.split('_').next().unwrap_or("").to_string();
    for l in [&mine[..], &short, default, "en", "en_US"] {
        if l.is_empty() || l.contains(['\\', '/', '.']) {
            continue;
        }
        let Some(Value::Object(m)) = load_json(&dir.join("_locales").join(l).join("messages.json")) else { continue };
        if let Some(t) = m.iter().find(|(k, _)| k.eq_ignore_ascii_case(key)).and_then(|(_, v)| v["message"].as_str()) {
            return t.into();
        }
    }
    s.into()
}

/// A path inside the extension's own folder, or nothing.
fn inside(s: &str) -> String {
    let mut s = s;
    while let Some(r) = s.strip_prefix('/').or_else(|| s.strip_prefix("./")) {
        s = r;
    }
    if s.contains("..") || s.contains([':', '\\']) { String::new() } else { s.into() }
}

pub fn read_manifest(dir: &Path) -> Result<ExtInfo, String> {
    let m = load_json(&dir.join("manifest.json")).filter(Value::is_object).ok_or("There's no readable manifest.json in that folder.")?;
    let language = m.str("default_locale");
    let text = |k: &str| translate(dir, &language, m[k].as_str().unwrap_or("")).trim().to_string();
    let mut e = ExtInfo { name: text("name"), description: text("description"), version: m.str("version"), dir: dir.into(), enabled: true, ..Default::default() };
    if e.name.is_empty() {
        e.name = "Extension".into();
    }
    if m["theme"].is_object() {
        return Err("Chrome themes can't be used here.".into());
    }
    if m["app"].is_object() {
        return Err("This is an old Chrome app, not an extension.".into());
    }
    if m.int("manifest_version", 0) < 3 {
        return Err(format!("{} is made for an older kind of extension (Manifest V2) that Chrome has stopped running too.", e.name));
    }
    e.popup = inside(&m["action"].str("default_popup"));
    e.options = inside(m["options_ui"]["page"].as_str().or(m["options_page"].as_str()).unwrap_or(""));
    e.icon = best_icon(&m["icons"]);
    if e.icon.is_empty() {
        e.icon = best_icon(&m["action"]["default_icon"]);
    }
    if e.icon.to_lowercase().ends_with(".svg") {
        e.icon.clear();
    }
    Ok(e)
}
/// The nearest size at or above 32.
fn best_icon(v: &Value) -> String {
    match v {
        Value::String(s) => inside(s),
        Value::Object(o) => {
            let sized = o.iter().filter_map(|(k, v)| Some((k.parse::<i32>().ok()?, v.as_str()?)));
            let best = sized.min_by_key(|(n, _)| if *n >= 32 { n - 32 } else { 10_000 - n });
            best.map(|(_, s)| inside(s)).unwrap_or_default()
        }
        _ => String::new(),
    }
}

// ---------------------------------------------------------------- installing

fn copy_tree(from: &Path, to: &Path, depth: usize) -> std::io::Result<()> {
    if depth > 30 {
        return Err(std::io::ErrorKind::InvalidInput.into());
    }
    std::fs::create_dir_all(to)?;
    for f in list_dir(from, false).iter().filter(|f| depth > 0 || !f.starts_with('_')) {
        std::fs::write(to.join(f), std::fs::read(from.join(f))?)?;
    }
    for d in list_dir(from, true) {
        // Names that start with "_" are Chrome's own (_metadata); the engine refuses folders that have them.
        if depth > 0 || !d.starts_with('_') || d == "_locales" || d == "_platform_specific" {
            copy_tree(&from.join(&d), &to.join(&d), depth + 1)?;
        }
    }
    Ok(())
}

pub type Done = Box<dyn FnOnce(Result<String, String>)>;

const PATIENCE: u64 = 60_000; // for one extension, in milliseconds

/// Hands an unpacked extension to the engine. `dir` is already inside the profile.
fn add_to_engine(p: &Rc<Profile>, dir: PathBuf, from_store: bool, done: Done) {
    let e = match read_manifest(&dir) {
        Ok(e) => e,
        Err(why) => {
            remove_tree(&dir);
            return done(Err(why));
        }
    };
    let pid = p.id.clone();
    with_hidden_view(p, move |engine| {
        let fail = |why: String, done: Done| {
            remove_tree(&dir);
            done(Err(why));
        };
        let Some(engine) = engine else { return fail("The web engine isn't running. Try again.".into(), done) };
        let Ok(p7) = engine.cast::<ICoreWebView2Profile7>() else {
            return fail("This PC's WebView2 Runtime is too old for extensions. Run Windows Update and try again.".into(), done);
        };
        let path = HSTRING::from(dir.as_os_str());
        // The engine may not answer. Whoever waits goes on after a while, and the extension still counts if it comes later.
        let told = Rc::new(Cell::new(Some(done)));
        let over = hold_hidden_view(&pid);
        let (late, name) = (told.clone(), e.name.clone());
        later(PATIENCE, move || {
            if let Some(done) = late.take() {
                log("the engine hasn't answered about an extension yet");
                done(Err(format!("{name} wasn't finished after a minute. If it doesn't show up under Extensions, add it from its page in the Chrome Web Store.")));
            }
        });
        let (refused, refused_over, name) = (told.clone(), over.clone(), e.name.clone());
        let finished = once!(ProfileAddBrowserExtensionCompletedHandler, |r, x| {
            let waiting = told.take();
            over();
            let done = move |r| if let Some(done) = waiting { done(r) };
            let (r, p) = (r.and(x.ok_or(E_FAIL.into())), app().profile(&pid));
            let (Ok(x), Some(p)) = (&r, p) else {
                let code = r.err().map_or(0, |e| e.code().0);
                log(&format!("adding an extension failed: 0x{code:08x}"));
                remove_tree(&dir);
                done(Err(format!("{} couldn't be added. The engine didn't accept it (0x{code:08X}).", e.name)));
                return Ok(());
            };
            let mut n = ExtInfo { id: get_str(|p| unsafe { x.Id(p) }), from_store, ..e };
            n.load_picture();
            let name = n.name.clone();
            let mut old = None;
            {
                let mut exts = p.exts.borrow_mut();
                let pins = exts.iter().filter(|e| e.pinned).count();
                if let Some(o) = exts.iter_mut().find(|o| o.id == n.id) {
                    n.pinned = o.pinned;
                    old = Some(std::mem::replace(o, n).dir);
                } else {
                    n.pinned = pins < 4 && !n.popup.is_empty();
                    exts.push(n);
                }
            }
            p.save_exts();
            old.filter(|o| *o != dir).iter().for_each(|o| remove_tree(o));
            app().refresh();
            crate::pages::show_extensions(&p);
            done(Ok(name));
        });
        if unsafe { p7.AddBrowserExtension(&path, finished) }.is_err() && let Some(done) = refused.take() {
            refused_over();
            done(Err(format!("{name} couldn't be added.")));
        }
    });
}

fn fresh_dir(p: &Profile) -> PathBuf {
    static N: AtomicU32 = AtomicU32::new(0);
    p.dir.join("Extensions").join(format!("{:x}{:x}", (now() * 1000.0) as u64, N.fetch_add(1, Ordering::Relaxed)))
}

/// Adds an extension from a folder, which is copied and never changed.
pub fn install_folder(p: &Profile, from: PathBuf, from_store: bool, done: Done) {
    let (to, pid) = (fresh_dir(p), p.id.clone());
    let dir = to.clone();
    let copy = move || {
        let name = read_manifest(&from)?.name;
        copy_tree(&from, &to, 0).map_err(|_| {
            remove_tree(&to);
            format!("Couldn't copy {name}.")
        })
    };
    background(copy, move |r| finish_install(&pid, dir, from_store, r, done));
}
fn finish_install(pid: &str, dir: PathBuf, from_store: bool, r: Result<(), String>, done: Done) {
    match (r, app().profile(pid)) {
        (Ok(()), Some(p)) => add_to_engine(&p, dir, from_store, done),
        (r, _) => {
            remove_tree(&dir);
            done(Err(r.err().unwrap_or("That profile was removed.".into())));
        }
    }
}

/// Adds an extension from Chrome's package format, after checking who signed it.
pub fn install_crx(p: &Profile, data: Vec<u8>, want: &str, from_store: bool, done: Done) {
    let (to, pid, want) = (fresh_dir(p), p.id.clone(), want.to_string());
    let dir = to.clone();
    let unpack = move || {
        let k = crx::verify(&data, &want)?;
        crx::unzip(&k.zip, &to)?;
        // Chrome also writes the key into the manifest: it keeps the extension's id, and its saved data, the same.
        let file = to.join("manifest.json");
        let mut m = load_json(&file);
        if let Some(o) = m.as_mut().and_then(Value::as_object_mut) {
            o.insert("key".into(), k.key.into());
            o.remove("update_url");
        }
        if m.is_some_and(|m| m.is_object() && save_json(&file, &m)) { Ok(()) } else { Err("The extension's manifest can't be read.".to_string()) }
    };
    background(unpack, move |r| finish_install(&pid, dir, from_store, r, done));
}

fn store_call(response: &str, x: &str) -> String {
    let v = app().engine_version.borrow().split(' ').next().filter(|v| !v.is_empty()).unwrap_or("140.0.0.0").to_string();
    format!("https://clients2.google.com/service/update2/crx?response={response}&os=win&arch=x64&prod=chromiumcrx&prodversion={v}&acceptformat=crx3&x={x}")
}
pub fn install_from_store(p: &Profile, id: &str, done: impl FnOnce(Result<String, String>) + 'static) {
    let (pid, id, url) = (p.id.clone(), id.to_string(), store_call("redirect", &format!("id%3D{id}%26uc")));
    background(move || http_get(&url, 200 << 20), move |body| match (body, app().profile(&pid)) {
        (Some(b), Some(p)) if !b.is_empty() => install_crx(&p, b, &id, true, Box::new(done)),
        _ => done(Err("The Chrome Web Store didn't send this extension. Check the connection and try again.".into())),
    });
}

/// Looks for newer versions of everything that came from the store. `done` gets how many were updated.
pub fn update_all(p: &Profile, done: impl FnOnce(Result<usize, String>) + 'static) {
    let asks: Vec<_> = p.exts.borrow().iter().filter(|e| e.from_store).map(|e| (e.id.clone(), e.version.clone(), store_call("updatecheck", &format!("id%3D{}%26v%3D{}%26uc", e.id, e.version)))).collect();
    let pid = p.id.clone();
    let check = move || {
        let (mut stale, mut failed) = (vec![], false);
        for (id, version, url) in asks {
            let Some(body) = http_get(&url, 1 << 20) else {
                failed = true;
                continue;
            };
            let text = String::from_utf8_lossy(&body).into_owned();
            let tag = text.split("<updatecheck").nth(1).and_then(|t| t.split('>').next()).unwrap_or("");
            if tag.contains("status=\"ok\"") && !tag.contains(&format!("version=\"{version}\"")) {
                stale.push(id);
            }
        }
        (stale, failed)
    };
    background(check, move |(stale, failed)| {
        let Some(p) = app().profile(&pid) else { return };
        if stale.is_empty() {
            return done(if failed { Err("Couldn't reach the Chrome Web Store.".into()) } else { Ok(0) });
        }
        let (left, good, done) = (Rc::new(Cell::new(stale.len())), Rc::new(Cell::new(0)), Rc::new(Cell::new(Some(done))));
        for id in stale {
            let (left, good, done) = (left.clone(), good.clone(), done.clone());
            install_from_store(&p, &id, move |r| {
                good.set(good.get() + r.is_ok() as usize);
                left.set(left.get() - 1);
                if left.get() == 0 {
                    if let Some(f) = done.take() {
                        f(Ok(good.get()));
                    }
                }
            });
        }
    });
}

/// The engine's own list of a profile's extensions.
pub fn engine_list(engine: Option<ICoreWebView2Profile>, f: impl FnOnce(Option<&ICoreWebView2Profile7>, Vec<(String, ICoreWebView2BrowserExtension)>) + 'static) {
    let Some(p7) = engine.and_then(|e| e.cast::<ICoreWebView2Profile7>().ok()) else { return f(None, vec![]) };
    let p = p7.clone();
    let done = once!(ProfileGetBrowserExtensionsCompletedHandler, |_, l| {
        let mut out = vec![];
        if let Some(l) = l {
            let mut n = 0;
            unsafe { l.Count(&mut n)? };
            for i in 0..n {
                let x = unsafe { l.GetValueAtIndex(i)? };
                out.push((get_str(|p| unsafe { x.Id(p) }), x));
            }
        }
        f(Some(&p), out);
    });
    let _ = unsafe { p7.GetBrowserExtensions(done) };
}
fn switch(x: &ICoreWebView2BrowserExtension, on: bool) {
    let _ = unsafe { x.Enable(on, once!(BrowserExtensionEnableCompletedHandler, |_| {})) };
}

pub fn remove(p: &Rc<Profile>, id: &str) {
    let Some(e) = p.ext(id) else { return };
    p.exts.borrow_mut().retain(|e| e.id != id);
    p.save_exts();
    hide_popup();
    with_profile(p, move |engine| {
        engine_list(engine, move |_, l| match l.into_iter().find(|(id, _)| *id == e.id) {
            Some((_, x)) => drop(unsafe { x.Remove(once!(BrowserExtensionRemoveCompletedHandler, |_| { remove_tree(&e.dir) })) }),
            None => remove_tree(&e.dir),
        })
    });
    app().refresh();
}
pub fn enable(p: &Rc<Profile>, id: &str, on: bool) {
    p.change_ext(id, |e| e.enabled = on);
    let id = id.to_string();
    with_profile(p, move |engine| engine_list(engine, move |_, l| l.iter().filter(|(k, _)| *k == id).for_each(|(_, x)| switch(x, on))));
    app().refresh();
}

/// The extension a Chrome Web Store page is about, or "".
pub fn store_id(url: &str) -> String {
    let page = ["https://chromewebstore.google.com/detail/", "https://chrome.google.com/webstore/detail/"].iter().find_map(|s| url.strip_prefix(s));
    let id = page.and_then(|u| u.split(['?', '#']).next()).and_then(|u| u.trim_end_matches('/').rsplit('/').next()).unwrap_or("");
    if id.len() == 32 && id.bytes().all(|b| (b'a'..=b'p').contains(&b)) { id.into() } else { String::new() }
}

// ---------------------------------------------------------------- the engine's side of a profile

type Ask = Box<dyn FnOnce(Option<ICoreWebView2Profile>)>;

/// A hidden web view for what no page should be asked for, or when none is open. It's closed a little later, but not before the engine is done
/// with an extension: its answer would never come.
#[derive(Default)]
pub struct Helper {
    view: RefCell<Option<ICoreWebView2Controller>>,
    coming: Cell<bool>,
    busy: Cell<usize>, // work the engine hasn't finished
    made: Cell<f64>,
    waiting: RefCell<Vec<Ask>>,
}

fn profile_of(web: ICoreWebView2) -> Option<ICoreWebView2Profile> {
    web.cast::<ICoreWebView2_13>().and_then(|w| unsafe { w.Profile() }).ok()
}
fn through(c: &ICoreWebView2Controller) -> Option<ICoreWebView2Profile> {
    unsafe { c.CoreWebView2() }.ok().and_then(profile_of)
}

/// Runs `f` with it, or None if there is none. The engine hands it out only through a web view: any page of that profile
/// will do, and a hidden one is made when there is none. What's asked for in the next few seconds shares it.
pub fn with_profile(p: &Profile, f: impl FnOnce(Option<ICoreWebView2Profile>) + 'static) {
    let open = app().tabs().into_iter().find(|t| t.has_page() && !t.own.get() && t.win().is_some_and(|w| !w.incognito && w.profile.id == p.id));
    if let Some(web) = open.and_then(|t| t.web()) {
        return f(profile_of(web));
    }
    with_hidden_view(p, f);
}
/// Keeps the hidden view open until what comes back is called.
pub fn hold_hidden_view(pid: &str) -> impl Fn() + Clone + 'static + use<> {
    let (pid, still) = (pid.to_string(), Rc::new(Cell::new(true)));
    if let Some(p) = app().profile(&pid) {
        p.helper.busy.set(p.helper.busy.get() + 1);
    }
    let over = move || {
        if let Some(p) = app().profile(&pid).filter(|_| still.take()) {
            p.helper.busy.set(p.helper.busy.get() - 1);
        }
    };
    later(5 * PATIENCE, over.clone()); // not for ever
    over
}
/// For adding an extension: the answer is lost when the view it was asked through closes, as any page can.
pub fn with_hidden_view(p: &Profile, f: impl FnOnce(Option<ICoreWebView2Profile>) + 'static) {
    let h = &p.helper;
    let view = h.view.borrow().clone().filter(|_| now() - h.made.get() < 5.0);
    if let Some(c) = view {
        return f(through(&c));
    }
    h.waiting.borrow_mut().push(Box::new(f));
    if h.coming.replace(true) {
        return;
    }
    let (pid, answered) = (p.id.clone(), Rc::new(Cell::new(false)));
    let came = move |c: Option<ICoreWebView2Controller>| {
        if !answered.replace(true) {
            helper_came(&pid, c);
        } else if let Some(c) = c {
            let _ = unsafe { c.Close() };
        }
    };
    let (late, name) = (came.clone(), p.id.clone());
    later(30_000, move || late(None)); // whoever waits is told either way
    app().with_engine(move || {
        let failed = came.clone();
        let made = once!(CreateCoreWebView2ControllerCompletedHandler, |_, c| {
            came(c);
        });
        if make_view(app().msg.get(), &name, made).is_err() {
            failed(None);
        }
    });
}
/// Many extensions open a welcome page when they're added. The engine would show it in a window of its own, outside Feather
/// and awake for good. Here it becomes a tab that loads when it's picked.
fn catch_pages(pid: &str, c: &ICoreWebView2Controller) {
    let Ok(web) = (unsafe { c.CoreWebView2() }) else { return };
    let pid = pid.to_string();
    on!(web, add_NewWindowRequested, NewWindowRequestedEventHandler, |_, a| {
        let Some(a) = a else { return Ok(()) };
        unsafe { a.SetHandled(true)? };
        let (url, pid) = (get_str(|p| unsafe { a.Uri(p) }), pid.clone());
        let own = url.starts_with("chrome-extension://");
        if !own && !url.starts_with("http") {
            return Ok(());
        }
        post(move || {
            let fits = |w: &Rc<Window>| w.profile.id == pid && !w.incognito && !w.popup;
            let Some(w) = app().front().filter(fits).or_else(|| app().windows().into_iter().find(fits)) else { return };
            if w.tabs.borrow().iter().any(|t| *t.url.borrow() == url) {
                return;
            }
            let host = url_host(&url);
            let title = if own { w.profile.ext(&host).map_or("Extension".into(), |e| e.name) } else { host };
            add_resting(&w, &url, &title);
            app().session_dirty.set(true);
            app().refresh();
        });
    });
}
fn helper_came(pid: &str, c: Option<ICoreWebView2Controller>) {
    let Some(p) = app().profile(pid) else {
        if let Some(c) = c {
            let _ = unsafe { c.Close() };
        }
        return;
    };
    let (h, e) = (&p.helper, c.as_ref().and_then(through));
    if let Some(c) = &c {
        let _ = unsafe { c.SetIsVisible(false) };
        catch_pages(pid, c);
        h.made.set(now());
        close_helper(pid.into(), c.clone(), 20_000);
    } else {
        log("no view for a profile");
    }
    if c.is_some() {
        h.view.replace(c);
    }
    h.coming.set(false);
    for f in h.waiting.take() {
        f(e.clone());
    }
}
fn close_helper(pid: String, c: ICoreWebView2Controller, ms: u64) {
    later(ms, move || {
        if let Some(p) = app().profile(&pid) {
            if p.helper.busy.get() > 0 {
                return close_helper(pid, c, 2000);
            }
            let mut view = p.helper.view.borrow_mut();
            if view.as_ref() == Some(&c) {
                *view = None;
            }
        }
        let _ = unsafe { c.Close() };
    });
}
fn make_view(parent: HWND, profile: &str, done: &ICoreWebView2CreateCoreWebView2ControllerCompletedHandler) -> windows::core::Result<()> {
    let env = app().env().ok_or(E_FAIL)?.cast::<ICoreWebView2Environment10>()?;
    unsafe {
        let o = env.CreateCoreWebView2ControllerOptions()?;
        o.SetProfileName(&HSTRING::from(profile))?;
        o.SetIsInPrivateModeEnabled(false)?;
        env.CreateCoreWebView2ControllerWithOptions(parent, &o, done)
    }
}

fn apply_to(e: &ICoreWebView2Profile) {
    let (theme, tracking) = {
        let s = app().set.borrow();
        (s.theme, s.tracking)
    };
    unsafe {
        let _ = e.SetPreferredColorScheme(match theme {
            1 => COREWEBVIEW2_PREFERRED_COLOR_SCHEME_LIGHT,
            2 => COREWEBVIEW2_PREFERRED_COLOR_SCHEME_DARK,
            _ => COREWEBVIEW2_PREFERRED_COLOR_SCHEME_AUTO,
        });
        if let Ok(p3) = e.cast::<ICoreWebView2Profile3>() {
            let _ = p3.SetPreferredTrackingPreventionLevel(COREWEBVIEW2_TRACKING_PREVENTION_LEVEL(tracking as i32));
        }
    }
}
/// After a change in the settings: every profile with a page open. The rest get it when they start.
pub fn apply_settings() {
    for t in app().tabs() {
        if let Some(e) = t.web_as::<ICoreWebView2_13>().and_then(|w| unsafe { w.Profile() }.ok()) {
            apply_to(&e);
        }
    }
}
/// Once per run: hands over the settings, and puts back any extension the engine has lost. (It remembers them
/// by itself, but drops one whose files changed.)
pub fn sync_profile(p: &Rc<Profile>) {
    if p.synced.replace(true) {
        return;
    }
    let pid = p.id.clone();
    with_profile(p, move |engine| {
        let Some(e) = &engine else { return };
        apply_to(e);
        if let Some(p) = app().profile(&pid) {
            crate::adblock::sync(&p, 40, || {});
        }
        engine_list(engine, move |p7, l| {
            let (Some(p7), Some(p)) = (p7, app().profile(&pid)) else { return };
            let have: HashSet<String> = l.into_iter().map(|x| x.0).collect();
            let exts = p.exts.borrow().clone();
            for e in exts.iter().filter(|e| !have.contains(&e.id)) {
                let on = e.enabled;
                let added = once!(ProfileAddBrowserExtensionCompletedHandler, |_, x| {
                    if let Some(x) = x.filter(|_| !on) {
                        switch(&x, false);
                    }
                });
                let _ = unsafe { p7.AddBrowserExtension(&HSTRING::from(e.dir.as_os_str()), added) };
            }
        });
    });
}

// ---------------------------------------------------------------- the pop-up under a toolbar button

#[derive(Default)]
struct Popup {
    hwnd: Cell<HWND>,
    id: RefCell<String>,
    corner: Cell<POINT>, // its top right corner, on the screen
    dpi: Cell<i32>,
    ctrl: RefCell<Option<ICoreWebView2Controller>>,
}
thread_local!(static POPUP: Popup = Popup::default());

pub const POPUP_CLASS: PCWSTR = w!("FeatherRustPopup");
const SCRIPT: &str = include_str!("../../shared/popup.js");

fn is_popup(h: HWND) -> bool {
    POPUP.with(|p| p.hwnd.get() == h && !h.is_invalid())
}
/// Closes the pop-up. True if there was one.
pub fn hide_popup() -> bool {
    let (h, c) = POPUP.with(|p| (p.hwnd.take(), p.ctrl.take()));
    if h.is_invalid() {
        return false;
    }
    let _ = unsafe { ShowWindow(h, SW_HIDE) };
    post(move || unsafe {
        if let Some(c) = c {
            let _ = c.Close();
        }
        let _ = DestroyWindow(h);
    });
    true
}

fn size_popup(w: i32, h: i32) {
    POPUP.with(|p| {
        let s = |v: i32| (v * p.dpi.get() + 48) / 96;
        let (w, h) = (s(w.clamp(25, 800)) + 2, s(h.clamp(25, 600)) + 2); // Chrome's own limits
        let c = p.corner.get();
        let area = monitor(unsafe { MonitorFromPoint(c, MONITOR_DEFAULTTONEAREST) }).rcWork;
        let h = h.min(area.bottom - c.y - 4);
        unsafe {
            let _ = SetWindowPos(p.hwnd.get(), Some(HWND_TOP), (c.x - w).max(area.left + 4), c.y, w, h, SWP_NOACTIVATE);
            let ctrl = p.ctrl.borrow().clone();
            if let Some(c) = ctrl {
                let _ = c.SetBounds(rect(1, 1, w - 1, h - 1));
            }
        }
    });
}

pub unsafe extern "system" fn popup_proc(h: HWND, m: u32, wp: WPARAM, lp: LPARAM) -> LRESULT {
    match m {
        WM_ACTIVATE => {
            let to = HWND(lp.0 as *mut _);
            if wp.0 & 0xFFFF == WA_INACTIVE as usize && is_popup(h) && (to.is_invalid() || unsafe { GetAncestor(to, GA_ROOTOWNER) } != h) {
                post(move || {
                    if is_popup(h) && unsafe { GetForegroundWindow() } != h {
                        hide_popup();
                    }
                });
            }
            LRESULT(0)
        }
        WM_SETFOCUS => {
            focus_popup();
            LRESULT(0)
        }
        WM_ERASEBKGND => unsafe {
            let mut r = RECT::default();
            let _ = GetClientRect(h, &mut r);
            FillRect(HDC(wp.0 as *mut _), &r, HBRUSH(GetStockObject(GRAY_BRUSH).0));
            LRESULT(1)
        },
        WM_CLOSE => {
            hide_popup();
            LRESULT(0)
        }
        _ => unsafe { DefWindowProcW(h, m, wp, lp) },
    }
}
fn focus_popup() {
    let c = POPUP.with(|p| p.ctrl.borrow().clone());
    if let Some(c) = c {
        let _ = unsafe { c.MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC) };
    }
}

/// Opens an extension's window under its button, at `a` in the window.
pub fn show_popup(w: &Rc<Window>, id: &str, a: RECT) {
    let was = POPUP.with(|p| p.id.borrow().clone());
    if hide_popup() && was == id {
        return;
    }
    let Some(e) = w.profile.ext(id).filter(|e| e.enabled) else { return };
    let base = format!("chrome-extension://{id}/");
    if e.popup.is_empty() {
        if e.options.is_empty() {
            w.toast(&format!("{} works by itself. It has no window to open.", e.name));
        } else {
            tabs::new_tab(w, &format!("{base}{}", e.options), true);
        }
        return;
    }
    if app().env().is_none() {
        return w.toast("Open a web page first.");
    }
    let owner = w.hwnd();
    let made = unsafe { CreateWindowExW(WS_EX_TOOLWINDOW, POPUP_CLASS, None, WS_POPUP | WS_CLIPCHILDREN, 0, 0, 10, 10, Some(owner), None, Some(instance()), None) };
    let Ok(h) = made else { return };
    POPUP.with(|p| {
        p.id.replace(id.into());
        p.dpi.set(w.dpi.get());
        p.corner.set(w.to_screen(a.right, a.bottom + w.s(4)));
        p.hwnd.set(h);
    });
    size_popup(320, 200);
    let _ = unsafe { ShowWindow(h, SW_SHOW) };
    let page = w.active().map(|t| t.url()).unwrap_or_default();
    let script = SCRIPT.replace("__PAGE__", &json!(page).to_string()).replace("__OPTIONS__", &json!(e.options).to_string());
    let url = format!("{base}{}", e.popup);
    let ready = once!(CreateCoreWebView2ControllerCompletedHandler, |_, c| {
        match c {
            Some(c) if is_popup(h) => fill_popup(h, owner, c, base, url, script)?,
            Some(c) => unsafe { c.Close()? },
            None => drop(hide_popup()),
        }
    });
    let _ = make_view(h, &w.profile.id, ready);
}

fn fill_popup(h: HWND, owner: HWND, c: ICoreWebView2Controller, base: String, url: String, script: String) -> windows::core::Result<()> {
    let web = unsafe { c.CoreWebView2()? };
    POPUP.with(|p| p.ctrl.replace(Some(c.clone())));
    let mut r = RECT::default();
    unsafe {
        let _ = GetClientRect(h, &mut r);
        c.SetBounds(rect(1, 1, r.right - 1, r.bottom - 1))?;
    }
    let close = move || {
        if is_popup(h) {
            hide_popup();
        }
    };
    let open = move |url: String| {
        post(move || {
            close();
            if let Some(w) = app().window(owner).filter(|_| url_scheme(&url) != "feather") {
                tabs::new_tab_from(&w, &url, true);
            }
        })
    };
    on!(web, add_WebMessageReceived, WebMessageReceivedEventHandler, |_, a| {
        let text = a.map(|a| get_str(|p| unsafe { a.WebMessageAsJson(p) })).unwrap_or_default();
        let j: Value = serde_json::from_str(&text).unwrap_or_default();
        if let ([w, h2], true) = (j.list("popupSize"), is_popup(h)) {
            size_popup(w.as_i64().unwrap_or(0) as i32, h2.as_i64().unwrap_or(0) as i32);
        }
    });
    on!(web, add_NewWindowRequested, NewWindowRequestedEventHandler, |_, a| {
        if let Some(a) = a {
            unsafe { a.SetHandled(true)? };
            open(get_str(|p| unsafe { a.Uri(p) }));
        }
    });
    on!(web, add_WindowCloseRequested, WindowCloseRequestedEventHandler, |_, _| { post(close) });
    // The pop-up stays inside its own extension.
    on!(web, add_NavigationStarting, NavigationStartingEventHandler, |_, a| {
        let Some(a) = a else { return Ok(()) };
        let to = get_str(|p| unsafe { a.Uri(p) });
        if !to.starts_with(&base) {
            unsafe { a.SetCancel(true)? };
            if to.starts_with("http") {
                open(to);
            }
        }
    });
    on!(c, add_AcceleratorKeyPressed, AcceleratorKeyPressedEventHandler, |_, a| {
        let Some(a) = a else { return Ok(()) };
        let (mut kind, mut vk) = (COREWEBVIEW2_KEY_EVENT_KIND::default(), 0);
        unsafe {
            a.KeyEventKind(&mut kind)?;
            a.VirtualKey(&mut vk)?;
            if vk == VK_ESCAPE.0 as u32 && kind == COREWEBVIEW2_KEY_EVENT_KIND_KEY_DOWN {
                a.SetHandled(true)?;
                post(close);
            }
        }
    });
    let w2 = web.clone();
    let ready = once!(AddScriptToExecuteOnDocumentCreatedCompletedHandler, |_, _| {
        if is_popup(h) {
            unsafe { w2.Navigate(&HSTRING::from(&url))? };
            focus_popup();
        }
    });
    unsafe { web.AddScriptToExecuteOnDocumentCreated(&HSTRING::from(script), ready) }
}
/// The name in a manifest, also when the extension can't be used here.
pub fn name_in(dir: &Path) -> Option<String> {
    let m = load_json(&dir.join("manifest.json"))?;
    Some(translate(dir, &m.str("default_locale"), m["name"].as_str()?).trim().to_string())
}
