//! Brings bookmarks, history and extensions over from Google Chrome. Only reads Chrome's files, never changes them.
use std::ffi::{CStr, CString, c_char, c_int, c_void};
use std::path::{Path, PathBuf};
use std::ptr::null_mut;

use serde_json::{Value, json};
use windows::Win32::System::LibraryLoader::{GetProcAddress, LOAD_LIBRARY_SEARCH_SYSTEM32, LoadLibraryExW};
use windows::core::{s, w};

use crate::app::*;
use crate::extensions;
use crate::util::*;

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
        out.push(json!({"dir": d, "name": name, "bookmarks": links, "history": dir.join("History").exists(), "extensions": exts}));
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
    // Chrome keeps the file locked while it runs, so read a copy.
    let copy = std::env::temp_dir().join(format!("feather-{}-{}.db", std::process::id(), (now() * 1000.0) as u64));
    std::fs::copy(file, &copy).ok()?;
    let rows = unsafe { read_rows(&copy) };
    let _ = std::fs::remove_file(&copy);
    let _ = std::fs::remove_file(format!("{}-journal", copy.display()));
    rows
}

unsafe fn read_rows(file: &Path) -> Option<Vec<Row>> {
    type Open = unsafe extern "system" fn(*const c_char, *mut *mut c_void, c_int, *const c_char) -> c_int;
    type Prepare = unsafe extern "system" fn(*mut c_void, *const c_char, c_int, *mut *mut c_void, *mut *const c_char) -> c_int;
    type Step = unsafe extern "system" fn(*mut c_void) -> c_int; // also finalize and close
    type Text = unsafe extern "system" fn(*mut c_void, c_int) -> *const c_char;
    type Int = unsafe extern "system" fn(*mut c_void, c_int) -> i64;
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
        let (text, int) = (get!("sqlite3_column_text", Text), get!("sqlite3_column_int64", Int));
        let (mut db, mut st, mut rows) = (null_mut(), null_mut(), None);
        let path = CString::new(path_str(file)).ok()?;
        const SQL: &CStr = c"SELECT url,title,last_visit_time,visit_count,typed_count FROM urls WHERE hidden=0 ORDER BY last_visit_time DESC LIMIT 20000";
        // 2 = read and write: it may need to finish Chrome's last change in the copy.
        if open(path.as_ptr(), &mut db, 2, null_mut()) == 0 && prepare(db, SQL.as_ptr(), -1, &mut st, null_mut()) == 0 {
            let get_text = |i| {
                let p = text(st, i);
                if p.is_null() { String::new() } else { CStr::from_ptr(p).to_string_lossy().into_owned() }
            };
            let mut l = vec![];
            while step(st) == 100 {
                let r = Row { url: get_text(0), title: get_text(1), last: int(st, 2) as f64 / 1e6 - 11_644_473_600.0, visits: int(st, 3), typed: int(st, 4) };
                if r.url.starts_with("http") {
                    l.push(r);
                }
            }
            rows = Some(l);
        }
        finalize(st);
        close(db);
        rows
    }
}

/// Brings over what was ticked on the import page. `done` gets what came of it.
pub fn run(p: &Profile, what: &Value, done: impl FnOnce(Value) + 'static) {
    let dir = what.str("dir");
    if !plain_name(&dir) {
        return done(json!({}));
    }
    let dir = chrome_dir().join(dir);
    let want: Vec<String> = what.list("extensions").iter().filter_map(|v| v.as_str().map(String::from)).collect();
    let (want_marks, want_history, pid) = (what.truth("bookmarks", false), what.truth("history", false), p.id.clone());
    let read = move || {
        let marks = if want_marks { load_json(&dir.join("Bookmarks")) } else { None };
        let rows = if want_history { read_history(&dir.join("History")) } else { None };
        let exts: Vec<Found> = if want.is_empty() { vec![] } else { find_extensions(&dir).into_iter().filter(|f| want.contains(&f.id)).collect() };
        (marks, rows, exts)
    };
    background(read, move |(marks, rows, exts)| {
        let Some(p) = app().profile(&pid) else { return };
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
        result["extensions"] = json!([]);
        app().refresh();
        next_extension(pid, exts.into_iter(), result, Box::new(done));
    });
}
/// One extension after another, so a big one doesn't hold up the rest of the browser.
fn next_extension(pid: String, mut left: std::vec::IntoIter<Found>, mut result: Value, done: Box<dyn FnOnce(Value)>) {
    let (Some(f), Some(p)) = (left.next(), app().profile(&pid)) else { return done(result) };
    extensions::install_folder(&p, f.dir, true, Box::new(move |r| {
        if let Some(p) = app().profile(&pid).filter(|_| r.is_ok() && !f.enabled) {
            extensions::enable(&p, &f.id, false);
        }
        if let Some(l) = result["extensions"].as_array_mut() {
            l.push(json!({"name": f.name, "error": r.err().unwrap_or_default()}));
        }
        next_extension(pid, left, result, done);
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
    fn folder_names_stay_inside_chrome() {
        assert!(plain_name("Profile 1"));
        assert!(!plain_name("..\\x") && !plain_name("C:") && !plain_name(""));
    }
}
