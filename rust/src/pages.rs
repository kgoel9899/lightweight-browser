//! The browser's own pages (feather://settings and so on) and the orders they send back.
//!
//! People see feather://settings. The engine is given https://feather.internal/settings instead: an ordinary
//! secure address, which every engine version handles the same way. ".internal" is reserved for private use,
//! and the app answers these requests itself, so nothing is looked up or sent.
use std::cell::Cell;
use std::rc::Rc;

use serde_json::{Value, json};
use webview2_com::Microsoft::Web::WebView2::Win32::*;
use windows::Win32::System::Com::{CLSCTX_INPROC_SERVER, CoCreateInstance};
use windows::Win32::UI::Shell::{FOS_FORCEFILESYSTEM, FOS_PICKFOLDERS, FileOpenDialog, IFileOpenDialog, SIGDN_FILESYSPATH};
use windows::Win32::UI::WindowsAndMessaging::{DestroyWindow, SetForegroundWindow};
use windows::core::{HSTRING, Interface, w};

use crate::app::*;
use crate::menus::open_profile;
use crate::store::Bookmark;
use crate::tabs::{self, Tab, TabState};
use crate::util::*;
use crate::window::Window;
use crate::{extensions, import, keys, last, memory, once, passwords};

const INSIDE: &str = "https://feather.internal/";
const OWN: &str = "feather://";

pub fn is_own(url: &str) -> bool {
    url.starts_with(OWN)
}
pub fn to_engine(url: &str) -> String {
    url.strip_prefix(OWN).map_or(url.into(), |r| format!("{INSIDE}{r}"))
}
pub fn from_engine(url: &str) -> String {
    url.strip_prefix(INSIDE).map_or(url.into(), |r| format!("{OWN}{}", r.trim_end_matches('/')))
}
/// The page at an address of ours. One file holds all of them.
pub fn source(url: &str) -> Option<&'static str> {
    const PAGES: [&str; 10] = ["settings", "profiles", "memory", "extensions", "import", "passwords", "bookmarks", "history", "clear", "help"];
    PAGES.contains(&url_host(url).as_str()).then_some(include_str!("../../shared/pages.html"))
}

/// A website's icon is at /icon/<host>, an extension's at /extension/<id>.
pub fn picture(p: &Profile, url: &str) -> Option<Vec<u8>> {
    let (what, of) = url.strip_prefix(OWN)?.split_once('/')?;
    let file = match what {
        "icon" => icon_file(&p.dir, of),
        "extension" => p.ext(of).filter(|e| !e.icon.is_empty()).map(|e| e.dir.join(e.icon.replace('/', "\\")))?,
        _ => return None,
    };
    std::fs::read(file).ok()
}

/// Shows one of our pages, reusing a tab that already has it.
pub fn open(w: &Rc<Window>, name: &str) {
    let url = format!("{OWN}{name}");
    let mut w = w.clone();
    if w.incognito {
        // The browser's own pages belong to the ordinary window.
        let ordinary = app().windows().into_iter().rfind(|x| !x.incognito && !x.popup && x.profile.id == w.profile.id);
        w = ordinary.unwrap_or_else(|| app().new_window(&w.profile, false));
        let _ = unsafe { SetForegroundWindow(w.hwnd()) };
    }
    let there = w.tabs.borrow().iter().find(|t| t.url.borrow().starts_with(&url)).cloned();
    match (there, w.active()) {
        (Some(t), _) => tabs::activate(&w, &t),
        (_, Some(t)) if t.state.get() == TabState::Empty => tabs::go(&t, &url, false),
        _ => drop(tabs::new_tab(&w, &url, true)),
    }
}

// ---------------------------------------------------------------- answers

fn reply(tab: i32, what: &str, mut j: Value) {
    j["c"] = what.into();
    if let Some(web) = app().tab(tab).filter(|t| is_own(&t.url.borrow())).and_then(|t| t.web()) {
        let _ = unsafe { web.PostWebMessageAsJson(&HSTRING::from(j.to_string())) };
    }
}
fn say(tab: i32, text: &str, bad: bool) {
    reply(tab, "say", json!({"t": text, "bad": bad}));
}

