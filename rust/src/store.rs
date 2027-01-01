//! What a profile remembers (history and bookmarks), and the app's settings.
use std::collections::{HashMap, HashSet};
use std::io::Write;
use std::path::{Path, PathBuf};

use serde_json::{Value, json};

use crate::util::*;

// ---------------------------------------------------------------- history
//
// One entry per address, kept in memory and in a file that is only added to. Each line is a change:
// "V<tab>time<tab>visits<tab>typed<tab>url<tab>title" sets an entry, "D<tab>url" removes one. The file is
// rewritten once it has grown well past its contents.

#[derive(Clone, Default, Debug)]
pub struct Visit {
    pub url: String,
    pub title: String,
    pub last: f64,
    pub count: i64,
    pub typed: i64, // times it was typed or picked in the address bar
}

#[derive(Default)]
pub struct History {
    file: Option<PathBuf>,
    list: Vec<Visit>,
    at: HashMap<String, usize>,
    lines: usize,
}

fn clean(s: &str, max: usize) -> String {
    s.chars().map(|c| if matches!(c, '\t' | '\n' | '\r') { ' ' } else { c }).take(max).collect()
}
fn line(v: &Visit) -> String {
    format!("V\t{:.0}\t{}\t{}\t{}\t{}\n", v.last, v.count, v.typed, v.url, v.title)
}
fn score(v: &Visit, now: f64) -> f64 {
    let days = ((now - v.last) / 86400.0).max(0.0);
    (v.count as f64 + 6.0 * v.typed as f64) / (1.0 + days / 7.0)
}

impl History {
    pub fn open(file: PathBuf) -> History {
        let mut h = History::default();
        let data = std::fs::read(&file).unwrap_or_default();
        // An unfinished last line is ignored.
        let whole = &data[..data.iter().rposition(|&b| b == b'\n').map_or(0, |i| i + 1)];
        for l in whole.split(|&b| b == b'\n').filter(|l| !l.is_empty()) {
            h.lines += 1;
            let l = String::from_utf8_lossy(l);
            let f: Vec<&str> = l.splitn(6, '\t').collect();
            match f[..] {
                ["V", last, count, typed, url, title] => {
                    let v = h.entry(url);
                    v.last = last.parse().unwrap_or(0.0);
                    v.count = count.parse().unwrap_or(0);
                    v.typed = typed.parse().unwrap_or(0);
                    v.title = title.to_string();
                }
                ["D", url] => drop(h.take(url)),
                _ => {}
            }
        }
        h.file = Some(file);
        // Like Chrome, forget what's older than 90 days; and keep the list to a sane size.
        let (old, before) = (now() - 90.0 * 86400.0, h.list.len());
        h.list.retain(|v| v.last >= old);
        if h.list.len() > 20000 {
            h.list.sort_by(|a, b| b.last.total_cmp(&a.last));
            h.list.truncate(20000);
        }
        if h.list.len() != before {
            h.reindex();
        }
        if h.list.len() != before || h.lines > h.list.len() * 3 + 500 {
            h.compact();
        }
        h
    }
    fn reindex(&mut self) {
        self.at = self.list.iter().enumerate().map(|(i, v)| (v.url.clone(), i)).collect();
    }
    fn entry(&mut self, url: &str) -> &mut Visit {
        let n = self.list.len();
        let i = *self.at.entry(url.to_string()).or_insert(n);
        if i == n {
            self.list.push(Visit { url: url.to_string(), ..Visit::default() });
        }
        &mut self.list[i]
    }
    fn take(&mut self, url: &str) -> Option<Visit> {
        let i = self.at.remove(url)?;
        let v = self.list.swap_remove(i);
        if let Some(moved) = self.list.get(i) {
            self.at.insert(moved.url.clone(), i);
        }
        Some(v)
    }
    fn append(&mut self, l: &str) {
        let Some(f) = &self.file else { return };
        if std::fs::OpenOptions::new().append(true).create(true).open(f).and_then(|mut f| f.write_all(l.as_bytes())).is_ok() {
            self.lines += 1;
        }
    }
    /// Rewrites the file with one line per entry.
    pub fn compact(&mut self) {
        let Some(f) = &self.file else { return };
        if write_all(f, self.list.iter().map(line).collect::<String>().as_bytes()) {
            self.lines = self.list.len();
        }
    }
    /// Adds without touching the file: for many at once, followed by `compact`.
    pub fn add_quiet(&mut self, url: &str, title: &str, when: f64, visits: i64, typed: i64) -> Option<String> {
        if url.len() > 4000 {
            return None;
        }
        let v = self.entry(&clean(url, 4000));
        v.count += visits;
        v.typed += typed;
        v.last = v.last.max(when);
        if !title.is_empty() {
            v.title = clean(title, 300);
        }
        Some(line(v))
    }
    pub fn add(&mut self, url: &str, title: &str, when: f64, visits: i64, typed: i64) {
        if let Some(l) = self.add_quiet(url, title, when, visits, typed) {
            self.append(&l);
        }
    }
    pub fn set_title(&mut self, url: &str, title: &str) {
        let title = clean(title, 300);
        let Some(&i) = self.at.get(url) else { return };
        let v = &mut self.list[i];
        if title.is_empty() || v.title == title {
            return;
        }
        v.title = title;
        let l = line(v);
        self.append(&l);
    }
    pub fn get(&self, url: &str) -> Option<&Visit> {
        self.at.get(url).map(|&i| &self.list[i])
    }
    pub fn remove(&mut self, url: &str) {
        if self.take(url).is_some() {
            self.append(&format!("D\t{url}\n"));
        }
    }
    /// Removes what was last visited at or after `since`.
    pub fn clear(&mut self, since: f64) {
        self.list.retain(|v| v.last < since);
        self.reindex();
        self.compact();
    }
    pub fn all(&self) -> &[Visit] {
        &self.list
    }

