//! Passwords brought over from Chrome.
//!
//! The engine saves the ones typed in Feather by itself, but has no way to be given any, so these are kept here: per
//! profile, encrypted for the Windows account. They're only filled in when the person presses the key in the address
//! bar, never by themselves, so a page can't get one just by being open.
use std::cell::RefCell;
use std::path::{Path, PathBuf};
use std::rc::Rc;

use serde_json::{Value, json};
use windows::core::HSTRING;

use crate::app::*;
use crate::cookies::crypt;
use crate::once;
use crate::util::*;
use crate::window::Window;

/// Origin, name, password, and when it came over.
type Login = (String, String, String, f64);
/// Origins and names, once they've been read. The passwords themselves stay in the file.
pub type Known = RefCell<Option<Rc<Vec<(String, String)>>>>;

const FILL: &str = include_str!("../../shared/fill.js");

fn file(p: &Profile) -> PathBuf {
    p.dir.join("passwords")
}

fn origin(url: &str) -> Option<String> {
    let scheme = url_scheme(url);
    let host = url.get(scheme.len() + 3..).filter(|_| scheme == "http" || scheme == "https")?;
    let host = host.split(['/', '?', '#']).next()?.rsplit('@').next()?.to_lowercase();
    (!host.is_empty()).then(|| format!("{scheme}://{host}"))
}
/// Whether a password saved for `saved` may go to `page`: the same site, and never from a secure one to an open one.
fn fits(saved: &str, page: &str) -> bool {
    let host = |o: &str| o.split_once("://").map(|(_, h)| h.strip_prefix("www.").unwrap_or(h).to_string());
    host(saved).is_some() && host(saved) == host(page) && (page.starts_with("https:") || saved.starts_with("http:"))
}

fn read(p: &Profile) -> Vec<Login> {
    std::fs::read(file(p)).ok().and_then(|b| serde_json::from_slice(&crypt(&b, false)?).ok()).unwrap_or_default()
}
fn write(p: &Profile, l: &[Login]) -> bool {
    p.logins.take();
    if l.is_empty() {
        let _ = std::fs::remove_file(file(p));
        return !file(p).exists();
    }
    serde_json::to_vec(l).ok().and_then(|t| crypt(&t, true)).is_some_and(|b| write_all(&file(p), &b))
}
fn known(p: &Profile) -> Rc<Vec<(String, String)>> {
    p.logins.borrow_mut().get_or_insert_with(|| Rc::new(read(p).into_iter().map(|l| (l.0, l.1)).collect())).clone()
}
pub fn list(p: &Profile) -> Value {
    known(p).iter().map(|(o, u)| json!({"origin": o, "user": u})).collect()
}
/// The ones that may go to a page.
fn for_page(p: &Profile, url: &str) -> Vec<(String, String)> {
    let known = known(p);
    let Some(o) = origin(url).filter(|_| !known.is_empty()) else { return vec![] };
    known.iter().filter(|l| fits(&l.0, &o)).cloned().collect()
}
pub fn has(p: &Profile, url: &str) -> bool {
    !for_page(p, url).is_empty()
}

