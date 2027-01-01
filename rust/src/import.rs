//! Brings bookmarks, history, settings, open tabs and extensions over from Google Chrome. Only reads Chrome's files, never changes them.
use std::collections::{BTreeMap, HashMap};
use std::ffi::{CStr, CString, c_char, c_int, c_void};
use std::path::{Path, PathBuf};
use std::ptr::null_mut;
use std::rc::Rc;
use std::sync::atomic::{AtomicU32, Ordering};

use serde_json::{Value, json};
use webview2_com::Microsoft::Web::WebView2::Win32::*;
use windows::Win32::System::LibraryLoader::{GetProcAddress, LOAD_LIBRARY_SEARCH_SYSTEM32, LoadLibraryExW};
use windows::core::{HSTRING, Interface, s, w};

use crate::app::*;
use crate::tabs::NavEntry;
use crate::util::*;
use crate::window::Window;
use crate::{extensions, once, pages};

/// Where Chrome keeps everything.
fn chrome_dir() -> PathBuf {
    app().chrome_dir.clone().unwrap_or_else(|| local_app_data().join("Google\\Chrome\\User Data"))
}
fn plain_name(s: &str) -> bool {
    !s.is_empty() && !s.contains(['\\', '/', ':']) && !s.contains("..")
}

struct Found {
    id: String,
    dir: PathBuf,
    name: String,
    version: String,
    problem: String,
    enabled: bool,
}
fn found(id: &str, dir: PathBuf, state: &Value) -> Option<Found> {
    let why = &state["disable_reasons"];
    let enabled = match why.as_array() {
        Some(l) => l.is_empty(),
        None => why.as_i64().unwrap_or(0) == 0 && state.int("state", 1) != 0,
    };
    let (name, version, problem) = match extensions::read_manifest(&dir) {
        Ok(e) => (e.name, e.version, String::new()),
        Err(why) => (extensions::name_in(&dir)?, String::new(), why),
    };
    Some(Found { id: id.into(), dir, name, version, problem, enabled })
}
/// "1.10.0_0" is newer than "1.9.0_0".
fn version_key(s: &str) -> Vec<u64> {
    s.split(['.', '_']).map(|n| n.parse().unwrap_or(0)).collect()
}

fn find_extensions(profile: &Path) -> Vec<Found> {
    let load = |f: &str| load_json(&profile.join(f)).unwrap_or_default();
    let files = [load("Secure Preferences"), load("Preferences")];
    let settings = |j: &Value| j["extensions"]["settings"].clone();
    let lists = files.each_ref().map(settings);
    let root = profile.join("Extensions");
    let mut r = vec![];
    for id in list_dir(&root, true).into_iter().filter(|d| d.len() == 32) {
        let state = lists.iter().map(|l| &l[&id]).find(|s| s.is_object()).unwrap_or(&Value::Null);
        if [5, 10].contains(&state.int("location", 1)) {
            continue; // parts of Chrome itself
        }
        let newest = list_dir(&root.join(&id), true).into_iter().max_by_key(|v| version_key(v));
        r.extend(newest.and_then(|v| found(&id, root.join(&id).join(v), state)));
    }
    // Ones loaded by hand from a folder ("Load unpacked").
    for (id, state) in lists.iter().filter_map(Value::as_object).flatten() {
        let dir = state.str("path");
        if state.int("location", 0) == 4 && dir.get(1..2) == Some(":") && !r.iter().any(|f: &Found| f.id == *id) {
            r.extend(found(id, dir.into(), state));
        }
    }
    r.sort_by_key(|f| f.name.to_lowercase());
    r
}

// ---------------------------------------------------------------- settings

/// What of Chrome's settings has a counterpart here: `set` for Feather's own, the rest for the engine, and `say` for
/// the person.
#[derive(Default)]
struct Settings {
    set: serde_json::Map<String, Value>,
    say: Vec<String>,
    downloads: String,
    zooms: Vec<(String, f64)>,
    permissions: Vec<(i32, String, bool)>,
}