    /// The best matches for text typed in the address bar.
    pub fn search(&self, typed: &str, max: usize) -> Vec<&Visit> {
        let typed = typed.trim().to_lowercase();
        let words: Vec<&str> = typed.split_whitespace().collect();
        if words.is_empty() {
            return vec![];
        }
        let now = now();
        let mut hits: Vec<(f64, &Visit)> = self
            .list
            .iter()
            .filter_map(|v| {
                let u = pretty_url(&v.url).to_lowercase();
                let mut s = score(v, now);
                let mut title: Option<String> = None;
                for w in &words {
                    match u.find(w) {
                        Some(0) => s = s * 4.0 + 40.0,
                        Some(_) => s = s * 1.5 + 2.0,
                        None => {
                            let t = title.get_or_insert_with(|| v.title.to_lowercase());
                            let q = t.find(w)?;
                            if !t[..q].ends_with(|c: char| c.is_alphanumeric()) {
                                s = s * 1.5 + 2.0;
                            }
                        }
                    }
                }
                Some((if u.contains('/') { s } else { s * 1.5 }, v)) // a site's front page
            })
            .collect();
        hits.sort_by(|a, b| b.0.total_cmp(&a.0));
        hits.into_iter().take(max).map(|h| h.1).collect()
    }

    /// The most visited sites, one address per host.
    pub fn top(&self, max: usize) -> Vec<&Visit> {
        let now = now();
        let mut sites: HashMap<String, (f64, f64, &Visit)> = HashMap::new();
        for v in self.list.iter().filter(|v| v.url.starts_with("http")) {
            let s = score(v, now);
            let own = s + if v.url.len() < 60 { 0.01 } else { 0.0 };
            let e = sites.entry(url_host(&v.url)).or_insert((0.0, f64::MIN, v));
            e.0 += s;
            if own > e.1 {
                (e.1, e.2) = (own, v);
            }
        }
        let mut l: Vec<_> = sites.into_values().collect();
        l.sort_by(|a, b| b.0.total_cmp(&a.0).then_with(|| a.2.url.cmp(&b.2.url)));
        l.into_iter().take(max).map(|s| s.2).collect()
    }
}