fn send_settings(tab: i32) {
    let a = app();
    let j = json!({"v": a.set.borrow().to_json(), "version": VERSION, "engine": *a.engine_version.borrow()});
    reply(tab, "settings", j);
}
fn send_profiles(tab: i32, me: &Profile) {
    let l: Vec<Value> = app().profiles.borrow().iter().map(|p| json!({"id": p.id, "name": *p.name.borrow(), "current": p.id == me.id})).collect();
    reply(tab, "profiles", json!({"v": l}));
}
/// On the page of extensions, where it's open.
pub fn show_extensions(p: &Profile) {
    let on = |t: &Rc<Tab>| t.own.get() && *t.url.borrow() == "feather://extensions" && t.win().is_some_and(|w| w.profile.id == p.id);
    app().tabs().iter().filter(|t| on(t)).for_each(|t| send_extensions(t.id, p));
}
fn send_extensions(tab: i32, p: &Profile) {
    let l: Vec<Value> = p
        .exts
        .borrow()
        .iter()
        .map(|e| json!({"id": e.id, "name": e.name, "version": e.version, "description": e.description, "enabled": e.enabled, "pinned": e.pinned, "options": !e.options.is_empty()}))
        .collect();
    reply(tab, "exts", json!({"v": l}));
}
fn send_memory(tab: i32) {
    let mb = memory::measure_mb();
    app().memory_mb.set(mb);
    let (chrome_mb, chrome_n) = memory::chrome_mb();
    let l: Vec<Value> = app()
        .tabs()
        .iter()
        .filter(|t| t.win().is_some_and(|w| !w.incognito)) // not listed in an ordinary window
        .map(|t| {
            let (title, url) = (t.title(), t.url());
            json!({
                "title": if title.is_empty() { pretty_url(&url) } else { title }, "host": url_host(&url), "state": format!("{:?}", t.state.get()),
                "front": t.fronts(), "audible": t.audible.get(), "dirty": t.checked.get() && t.dirty.get(),
            })
        })
        .collect();
    reply(tab, "memory", json!({"mb": mb, "chrome": {"n": chrome_n, "mb": chrome_mb}, "tabs": l}));
}
fn send_history(tab: i32, p: &Profile, q: &str, from: usize) {
    const PAGE: usize = 150;
    let h = p.history.borrow();
    let mut l = if q.is_empty() { h.all().iter().collect() } else { h.search(q, 2000) };
    l.sort_by(|a, b| b.last.total_cmp(&a.last));
    let v: Vec<Value> = l.iter().skip(from).take(PAGE).map(|v| json!({"url": v.url, "title": v.title, "host": url_host(&v.url), "t": v.last})).collect();
    reply(tab, "history", json!({"q": q, "from": from, "more": l.len() > from + PAGE, "v": v}));
}
fn send_bookmarks(tab: i32, p: &Profile) {
    let j = p.bookmarks.borrow().to_json();
    reply(tab, "bm", json!({"v": j}));
}

// ---------------------------------------------------------------- orders

// Chrome's file of passwords, so that the page can offer to delete it.
thread_local!(static EXPORTED: Cell<Option<String>> = const { Cell::new(None) });