fn count(n: usize, what: &str) -> String {
    format!("{n} {what}{}", if n == 1 { "" } else { "s" })
}
fn search_url(u: &str) -> Option<String> {
    let u = u.replace("{google:baseURL}", "https://www.google.com/").replace("{searchTerms}", "%s");
    let mut out = String::new();
    let mut rest = &u[..];
    while let Some(i) = rest.find('{') {
        // Chrome's own extras, such as {google:RLZ}
        out += &rest[..i];
        rest = &rest[i + rest[i..].find('}')? + 1..];
    }
    out += rest;
    if out.starts_with("https://www.google.com/search?") {
        return Some("https://www.google.com/search?q=%s".into());
    }
    (out.starts_with("http") && out.contains("%s")).then_some(out)
}
/// "https://meet.example.com:443,*" gives "https://meet.example.com"; None for a pattern that covers more than one site.
fn site_of(pattern: &str) -> Option<String> {
    let s = pattern.split(',').next()?;
    let port = if s.starts_with("https:") { ":443" } else { ":80" };
    (s.starts_with("http") && !s.contains('*')).then(|| s.strip_suffix(port).unwrap_or(s).into())
}

fn find_settings(profile: &Path) -> Settings {
    let load = |f: &str| load_json(&profile.join(f)).unwrap_or_default();
    // Chrome keeps some settings in one file and some in the other.
    let files = [load("Secure Preferences"), load("Preferences")];
    let at = |path: &str| files.iter().filter_map(|f| f.pointer(path)).find(|v| !v.is_null()).cloned().unwrap_or_default();
    let mut r = Settings::default();
    if let Some(start) = at("/session/restore_on_startup").as_i64() {
        let pages = if start == 4 { at("/session/startup_urls") } else { json!([]) };
        let pages: Vec<Value> = pages.as_array().into_iter().flatten().filter(|u| u.as_str().is_some_and(|u| u.starts_with("http"))).cloned().collect();
        r.say.push(match (start, pages.len()) {
            (1, _) => "last time’s tabs at the start".into(),
            (_, 0) => "a new tab at the start".into(),
            (_, n) => format!("{} opened at the start", count(n, "page")),
        });
        r.set.insert("reopen".into(), (start == 1).into());
        r.set.insert("startPages".into(), pages.into());
    }
    let home = at("/homepage");
    if at("/homepage_is_newtabpage") == false && home.as_str().is_some_and(|h| h.starts_with("http")) {
        r.set.insert("home".into(), home);
        r.say.push("home page".into());
    }
    let flags = [("/browser/show_home_button", "homeButton"), ("/bookmark_bar/show_on_all_tabs", "bookmarksBar"), ("/search/suggest_enabled", "suggest"), ("/credentials_enable_service", "passwords")];
    for (from, to) in flags {
        let v = at(from);
        if v.is_boolean() {
            r.set.insert(to.into(), v);
        }
    }
    let engine = at("/default_search_provider_data/template_url_data");
    if let Some(u) = search_url(&engine.str("url")) {
        let name = engine["short_name"].as_str().unwrap_or("your engine");
        r.say.push(format!("search with {name}"));
        r.set.insert("search".into(), u.into());
        r.set.insert("searchName".into(), name.into());
    }
    if let Some(t) = at("/browser/theme/color_scheme2").as_i64().or(at("/browser/theme/color_scheme").as_i64()).filter(|t| (0..=2).contains(t)) {
        r.set.insert("theme".into(), t.into());
        r.say.push(["theme like Windows", "light theme", "dark theme"][t as usize].into());
    }
    let awake: Vec<Value> = at("/performance_tuning/tab_discarding/exceptions_with_time")
        .as_object()
        .into_iter()
        .flatten()
        .map(|(k, _)| k.replace("[*.]", ""))
        .map(|k| if k.contains("://") { url_host(&k) } else { k.split(['/', ':', '*']).next().unwrap_or_default().to_string() })
        .filter(|h| !h.is_empty())
        .map(Value::from)
        .collect();
    if !awake.is_empty() {
        r.set.insert("neverSleep".into(), awake.into());
        r.say.push("sites that stay awake".into());
    }
    r.downloads = at("/download/default_directory").as_str().filter(|d| Path::new(d).is_dir()).unwrap_or_default().into();
    if !r.downloads.is_empty() {
        r.say.push("download folder".into());
    }
    for (host, v) in at("/partition/per_host_zoom_levels").as_object().into_iter().flatten().filter_map(|(_, p)| p.as_object()).flatten() {
        let z = 1.2f64.powf(v.as_f64().or(v["zoom_level"].as_f64()).unwrap_or(0.0));
        if !host.is_empty() && (0.25..=5.0).contains(&z) && (z - 1.0).abs() > 0.005 {
            r.zooms.push((host.to_lowercase(), (z * 100.0).round() / 100.0));
        }
    }
    if !r.zooms.is_empty() {
        r.say.push(format!("zoom on {}", count(r.zooms.len(), "site")));
    }
    let kinds = [
        ("notifications", COREWEBVIEW2_PERMISSION_KIND_NOTIFICATIONS),
        ("geolocation", COREWEBVIEW2_PERMISSION_KIND_GEOLOCATION),
        ("media_stream_camera", COREWEBVIEW2_PERMISSION_KIND_CAMERA),
        ("media_stream_mic", COREWEBVIEW2_PERMISSION_KIND_MICROPHONE),
        ("clipboard", COREWEBVIEW2_PERMISSION_KIND_CLIPBOARD_READ),
        ("automatic_downloads", COREWEBVIEW2_PERMISSION_KIND_MULTIPLE_AUTOMATIC_DOWNLOADS),
        ("local_fonts", COREWEBVIEW2_PERMISSION_KIND_LOCAL_FONTS),
        ("midi_sysex", COREWEBVIEW2_PERMISSION_KIND_MIDI_SYSTEM_EXCLUSIVE_MESSAGES),
        ("window_placement", COREWEBVIEW2_PERMISSION_KIND_WINDOW_MANAGEMENT),
    ];
    for (name, kind) in kinds {
        for (pattern, v) in at(&format!("/profile/content_settings/exceptions/{name}")).as_object().into_iter().flatten() {
            let allow = v.int("setting", 0);
            if let Some(site) = site_of(pattern).filter(|_| allow == 1 || allow == 2) {
                r.permissions.push((kind.0, site, allow == 1));
            }
        }
    }
    if !r.permissions.is_empty() {
        r.say.push(count(r.permissions.len(), "site permission"));
    }
    r
}