// ---------------------------------------------------------------- bookmarks

#[derive(Clone, Default, Debug)]
pub struct Bookmark {
    pub id: i64,
    pub folder: bool,
    pub title: String,
    pub url: String,
    pub kids: Vec<Bookmark>,
}
impl Bookmark {
    pub fn folder(id: i64, title: &str) -> Bookmark {
        Bookmark { id, folder: true, title: title.into(), ..Bookmark::default() }
    }
    pub fn link(id: i64, title: &str, url: &str) -> Bookmark {
        Bookmark { id, title: if title.is_empty() { pretty_url(url) } else { title.into() }, url: url.into(), ..Bookmark::default() }
    }
    fn find(&self, f: &dyn Fn(&Bookmark) -> bool) -> Option<&Bookmark> {
        if f(self) { Some(self) } else { self.kids.iter().find_map(|k| k.find(f)) }
    }
    fn find_mut(&mut self, id: i64) -> Option<&mut Bookmark> {
        if self.id == id { Some(self) } else { self.kids.iter_mut().find_map(|k| k.find_mut(id)) }
    }
    pub fn holds(&self, id: i64) -> bool {
        self.find(&|b| b.id == id).is_some()
    }
    fn remove(&mut self, id: i64) -> Option<Bookmark> {
        match self.kids.iter().position(|k| k.id == id) {
            Some(i) => Some(self.kids.remove(i)),
            None => self.kids.iter_mut().find_map(|k| k.remove(id)),
        }
    }
    fn links<'a>(&'a self, out: &mut Vec<&'a Bookmark>) {
        if !self.folder {
            out.push(self);
        }
        self.kids.iter().for_each(|k| k.links(out));
    }
    fn to_json(&self) -> Value {
        if self.folder {
            json!({"id": self.id, "title": self.title, "children": self.kids.iter().map(Bookmark::to_json).collect::<Vec<_>>()})
        } else {
            json!({"id": self.id, "title": self.title, "url": self.url})
        }
    }
    fn from_json(j: &Value, last: &mut i64) -> Bookmark {
        let mut id = j.int("id", 0);
        if id <= 0 {
            id = *last + 1;
        }
        *last = id.max(*last);
        let folder = j["children"].is_array();
        Bookmark { id, folder, title: j.str("title"), url: if folder { String::new() } else { j.str("url") }, kids: j.list("children").iter().map(|c| Bookmark::from_json(c, last)).collect() }
    }
}

pub struct Bookmarks {
    file: PathBuf,
    last: i64,
    pub bar: Bookmark,
    pub other: Bookmark,
}
impl Bookmarks {
    pub fn open(file: PathBuf) -> Bookmarks {
        let mut b = Bookmarks { last: 2, bar: Bookmark::default(), other: Bookmark::default(), file };
        match load_json(&b.file) {
            Some(j) if j["bar"].is_object() => {
                b.bar = Bookmark::from_json(&j["bar"], &mut b.last);
                b.other = Bookmark::from_json(&j["other"], &mut b.last);
            }
            _ if b.file.exists() => drop(std::fs::copy(&b.file, b.file.with_extension("json.damaged"))), // never overwrite what we couldn't read
            _ => {}
        }
        (b.bar.id, b.bar.folder, b.bar.title) = (1, true, "Bookmarks bar".into());
        (b.other.id, b.other.folder, b.other.title) = (2, true, "Other bookmarks".into());
        b
    }
    pub fn to_json(&self) -> Value {
        json!({"bar": self.bar.to_json(), "other": self.other.to_json()})
    }
    pub fn save(&self) {
        save_json(&self.file, &self.to_json());
    }
    pub fn new_id(&mut self) -> i64 {
        self.last += 1;
        self.last
    }
    pub fn find(&self, id: i64) -> Option<&Bookmark> {
        let f = |b: &Bookmark| b.id == id;
        self.bar.find(&f).or_else(|| self.other.find(&f))
    }
    pub fn find_mut(&mut self, id: i64) -> Option<&mut Bookmark> {
        if self.bar.holds(id) { self.bar.find_mut(id) } else { self.other.find_mut(id) }
    }
    pub fn find_url(&self, url: &str) -> Option<&Bookmark> {
        let f = |b: &Bookmark| !b.folder && b.url == url;
        self.bar.find(&f).or_else(|| self.other.find(&f))
    }
    pub fn remove(&mut self, id: i64) -> Option<Bookmark> {
        self.bar.remove(id).or_else(|| self.other.remove(id))
    }
    pub fn links(&self) -> Vec<&Bookmark> {
        let mut v = vec![];
        self.bar.links(&mut v);
        self.other.links(&mut v);
        v
    }