fn parse_csv(s: &str) -> Vec<Vec<String>> {
    let (mut rows, mut field, mut quoted) = (vec![vec![]], String::new(), false);
    let mut chars = s.chars().peekable();
    while let Some(c) = chars.next() {
        match c {
            '"' if quoted && chars.peek() == Some(&'"') => field.extend(chars.next()),
            '"' => quoted = !quoted,
            ',' | '\n' if !quoted => {
                rows.last_mut().unwrap().push(std::mem::take(&mut field));
                if c == '\n' {
                    rows.push(vec![]);
                }
            }
            '\r' if !quoted => {}
            _ => field.push(c),
        }
    }
    rows.last_mut().unwrap().push(field);
    rows
}
/// Chrome's own export: name, url, username, password, note. None if it's another kind of file.
fn from_csv(text: &str) -> Option<Vec<Login>> {
    let mut rows = parse_csv(text.trim_start_matches('\u{feff}')).into_iter();
    let head = rows.next()?;
    let col = |n: &str| head.iter().position(|h| h.trim().eq_ignore_ascii_case(n));
    let (url, user, pass) = (col("url")?, col("username")?, col("password")?);
    let t = now();
    // One saved by an Android app has no web address.
    let login = |r: Vec<String>| Some((origin(r.get(url)?.trim())?, r.get(user)?.clone(), r.get(pass).filter(|p| !p.is_empty())?.clone(), t));
    Some(rows.filter_map(login).collect())
}
/// Returns how many came over, or -1.
pub fn import(p: &Profile, from: &Path) -> i64 {
    let Some(new) = std::fs::read(from).ok().and_then(|b| from_csv(&String::from_utf8_lossy(&b))) else { return -1 };
    let n = new.len() as i64;
    let mut all = read(p);
    for l in new {
        all.retain(|o| o.0 != l.0 || o.1 != l.1);
        all.push(l);
    }
    if n == 0 || write(p, &all) { n } else { -1 }
}
pub fn remove(p: &Profile, origin: &str, user: &str) {
    let mut l = read(p);
    l.retain(|l| l.0 != origin || l.1 != user);
    write(p, &l);
}
pub fn clear(p: &Profile, since: f64) {
    let mut l = read(p);
    l.retain(|l| l.3 < since);
    write(p, &l);
}

fn fill(w: &Rc<Window>, tab: i32, (from, user): &(String, String)) {
    let Some(t) = app().tab(tab) else { return };
    let Some(page) = origin(&t.url()).filter(|o| fits(from, o)) else { return };
    let (Some(web), Some(l)) = (t.web(), read(&w.profile).into_iter().find(|l| l.0 == *from && l.1 == *user)) else { return };
    let js = format!("({FILL})({},{},{})", Value::from(page), Value::from(l.1), Value::from(l.2));
    let h = w.hwnd();
    let done = once!(ExecuteScriptCompletedHandler, |_, r| {
        if r != "true"
            && let Some(w) = app().window(h)
        {
            w.toast("There's no box for a name or password on this page.");
        }
    });
    let _ = unsafe { web.ExecuteScript(&HSTRING::from(js), done) };
    t.focus_page();
}
/// The key in the address bar: fills in the only one there is, or asks which.
pub fn press(w: &Rc<Window>, at: windows::Win32::Foundation::POINT) {
    let Some(t) = w.active().filter(|_| !w.incognito) else { return };
    let l = for_page(&w.profile, &t.url());
    if let [one] = &l[..] {
        return fill(w, t.id, one);
    }
    let items = l.into_iter().map(|l| {
        let (w, id) = (w.clone(), t.id);
        let name = if l.1.is_empty() { "(no name)".to_string() } else { l.1.clone() };
        (name, Box::new(move || fill(&w, id, &l)) as Box<dyn FnOnce()>)
    });
    w.pick_menu(items.collect(), at);
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn reads_chromes_export() {
        let l = from_csv("\u{feff}name,url,username,password,note\r\na,https://A.com/x,me,\"p\"\"a, b\",\"two\r\nlines\"\r\nb,android://k@com.b/,u,p,\r\nc,https://c.com,u,,").unwrap();
        assert_eq!(l.len(), 1);
        assert_eq!((&l[0].0[..], &l[0].1[..], &l[0].2[..]), ("https://a.com", "me", "p\"a, b"));
        assert!(from_csv("a,b\n1,2").is_none());
    }
    #[test]
    fn a_password_stays_with_its_site() {
        assert!(fits("https://www.a.com", "https://a.com") && fits("http://a.com", "https://a.com"));
        assert!(!fits("https://a.com", "http://a.com") && !fits("https://a.com", "https://b.a.com"));
        assert_eq!(origin("https://user@A.com:8443/x?y@z").as_deref(), Some("https://a.com:8443"));
        assert_eq!(origin("file:///C:/x"), None);
    }
}