fn apply_settings(p: &Rc<Profile>, mut f: Settings) {
    if let Some(l) = f.set.get_mut("neverSleep").and_then(Value::as_array_mut) {
        // Added to the ones already here.
        for h in app().set.borrow().never_sleep.iter().filter(|h| !l.iter().any(|x| x == *h)).cloned().collect::<Vec<_>>() {
            l.push(h.into());
        }
    }
    pages::change_settings(Value::Object(f.set));
    if let Some(o) = p.zooms.borrow_mut().as_object_mut() {
        for (host, z) in f.zooms {
            o.entry(host).or_insert(z.into());
        }
    }
    p.save_zooms();
    extensions::with_profile(p, move |e| {
        let Some(e) = e else { return };
        unsafe {
            if !f.downloads.is_empty() {
                let _ = e.SetDefaultDownloadFolderPath(&HSTRING::from(f.downloads));
            }
            let Ok(p4) = e.cast::<ICoreWebView2Profile4>() else { return };
            for (kind, site, allow) in f.permissions {
                let state = if allow { COREWEBVIEW2_PERMISSION_STATE_ALLOW } else { COREWEBVIEW2_PERMISSION_STATE_DENY };
                let _ = p4.SetPermissionState(COREWEBVIEW2_PERMISSION_KIND(kind), &HSTRING::from(site), state, once!(SetPermissionStateCompletedHandler, |_| {}));
            }
        }
    });
}

// ---------------------------------------------------------------- open tabs

#[derive(Default)]
struct OpenTab {
    pages: BTreeMap<i32, NavEntry>,
    at: i32,
    window: i32,
    order: i32,
}