    /// Adds what is in Chrome's own bookmarks file. Ones already here are skipped. Returns how many were added.
    pub fn import_chrome(&mut self, file: &Value, folder: &str) -> usize {
        fn walk(from: &Value, have: &mut HashSet<String>, last: &mut i64, added: &mut usize) -> Vec<Bookmark> {
            let mut out = vec![];
            for k in from.list("children") {
                if k["type"] == "folder" {
                    *last += 1;
                    let mut f = Bookmark::folder(*last, &k.str("name"));
                    f.kids = walk(k, have, last, added);
                    if !f.kids.is_empty() {
                        out.push(f);
                    }
                } else {
                    let url = k.str("url");
                    if url.is_empty() || url_scheme(&url) == "javascript" || !have.insert(url.clone()) {
                        continue;
                    }
                    *last += 1;
                    *added += 1;
                    out.push(Bookmark { id: *last, title: k.str("name"), url, ..Bookmark::default() });
                }
            }
            out
        }
        let mut have: HashSet<String> = self.links().iter().map(|b| b.url.clone()).collect();
        let (mut last, mut added) = (self.last, 0);
        let roots = &file["roots"];
        let bar = walk(&roots["bookmark_bar"], &mut have, &mut last, &mut added);
        if self.bar.kids.is_empty() {
            self.bar.kids = bar;
        } else if !bar.is_empty() {
            last += 1;
            self.bar.kids.push(Bookmark { kids: bar, ..Bookmark::folder(last, folder) });
        }
        for r in ["other", "synced"] {
            self.other.kids.extend(walk(&roots[r], &mut have, &mut last, &mut added));
        }
        self.last = last;
        if added > 0 {
            self.save();
        }
        added
    }
}

// ---------------------------------------------------------------- settings