/// An order from one of our own pages. `tabs.rs` has checked that it is one.
pub fn message(t: &Rc<Tab>, w: &Rc<Window>, m: &Value) {
    let (id, p, a) = (t.id, &w.profile, app());
    let pid = p.id.clone();
    let added = move |r: Result<String, String>| {
        if let Some(p) = app().profile(&pid) {
            send_extensions(id, &p);
        }
        match r {
            Ok(name) => say(id, &format!("{name} was added."), false),
            Err(why) => say(id, &why, true),
        }
    };
    let which = m.str("id");
    match m.str("c").as_str() {
        "settings.get" => send_settings(id),
        "settings.set" => change_settings(m["v"].clone()),
        "default" => shell_open("ms-settings:defaultapps"),
        "open" => {
            let u = m.str("url");
            if ["http", "https", "file"].contains(&url_scheme(&u).as_str()) {
                tabs::open_tab(w, &u, !m.truth("bg", false), None, Some(t), None);
            }
        }
        "profiles.get" => send_profiles(id, p),
        "profiles.add" => {
            let name = profile_name(m);
            let n = a.profiles.borrow().len();
            if name.is_empty() || n >= 30 {
                return;
            }
            let taken = |id: &str| a.profile(id).is_some() || a.data_dir.join("Profiles").join(id).exists();
            let fresh = (1..).map(|k| format!("Profile{k}")).find(|id| !taken(id)).unwrap_or_default();
            let q = a.add_profile(&fresh, &name, n as i64);
            a.save_profiles();
            send_profiles(id, p);
            open_profile(&q);
        }
        "profiles.rename" => {
            let name = profile_name(m);
            if let Some(q) = a.profile(&which).filter(|_| !name.is_empty()) {
                q.name.replace(name);
                a.save_profiles();
                a.refresh();
            }
            send_profiles(id, p);
        }
        "profiles.open" => a.profile(&which).iter().for_each(open_profile),
        "profiles.remove" => {
            if let Some(q) = a.profile(&which).filter(|q| q.id != p.id) {
                remove_profile(&q);
                send_profiles(id, p);
            }
        }
        "memory.get" => send_memory(id),
        "memory.free" => drop(memory::free_background()),
        "history.get" => send_history(id, p, &m.str("q"), m.int("from", 0).max(0) as usize),
        "history.remove" => p.history.borrow_mut().remove(&m.str("url")),
        "clear" => clear(id, p, m),
        "bm.get" => send_bookmarks(id, p),
        "bm.remove" | "bm.folder" | "bm.edit" => {
            change_bookmarks(p, m);
            send_bookmarks(id, p);
            a.refresh();
        }
        "ext.get" => send_extensions(id, p),
        "ext.enable" => {
            extensions::enable(p, &which, m.truth("on", false));
            send_extensions(id, p);
        }
        "ext.pin" => extensions::set_pinned(p, &which, Some(m.truth("on", false))),
        "ext.remove" => {
            extensions::remove(p, &which);
            send_extensions(id, p);
        }
        "ext.options" => {
            if let Some(e) = p.ext(&which) {
                tabs::open_tab(w, &format!("chrome-extension://{}/{}", e.id, e.options), true, None, Some(t), None);
            }
        }
        "ext.folder" => {
            if let Some(dir) = pick_folder(w) {
                say(id, "Adding…", false);
                extensions::install_folder(p, dir.into(), false, Box::new(added));
            }
        }
        "ext.file" => match keys::pick_file(w, w!("Chrome extensions (*.crx)\0*.crx\0")).map(std::fs::read) {
            Some(Ok(data)) => {
                say(id, "Adding…", false);
                extensions::install_crx(p, data, "", false, Box::new(added));
            }
            Some(Err(_)) => say(id, "That file can't be read.", true),
            None => {}
        },
        "ext.update" => {
            let pid = p.id.clone();
            extensions::update_all(p, move |r| {
                if let Some(p) = app().profile(&pid) {
                    send_extensions(id, &p);
                }
                match r {
                    Ok(0) => say(id, "Everything is up to date.", false),
                    Ok(n) => say(id, &format!("{n} updated."), false),
                    Err(why) => say(id, &why, true),
                }
            });
        }
        "pw.get" => reply(id, "logins", json!({"v": passwords::list(p)})),
        "pw.remove" => {
            passwords::remove(p, &m.str("origin"), &m.str("user"));
            reply(id, "logins", json!({"v": passwords::list(p)}));
            a.refresh();
        }
        "pw.file" => {
            if let Some(f) = keys::pick_file(w, w!("Passwords from Chrome (*.csv)\0*.csv\0")) {
                let n = passwords::import(p, f.as_ref());
                EXPORTED.set(if n < 0 { None } else { Some(f) });
                reply(id, "pw.done", json!({"n": n}));
                reply(id, "logins", json!({"v": passwords::list(p)}));
                a.refresh();
            }
        }
        "pw.delete" => reply(id, "pw.deleted", json!({"ok": EXPORTED.take().is_some_and(|f| std::fs::remove_file(f).is_ok())})),
        "import.scan" => import::scan_later(move |v| reply(id, "chrome", json!({"v": v}))),
        "import.run" => import::run(p, m, move |name, at, of| reply(id, "importing", json!({"name": name, "at": at, "of": of})), move |r| reply(id, "imported", json!({"v": r}))),
        _ => {}
    }
}

fn profile_name(m: &Value) -> String {
    clip(m.str("name").trim(), 40)
}

pub fn change_settings(mut v: Value) {
    let home = fix_url(v["home"].as_str().unwrap_or("").trim());
    if !home.is_empty() {
        v["home"] = home.into();
    }
    let (engine_too, ads_too, passwords) = {
        let mut s = app().set.borrow_mut();
        let (old, ads) = ((s.theme, s.tracking), (s.adblock, s.ads_allowed.clone()));
        s.update(&v);
        s.save();
        (old != (s.theme, s.tracking), ads != (s.adblock, s.ads_allowed.clone()), s.passwords)
    };
    if engine_too {
        extensions::apply_settings();
    }
    if ads_too {
        crate::adblock::sync_all();
    }
    for w in app().windows() {
        w.pick_colors();
        for web in w.tabs.borrow().iter().filter_map(|t| t.web()) {
            if let Ok(s) = unsafe { web.Settings() }.and_then(|s| s.cast::<ICoreWebView2Settings4>()) {
                let _ = unsafe { s.SetIsPasswordAutosaveEnabled(passwords && !w.incognito) };
            }
        }
    }
    app().refresh();
}