/// Chrome writes its open tabs as a list of changes: a size, a kind and its data. Playing them back gives the tabs.
fn parse_tabs(d: &[u8]) -> Option<Vec<NavEntry>> {
    let num = |b: &[u8], at: usize| -> Option<i32> { Some(i32::from_le_bytes(b.get(at..at.checked_add(4)?)?.try_into().ok()?)) };
    if !d.starts_with(b"SNSS") || ![1, 3].contains(&num(d, 4)?) {
        return None; // the other versions are encrypted
    }
    let page = |b: &[u8]| -> Option<(i32, i32, NavEntry)> {
        let len = usize::try_from(num(b, 12)?).ok()?;
        let url = String::from_utf8_lossy(b.get(16..16usize.checked_add(len)?)?).into_owned();
        let q = 16 + len.next_multiple_of(4);
        let chars = usize::try_from(num(b, q).unwrap_or(0)).unwrap_or(0);
        let title = b.get(q + 4..(q + 4).checked_add(chars.checked_mul(2)?)?).unwrap_or(&[]);
        let title: Vec<u16> = title.chunks_exact(2).map(|c| u16::from_le_bytes([c[0], c[1]])).collect();
        Some((num(b, 4)?, num(b, 8)?, NavEntry { url, title: String::from_utf16_lossy(&title) }))
    };
    let (mut tabs, mut gone, mut i) = (BTreeMap::<i32, OpenTab>::new(), vec![], 8);
    while let Some(head) = d.get(i..i + 3) {
        let n = u16::from_le_bytes([head[0], head[1]]) as usize;
        let Some(b) = d.get(i + 3..i + 2 + n).filter(|_| n > 0) else { break };
        i += 2 + n;
        let (Some(x), Some(y)) = (num(b, 0), num(b, 4)) else { continue };
        match head[2] {
            0 => tabs.entry(y).or_default().window = x, // which window a tab is in
            2 => tabs.entry(x).or_default().order = y,  // and where
            6 => {
                if let Some((tab, index, e)) = page(b) {
                    tabs.entry(tab).or_default().pages.insert(index, e);
                }
            }
            7 => tabs.entry(x).or_default().at = y, // which of its pages is showing
            16 => drop(tabs.remove(&x)),
            17 => gone.push(x),
            _ => {}
        }
    }
    let mut l: Vec<OpenTab> = tabs.into_values().filter(|t| !gone.contains(&t.window)).collect();
    l.sort_by_key(|t| (t.window, t.order));
    let showing = l.into_iter().filter_map(|mut t| t.pages.remove(&t.at).or_else(|| t.pages.pop_last().map(|p| p.1)));
    Some(showing.filter(|e| e.url.starts_with("http")).take(200).collect())
}
/// None while Chrome runs: it lets nobody else read the file then, and the older ones aren't what's open now.
fn read_tabs(profile: &Path) -> Option<Vec<NavEntry>> {
    let dir = profile.join("Sessions");
    let mut files: Vec<_> = list_dir(&dir, false).into_iter().filter(|f| f.starts_with("Session_")).collect();
    files.sort(); // the name holds the time
    for f in files.iter().rev() {
        let l = parse_tabs(&std::fs::read(dir.join(f)).ok()?).unwrap_or_default();
        if !l.is_empty() {
            return Some(l);
        }
    }
    Some(vec![])
}

/// What an extension has saved, such as its options. The engine keeps it in the same way under the same id, so it can be
/// put in place before the extension is added. What's already here is never touched.
fn copy_extension_data(profile: &Path, engine: &Path, id: &str) {
    for kind in ["Local Extension Settings", "Sync Extension Settings"] {
        let (from, to) = (profile.join(kind).join(id), engine.join(kind).join(id));
        if !from.is_dir() || to.exists() || std::fs::create_dir_all(&to).is_err() {
            continue;
        }
        if !list_dir(&from, false).iter().filter(|f| *f != "LOCK").all(|f| std::fs::copy(from.join(f), to.join(f)).is_ok()) {
            remove_tree(&to);
        }
    }
}

// ---------------------------------------------------------------- what's there

fn count_links(n: &Value) -> usize {
    (n["type"] == "url") as usize + n.list("children").iter().map(count_links).sum::<usize>()
}

/// What there is to bring over, for the import page.
pub fn scan(root: &Path) -> Value {
    let state = load_json(&root.join("Local State")).unwrap_or_default();
    let mut out = vec![];
    for d in list_dir(root, true) {
        let dir = root.join(&d);
        if (d != "Default" && !d.starts_with("Profile ")) || !dir.join("Preferences").exists() {
            continue;
        }
        let marks = load_json(&dir.join("Bookmarks")).unwrap_or_default();
        let links: usize = marks["roots"].as_object().into_iter().flatten().map(|(_, v)| count_links(v)).sum();
        let exts: Vec<Value> = find_extensions(&dir).into_iter().map(|f| json!({"id": f.id, "name": f.name, "version": f.version, "problem": f.problem, "enabled": f.enabled})).collect();
        let name = state["profile"]["info_cache"][&d]["name"].as_str().unwrap_or(&d);
        out.push(json!({"dir": d, "name": name, "bookmarks": links, "history": dir.join("History").exists(), "settings": find_settings(&dir).say, "tabs": read_tabs(&dir).map_or(-1, |l| l.len() as i64), "extensions": exts}));
    }
    Value::Array(out)
}
pub fn scan_later(then: impl FnOnce(Value) + 'static) {
    let root = chrome_dir();
    background(move || scan(&root), then);
}