#[derive(Clone)]
pub struct Settings {
    pub file: PathBuf,
    // Start
    pub reopen: bool, // open the last tabs again without asking: see last.rs
    pub keep_cookies: bool, // also those that end with a session: see cookies.rs
    pub start_pages: Vec<String>, // opened at the start, when `reopen` is off
    pub home: String,  // "" = new tab page
    pub home_button: bool,
    pub bookmarks_bar: bool, // always; it always shows on the new tab page, as in Chrome
    pub search: String,
    pub search_name: String,
    pub suggest: bool, // send what's typed to Google for suggestions, as Chrome does
    // Memory
    pub sleep_after: i64,   // seconds in the background before a tab is put to sleep
    pub discard_after: i64, // minutes in the background before its memory is freed; 0 = never
    pub budget_mb: i64,     // free background tabs once the browser is above this; 0 = automatic
    pub show_memory: bool,
    pub never_sleep: Vec<String>, // hosts
    pub tracking: i64,            // 1 basic, 2 balanced, 3 strict
    pub adblock: bool,            // ads and trackers: see adblock.rs
    pub ads_allowed: Vec<String>, // sites where they may stay
    pub theme: i64,               // 0 follow Windows, 1 light, 2 dark
    pub passwords: bool,
}
impl Default for Settings {
    fn default() -> Self {
        Settings {
            file: PathBuf::new(),
            reopen: false,
            keep_cookies: true,
            start_pages: vec![],
            home: String::new(),
            home_button: false,
            bookmarks_bar: false,
            search: "https://www.google.com/search?q=%s".into(),
            search_name: "Google".into(),
            suggest: true,
            sleep_after: 60,
            discard_after: 15,
            budget_mb: 0,
            show_memory: true,
            never_sleep: vec![],
            tracking: 2,
            adblock: true,
            ads_allowed: vec![],
            theme: 0,
            passwords: true,
        }
    }
}
impl Settings {
    pub fn load(file: &Path) -> Settings {
        let mut s = Settings { file: file.to_path_buf(), ..Settings::default() };
        if let Some(j) = load_json(file) {
            s.update(&j);
        }
        s
    }
    pub fn save(&self) {
        save_json(&self.file, &self.to_json());
    }
    pub fn to_json(&self) -> Value {
        json!({
            "reopen": self.reopen, "keepCookies": self.keep_cookies, "startPages": self.start_pages, "home": self.home, "homeButton": self.home_button, "bookmarksBar": self.bookmarks_bar,
            "search": self.search, "searchName": self.search_name, "suggest": self.suggest,
            "sleepAfter": self.sleep_after, "discardAfter": self.discard_after, "budgetMb": self.budget_mb, "showMemory": self.show_memory,
            "neverSleep": self.never_sleep, "adblock": self.adblock, "adsAllowed": self.ads_allowed, "tracking": self.tracking, "theme": self.theme, "passwords": self.passwords,
        })
    }
    /// Takes over the settings that `j` has and leaves the others.
    pub fn update(&mut self, j: &Value) {
        let flag = |k: &str, v: &mut bool| *v = j.truth(k, *v);
        // Older versions had one setting for both, and last time's tabs always won over the start pages.
        flag("restore", &mut self.keep_cookies);
        let had_tabs = j.truth("restore", false) && !j["reopen"].is_boolean();
        flag("reopen", &mut self.reopen);
        flag("keepCookies", &mut self.keep_cookies);
        flag("homeButton", &mut self.home_button);
        flag("bookmarksBar", &mut self.bookmarks_bar);
        flag("suggest", &mut self.suggest);
        flag("showMemory", &mut self.show_memory);
        flag("passwords", &mut self.passwords);
        flag("adblock", &mut self.adblock);
        let num = |k: &str, v: &mut i64, lo, hi| *v = j.int(k, *v).clamp(lo, hi);
        num("sleepAfter", &mut self.sleep_after, 5, 86400);
        num("discardAfter", &mut self.discard_after, 0, 1440);
        num("budgetMb", &mut self.budget_mb, 0, 65536);
        num("tracking", &mut self.tracking, 0, 3);
        num("theme", &mut self.theme, 0, 2);
        if let Some(l) = j["startPages"].as_array().filter(|_| !had_tabs) {
            self.start_pages = l.iter().filter_map(Value::as_str).map(fix_url).filter(|u| u.starts_with("http")).take(20).collect();
        }
        if let Some(h) = j["home"].as_str() {
            self.home = h.into();
        }
        if let Some(n) = j["searchName"].as_str() {
            self.search_name = n.into();
        }
        if let Some(s) = j["search"].as_str().filter(|s| s.contains("%s") && s.starts_with("http")) {
            self.search = s.into();
        }
        let hosts = |k: &str| -> Option<Vec<String>> { Some(j[k].as_array()?.iter().filter_map(|h| h.as_str()).map(|h| h.trim().to_lowercase()).filter(|h| !h.is_empty()).collect()) };
        if let Some(l) = hosts("neverSleep") {
            self.never_sleep = l;
        }
        if let Some(l) = hosts("adsAllowed") {
            // These go into the engine's rules, which take plain host names only.
            let plain = |h: &str| h.bytes().all(|c| c.is_ascii_alphanumeric() || c == b'.' || c == b'-');
            self.ads_allowed = l.iter().map(|h| h.strip_prefix("www.").unwrap_or(h).to_string()).filter(|h| plain(h)).collect();
        }
    }
    pub fn search_url(&self, q: &str) -> String {
        self.search.replace("%s", &url_encode(q))
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn temp(name: &str) -> PathBuf {
        let p = std::env::temp_dir().join(format!("feather-{}-{name}", std::process::id()));
        let _ = std::fs::remove_file(&p);
        p
    }

    #[test]
    fn history_survives_a_restart() {
        let f = temp("history.tsv");
        let mut h = History::open(f.clone());
        h.add("https://github.com/", "GitHub", now(), 1, 1);
        h.add("https://example.com/a", "A\tpage", now(), 1, 0);
        h.add("https://gone.com/", "Gone", now(), 1, 0);
        h.add("https://old.com/", "Old", now() - 100.0 * 86400.0, 1, 0);
        h.remove("https://gone.com/");
        std::fs::OpenOptions::new().append(true).open(&f).unwrap().write_all(b"V\t1\t1").unwrap(); // cut off by a crash
        let h = History::open(f.clone());
        assert_eq!(h.all().len(), 2);
        assert_eq!(h.get("https://example.com/a").unwrap().title, "A page");
        assert_eq!(h.search("git", 5)[0].url, "https://github.com/");
        assert_eq!(h.search("page", 5)[0].url, "https://example.com/a");
        assert!(h.search("nothing like it", 5).is_empty());
        assert_eq!(h.top(8).len(), 2);
        let _ = std::fs::remove_file(f);
    }
    #[test]
    fn bookmarks_import_and_reload() {
        let f = temp("bookmarks.json");
        let mut b = Bookmarks::open(f.clone());
        let chrome = json!({"roots": {"bookmark_bar": {"children": [
            {"type": "url", "name": "One", "url": "https://one.com/"},
            {"type": "folder", "name": "F", "children": [{"type": "url", "name": "Two", "url": "https://two.com/"}]},
            {"type": "folder", "name": "Empty", "children": []},
            {"type": "url", "name": "Script", "url": "javascript:alert(1)"}]},
            "other": {"children": [{"type": "url", "name": "Again", "url": "https://one.com/"}]}}});
        assert_eq!(b.import_chrome(&chrome, "From Chrome"), 2);
        assert_eq!(b.import_chrome(&chrome, "From Chrome"), 0);
        let mut b = Bookmarks::open(f.clone());
        assert_eq!(b.links().len(), 2);
        assert_eq!(b.bar.kids.len(), 2);
        let id = b.find_url("https://two.com/").unwrap().id;
        assert!(b.remove(id).is_some() && b.find(id).is_none());
        assert!(b.new_id() > id);
        let _ = std::fs::remove_file(f);
    }
    #[test]
    fn settings_ignore_bad_values() {
        let mut s = Settings::default();
        s.update(&json!({"sleepAfter": 1, "search": "nonsense", "theme": 9, "neverSleep": [" Mail.Google.com ", ""], "reopen": "yes"}));
        assert_eq!((s.sleep_after, s.theme, s.reopen), (5, 2, false));
        // From before there were two settings.
        s.update(&json!({"restore": false, "startPages": ["https://example.com/"]}));
        assert_eq!((s.reopen, s.keep_cookies, s.start_pages.len()), (false, false, 1));
        let mut s = Settings::default();
        s.update(&json!({"restore": true, "startPages": ["https://example.com/"]}));
        assert_eq!((s.reopen, s.keep_cookies, s.start_pages.len()), (false, true, 0));
        assert!(s.search.contains("google"));
        assert_eq!(s.never_sleep, ["mail.google.com"]);
    }
}