fn remove_profile(q: &Rc<Profile>) {
    let a = app();
    for w in a.windows().iter().filter(|w| w.profile.id == q.id) {
        let _ = unsafe { DestroyWindow(w.hwnd()) };
    }
    let left_over = a.data_dir.join("Engine").join("EBWebView").join(format!("WV2Profile_{}", q.id.to_lowercase()));
    extensions::with_profile(q, move |e| {
        // The engine deletes its own folder for the profile.
        if e.and_then(|e| e.cast::<ICoreWebView2Profile8>().ok()).is_none_or(|e| unsafe { e.Delete() }.is_err()) {
            remove_tree(&left_over);
        }
    });
    remove_tree(&q.dir);
    a.closed.borrow_mut().retain(|c| c.profile != q.id);
    last::forget(q);
    a.profiles.borrow_mut().retain(|p| p.id != q.id);
    a.save_profiles();
}

fn change_bookmarks(p: &Profile, m: &Value) {
    let mut b = p.bookmarks.borrow_mut();
    let (id, to) = (m.int("id", 0), m.int("to", 0));
    match m.str("c").as_str() {
        "bm.remove" if id > 2 => drop(b.remove(id)),
        "bm.folder" => {
            let f = Bookmark::folder(b.new_id(), &m.str("title"));
            if let Some(to) = b.find_mut(to).filter(|t| t.folder) {
                to.kids.push(f);
            }
        }
        "bm.edit" if id > 2 => {
            let Some(k) = b.find_mut(id) else { return };
            k.title = m.str("title").trim().into();
            let url = fix_url(&m.str("url"));
            if !k.folder && !url.is_empty() {
                k.url = url;
            }
            let into_itself = k.holds(to);
            let dest = b.find(to).is_some_and(|d| d.folder && !d.kids.iter().any(|k| k.id == id));
            if dest && !into_itself {
                if let Some(k) = b.remove(id) {
                    if let Some(d) = b.find_mut(to) {
                        d.kids.push(k);
                    }
                }
            }
        }
        _ => {}
    }
    b.save();
}

fn clear(tab: i32, p: &Rc<Profile>, m: &Value) {
    let since = m.int("since", 3600);
    let from = if since > 0 { now() - since as f64 } else { 0.0 };
    let mut kinds = 0;
    for k in m.list("kinds").iter().filter_map(Value::as_str) {
        kinds |= match k {
            "history" => {
                p.history.borrow_mut().clear(from);
                app().closed.borrow_mut().retain(|c| c.profile != p.id);
                last::forget(p);
                if since == 0 {
                    p.forget_icons();
                }
                COREWEBVIEW2_BROWSING_DATA_KINDS_BROWSING_HISTORY.0 | COREWEBVIEW2_BROWSING_DATA_KINDS_DOWNLOAD_HISTORY.0
            }
            "cookies" => {
                crate::cookies::forget(p);
                COREWEBVIEW2_BROWSING_DATA_KINDS_ALL_SITE.0
            }
            "cache" => COREWEBVIEW2_BROWSING_DATA_KINDS_DISK_CACHE.0,
            "passwords" => {
                passwords::clear(p, from);
                COREWEBVIEW2_BROWSING_DATA_KINDS_PASSWORD_AUTOSAVE.0
            }
            "autofill" => COREWEBVIEW2_BROWSING_DATA_KINDS_GENERAL_AUTOFILL.0,
            _ => 0,
        };
    }
    if kinds == 0 {
        return reply(tab, "cleared", json!({}));
    }
    extensions::with_profile(p, move |e| {
        let kinds = COREWEBVIEW2_BROWSING_DATA_KINDS(kinds);
        let done = once!(ClearBrowsingDataCompletedHandler, |_| { reply(tab, "cleared", json!({})) });
        let started = e.and_then(|e| e.cast::<ICoreWebView2Profile2>().ok()).is_some_and(|e| unsafe {
            if since > 0 { e.ClearBrowsingDataInTimeRange(kinds, from, now() + 60.0, done) } else { e.ClearBrowsingData(kinds, done) }.is_ok()
        });
        if !started {
            reply(tab, "cleared", json!({}));
        }
    });
    app().refresh();
}

fn pick_folder(w: &Window) -> Option<String> {
    unsafe {
        let d: IFileOpenDialog = CoCreateInstance(&FileOpenDialog, None, CLSCTX_INPROC_SERVER).ok()?;
        let _ = d.SetOptions(FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
        let _ = d.SetTitle(w!("Pick the folder that has the extension's manifest.json"));
        d.Show(Some(w.hwnd())).ok()?;
        d.GetResult().and_then(|i| i.GetDisplayName(SIGDN_FILESYSPATH)).ok().map(take)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn own_addresses_go_both_ways() {
        assert_eq!(to_engine("feather://settings"), "https://feather.internal/settings");
        assert_eq!(from_engine("https://feather.internal/settings/"), "feather://settings");
        assert_eq!(from_engine("https://feather.internal.example.com/"), "https://feather.internal.example.com/");
        assert!(source("feather://settings").is_some() && source("feather://nothing").is_none());
    }
}