// ---------------------------------------------------------------- history, through the SQLite that comes with Windows

struct Row {
    url: String,
    title: String,
    last: f64,
    visits: i64,
    typed: i64,
}

fn read_history(file: &Path) -> Option<Vec<Row>> {
    let mut l = vec![];
    const SQL: &CStr = c"SELECT url,title,last_visit_time,visit_count,typed_count FROM urls WHERE hidden=0 ORDER BY last_visit_time DESC LIMIT 20000";
    query(file, SQL, |c| {
        let r = Row { url: c.text(0), title: c.text(1), last: c.number(2) as f64 / 1e6 - 11_644_473_600.0, visits: c.number(3), typed: c.number(4) };
        if r.url.starts_with("http") {
            l.push(r);
        }
    })?;
    Some(l)
}

/// The websites' icons, by host: for each the one whose size is nearest to the 32 dots that Feather draws from.
fn read_icons(file: &Path, profile_dir: &Path) {
    let (mut best, mut have) = (HashMap::<String, (i64, Vec<u8>)>::new(), HashMap::<String, bool>::new());
    const SQL: &CStr = c"SELECT m.page_url,b.width,b.image_data FROM icon_mapping m JOIN favicon_bitmaps b ON b.icon_id=m.icon_id WHERE b.width>=16 ORDER BY m.id DESC LIMIT 60000";
    query(file, SQL, |c| {
        let url = c.text(0);
        let host = url_host(&url);
        if !url.starts_with("http") || host.is_empty() {
            return;
        }
        // Feather may have seen it since.
        if *have.entry(host.clone()).or_insert_with(|| icon_file(profile_dir, &host).exists()) {
            return;
        }
        let off = (c.number(1) - 32).abs();
        if best.get(&host).map_or(best.len() >= 4000, |b| b.0 <= off) {
            return;
        }
        let png = c.bytes(2);
        if png.starts_with(b"\x89PNG") {
            best.insert(host, (off, png));
        }
    });
    if !best.is_empty() {
        let _ = std::fs::create_dir_all(profile_dir.join("Icons"));
    }
    for (host, (_, png)) in best {
        write_all(&icon_file(profile_dir, &host), &png);
    }
}

type Text = unsafe extern "system" fn(*mut c_void, c_int) -> *const c_char; // also blob
type Int = unsafe extern "system" fn(*mut c_void, c_int) -> i64;
type Bytes = unsafe extern "system" fn(*mut c_void, c_int) -> c_int;
/// One row of an answer.
struct Cells {
    st: *mut c_void,
    text: Text,
    blob: Text,
    size: Bytes,
    int: Int,
}
impl Cells {
    fn text(&self, i: c_int) -> String {
        // SQLite ends its text with a zero and keeps it until the next step.
        unsafe {
            let p = (self.text)(self.st, i);
            if p.is_null() { String::new() } else { CStr::from_ptr(p).to_string_lossy().into_owned() }
        }
    }
    fn number(&self, i: c_int) -> i64 {
        unsafe { (self.int)(self.st, i) }
    }
    fn bytes(&self, i: c_int) -> Vec<u8> {
        unsafe {
            let (p, n) = ((self.blob)(self.st, i), (self.size)(self.st, i));
            if p.is_null() || n <= 0 { vec![] } else { std::slice::from_raw_parts(p.cast::<u8>(), n as usize).to_vec() }
        }
    }
}

fn query(file: &Path, sql: &CStr, row: impl FnMut(&Cells)) -> Option<()> {
    static N: AtomicU32 = AtomicU32::new(0);
    // Chrome keeps the file locked while it runs, so read a copy.
    let copy = std::env::temp_dir().join(format!("feather-{}-{}-{}.db", std::process::id(), (now() * 1000.0) as u64, N.fetch_add(1, Ordering::Relaxed)));
    std::fs::copy(file, &copy).ok()?;
    let r = unsafe { query_copy(&copy, sql, row) };
    let _ = std::fs::remove_file(&copy);
    let _ = std::fs::remove_file(format!("{}-journal", copy.display()));
    r
}
unsafe fn query_copy(file: &Path, sql: &CStr, mut row: impl FnMut(&Cells)) -> Option<()> {
    type Open = unsafe extern "system" fn(*const c_char, *mut *mut c_void, c_int, *const c_char) -> c_int;
    type Prepare = unsafe extern "system" fn(*mut c_void, *const c_char, c_int, *mut *mut c_void, *mut *const c_char) -> c_int;
    type Step = unsafe extern "system" fn(*mut c_void) -> c_int; // also finalize and close
    unsafe {
        let m = LoadLibraryExW(w!("winsqlite3.dll"), None, LOAD_LIBRARY_SEARCH_SYSTEM32).ok()?;
        // Each name is SQLite's own, and the types above are the ones its documentation gives.
        macro_rules! get {
            ($name:literal, $t:ty) => {
                std::mem::transmute::<unsafe extern "system" fn() -> isize, $t>(GetProcAddress(m, s!($name))?)
            };
        }
        let (open, prepare) = (get!("sqlite3_open_v2", Open), get!("sqlite3_prepare_v2", Prepare));
        let (step, finalize, close) = (get!("sqlite3_step", Step), get!("sqlite3_finalize", Step), get!("sqlite3_close", Step));
        let (text, blob) = (get!("sqlite3_column_text", Text), get!("sqlite3_column_blob", Text));
        let (size, int) = (get!("sqlite3_column_bytes", Bytes), get!("sqlite3_column_int64", Int));
        let (mut db, mut st) = (null_mut(), null_mut());
        let path = CString::new(path_str(file)).ok()?;
        // 2 = read and write: it may need to finish Chrome's last change in the copy.
        let ok = open(path.as_ptr(), &mut db, 2, null_mut()) == 0 && prepare(db, sql.as_ptr(), -1, &mut st, null_mut()) == 0;
        if ok {
            let c = Cells { st, text, blob, size, int };
            while step(st) == 100 {
                row(&c);
            }
        }
        finalize(st);
        close(db);
        ok.then_some(())
    }
}

/// Hears which extension is next, and how many come after it.
type Step = Box<dyn Fn(&str, usize)>;

/// Brings over what was ticked on the import page. `done` gets what came of it.
/// `step` hears about each extension before it's added.
pub fn run(p: &Rc<Profile>, what: &Value, step: impl Fn(&str, usize, usize) + 'static, done: impl FnOnce(Value) + 'static) {
    let dir = what.str("dir");
    if !plain_name(&dir) {
        return done(json!({}));
    }
    let dir = chrome_dir().join(dir);
    let want: Vec<String> = what.list("extensions").iter().filter_map(|v| v.as_str().map(String::from)).collect();
    let (want_marks, want_history, pid) = (what.truth("bookmarks", false), what.truth("history", false), p.id.clone());
    let (want_settings, want_tabs) = (what.truth("settings", false), what.truth("tabs", false));
    let home = p.dir.clone();
    let had: Vec<String> = p.exts.borrow().iter().map(|e| e.id.clone()).collect();
    extensions::with_profile(p, move |e| {
        // Where the engine keeps what this profile's extensions save.
        let engine = e.map(|e| get_str(|p| unsafe { e.ProfilePath(p) })).unwrap_or_default();
        let read = move || {
            let marks = if want_marks { load_json(&dir.join("Bookmarks")) } else { None };
            let rows = if want_history { read_history(&dir.join("History")) } else { None };
            if want_marks || want_history || want_tabs {
                read_icons(&dir.join("Favicons"), &home);
            }
            let exts: Vec<Found> = if want.is_empty() { vec![] } else { find_extensions(&dir).into_iter().filter(|f| want.contains(&f.id)).collect() };
            for f in exts.iter().filter(|f| !engine.is_empty() && !had.contains(&f.id)) {
                copy_extension_data(&dir, Path::new(&engine), &f.id);
            }
            (marks, rows, exts, if want_settings { find_settings(&dir) } else { Settings::default() }, if want_tabs { read_tabs(&dir).unwrap_or_default() } else { vec![] })
        };
        background(read, move |(marks, rows, exts, settings, tabs)| {
            let Some(p) = app().profile(&pid) else { return };
            p.retry_icons(); // they may be there now
            let mut result = json!({});
            if want_marks {
                result["bookmarks"] = marks.map_or(-1, |m| p.bookmarks.borrow_mut().import_chrome(&m, "From Chrome") as i64).into();
            }
            if want_history {
                result["history"] = rows.map_or(-1, |rows| {
                    let mut h = p.history.borrow_mut();
                    let mut n = 0;
                    for r in rows {
                        if h.get(&r.url).is_none_or(|v| v.last < r.last) {
                            h.add_quiet(&r.url, &r.title, r.last, r.visits.max(1), r.typed);
                            n += 1;
                        }
                    }
                    h.compact();
                    n
                }).into();
            }
            if want_settings {
                result["settings"] = settings.say.clone().into();
                apply_settings(&p, settings);
            }
            if want_tabs {
                let fits = |w: &Rc<Window>| w.profile.id == p.id && !w.incognito && !w.popup;
                let mut n = 0;
                if let Some(w) = app().front().filter(fits).or_else(|| app().windows().into_iter().find(fits)) {
                    let open: Vec<String> = w.tabs.borrow().iter().map(|t| t.url()).collect();
                    for t in tabs.iter().filter(|t| !open.contains(&t.url)) {
                        add_resting(&w, &t.url, &t.title);
                        n += 1;
                    }
                }
                app().session_dirty.set(true);
                result["tabs"] = n.into();
            }
            result["extensions"] = json!([]);
            app().refresh();
            let of = exts.len();
            next_extension(pid, exts.into_iter(), result, Box::new(move |name, left| step(name, of - left, of)), Box::new(done));
        });
    });
}
/// One extension after another, so a big one doesn't hold up the rest of the browser.
fn next_extension(pid: String, mut left: std::vec::IntoIter<Found>, mut result: Value, step: Step, done: Box<dyn FnOnce(Value)>) {
    let (Some(f), Some(p)) = (left.next(), app().profile(&pid)) else { return done(result) };
    step(&f.name, left.len());
    extensions::install_folder(&p, f.dir, true, Box::new(move |r| {
        if let Some(p) = app().profile(&pid).filter(|_| r.is_ok() && !f.enabled) {
            extensions::enable(&p, &f.id, false);
        }
        if let Some(l) = result["extensions"].as_array_mut() {
            l.push(json!({"name": f.name, "error": r.err().unwrap_or_default()}));
        }
        next_extension(pid, left, result, step, done);
    }));
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn newest_version_wins() {
        let v = ["1.9.0_0", "1.10.0_0", "1.2.30_1"];
        assert_eq!(v.into_iter().max_by_key(|v| version_key(v)), Some("1.10.0_0"));
    }
    #[test]
    fn search_engines_lose_chromes_extras() {
        assert_eq!(search_url("{google:baseURL}search?q={searchTerms}&{google:RLZ}ie={inputEncoding}").as_deref(), Some("https://www.google.com/search?q=%s"));
        assert_eq!(search_url("https://x.com/?a={x}&q={searchTerms}").as_deref(), Some("https://x.com/?a=&q=%s"));
        assert_eq!(search_url("https://x.com/"), None);
    }
    #[test]
    fn only_single_sites_keep_permissions() {
        assert_eq!(site_of("https://a.com:443,*").as_deref(), Some("https://a.com"));
        assert_eq!(site_of("http://localhost:8123,*").as_deref(), Some("http://localhost:8123"));
        assert_eq!(site_of("https://[*.]a.com,*"), None);
    }
    #[test]
    fn a_cut_off_tab_file_does_no_harm() {
        let mut d = b"SNSS\x03\0\0\0".to_vec();
        for i in 0..40u8 {
            assert!(parse_tabs(&d).is_some());
            d.extend([30, 0, 6, 255, 255, 255, 255, i]);
        }
        assert!(parse_tabs(b"SNS").is_none());
    }
    #[test]
    fn folder_names_stay_inside_chrome() {
        assert!(plain_name("Profile 1"));
        assert!(!plain_name("..\\x") && !plain_name("C:") && !plain_name(""));
    }
}
