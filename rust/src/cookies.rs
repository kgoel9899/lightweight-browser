//! Cookies that end with a session.
//!
//! The engine deletes them whenever it closes, and it closes with the last page. Chrome keeps them when it opens last
//! time's tabs again, and so does Feather: without them, websites forget sign-ins and "I'm not a robot" checks at every
//! start. They're kept per profile, encrypted for the Windows account like the engine's own.
use std::cell::{Cell, RefCell};
use std::path::PathBuf;
use std::rc::Rc;

use serde_json::{Value, json};
use webview2_com::Microsoft::Web::WebView2::Win32::*;
use windows::Win32::Foundation::{HLOCAL, LocalFree};
use windows::Win32::Security::Cryptography::*;
use windows::Win32::UI::WindowsAndMessaging::GetForegroundWindow;
use windows::core::{HSTRING, Interface, w};

use crate::app::*;
use crate::once;
use crate::tabs::{Tab, TabState};
use crate::util::*;

type Then = Box<dyn FnOnce()>;

/// What a profile knows about them.
#[derive(Default)]
pub struct Kept {
    state: Cell<State>,
    waiting: RefCell<Vec<Then>>,
    text: RefCell<String>, // as last written
}
#[derive(Clone, Copy, Default, PartialEq)]
enum State {
    #[default]
    Gone,
    Restoring,
    Ready,
}

fn file(p: &Profile) -> PathBuf {
    p.dir.join("session-cookies")
}

/// For this Windows account, or back.
pub fn crypt(data: &[u8], seal: bool) -> Option<Vec<u8>> {
    let i = CRYPT_INTEGER_BLOB { cbData: data.len() as u32, pbData: data.as_ptr() as *mut u8 };
    let mut o = CRYPT_INTEGER_BLOB::default();
    unsafe {
        if seal {
            CryptProtectData(&i, None, None, None, None, CRYPTPROTECT_UI_FORBIDDEN, &mut o).ok()?;
        } else {
            CryptUnprotectData(&i, None, None, None, None, CRYPTPROTECT_UI_FORBIDDEN, &mut o).ok()?;
        }
        let r = std::slice::from_raw_parts(o.pbData, o.cbData as usize).to_vec();
        LocalFree(Some(HLOCAL(o.pbData as *mut _)));
        Some(r)
    }
}

fn manager(web: &ICoreWebView2) -> Option<ICoreWebView2CookieManager> {
    unsafe { web.cast::<ICoreWebView2_2>().ok()?.CookieManager().ok() }
}

/// The profile whose cookies this tab's page uses, if they're kept at all.
fn profile_of(t: &Tab) -> Option<Rc<Profile>> {
    let w = t.win()?;
    (t.has_page() && !t.own.get() && !w.incognito).then(|| w.profile.clone())
}
/// A page of this profile that can be asked, an awake one if there is one.
fn page_of(p: &Rc<Profile>, but: i32) -> Option<ICoreWebView2> {
    let all = app().tabs();
    let mine = |t: &&Rc<Tab>| t.id != but && profile_of(t).is_some_and(|q| q.id == p.id);
    all.iter().filter(mine).find(|t| t.state.get() == TabState::Live).or_else(|| all.iter().find(mine)).and_then(|t| t.web())
}
/// The profile, if this is the only page it has open.
pub fn last_page(t: &Tab) -> Option<Rc<Profile>> {
    profile_of(t).filter(|p| page_of(p, t.id).is_none())
}

/// Asks the engine for every cookie, then runs `f` once, also when it can't answer.
fn ask(m: &ICoreWebView2CookieManager, f: impl FnOnce(Option<ICoreWebView2CookieList>) + 'static) {
    let f = Rc::new(Cell::new(Some(f)));
    let g = f.clone();
    let done = once!(GetCookiesCompletedHandler, |_, l| {
        if let Some(f) = g.take() {
            f(l);
        }
    });
    if unsafe { m.GetCookies(w!(""), done) }.is_err()
        && let Some(f) = f.take()
    {
        f(None);
    }
}

fn describe(l: &ICoreWebView2CookieList) -> windows::core::Result<Vec<Value>> {
    let mut out = vec![];
    let mut n = 0;
    unsafe {
        l.Count(&mut n)?;
        for i in 0..n {
            let c = l.GetValueAtIndex(i)?;
            if !get_bool(|b| c.IsSession(b)) {
                continue;
            }
            let mut same = COREWEBVIEW2_COOKIE_SAME_SITE_KIND_LAX;
            c.SameSite(&mut same)?;
            out.push(json!([
                get_str(|p| c.Name(p)), get_str(|p| c.Value(p)), get_str(|p| c.Domain(p)), get_str(|p| c.Path(p)),
                get_bool(|b| c.IsSecure(b)), get_bool(|b| c.IsHttpOnly(b)), same.0
            ]));
        }
    }
    Ok(out)
}

pub fn keep(p: &Rc<Profile>, web: &ICoreWebView2, then: impl FnOnce() + 'static) {
    if !app().set.borrow().restore {
        forget(p);
        return then();
    }
    let Some(m) = manager(web).filter(|_| p.cookies.state.get() == State::Ready) else { return then() };
    let p = p.clone();
    ask(&m, move |l| {
        if let Some(Ok(list)) = l.map(|l| describe(&l)) {
            let text = Value::from(list).to_string();
            if *p.cookies.text.borrow() != text
                && let Some(sealed) = crypt(text.as_bytes(), true)
                && write_all(&file(&p), &sealed)
            {
                p.cookies.text.replace(text);
            }
        }
        then();
    });
}

/// Hands the kept cookies to the engine before the profile's first page goes anywhere.
pub fn restore(t: &Tab, then: impl FnOnce() + 'static) {
    let Some(p) = profile_of(t) else { return then() };
    let k = &p.cookies;
    if k.state.get() != State::Restoring && last_page(t).is_some() {
        k.state.set(State::Gone); // with no page open the engine had closed
    }
    if k.state.get() == State::Ready {
        return then();
    }
    k.waiting.borrow_mut().push(Box::new(then));
    if k.state.replace(State::Restoring) == State::Restoring {
        return;
    }
    let q = p.clone();
    let done = move || {
        q.cookies.state.set(State::Ready);
        for f in q.cookies.waiting.take() {
            f();
        }
    };
    let list = || -> Option<Vec<Value>> { serde_json::from_slice(&crypt(&std::fs::read(file(&p)).ok()?, false)?).ok() };
    let Some(m) = t.web().and_then(|w| manager(&w)) else { return done() };
    let Some(list) = list().filter(|_| app().set.borrow().restore) else { return done() };
    for c in &list {
        let s = |i: usize| HSTRING::from(c[i].as_str().unwrap_or_default());
        let yes = |i: usize| c[i].as_bool().unwrap_or_default();
        unsafe {
            let Ok(n) = m.CreateCookie(&s(0), &s(1), &s(2), &s(3)) else { continue };
            let _ = n.SetIsSecure(yes(4));
            let _ = n.SetIsHttpOnly(yes(5));
            let _ = n.SetSameSite(COREWEBVIEW2_COOKIE_SAME_SITE_KIND(c[6].as_i64().unwrap_or(1) as i32));
            let _ = m.AddOrUpdateCookie(&n);
        }
    }
    // The engine doesn't say when it has them, but it answers in order.
    ask(&m, move |_| done());
}

pub fn forget(p: &Profile) {
    let _ = std::fs::remove_file(file(p));
    p.cookies.text.take();
}

/// Every half minute while Feather is in front, called every five seconds.
pub fn tick() {
    thread_local!(static N: Cell<u32> = const { Cell::new(0) });
    let a = app();
    if a.quitting.get() || a.window(unsafe { GetForegroundWindow() }).is_none() {
        return;
    }
    if N.with(|n| n.replace(n.get() + 1)) % 6 == 5 {
        for p in a.profiles.borrow().clone() {
            if let Some(web) = page_of(&p, 0) {
                keep(&p, &web, || {});
            }
        }
    }
}

/// Before Feather closes. `then` runs once, after a second at the latest.
pub fn keep_all(then: impl FnOnce() + 'static) {
    let all: Vec<_> = app().profiles.borrow().iter().filter_map(|p| Some((p.clone(), page_of(p, 0)?))).collect();
    let left = Rc::new(Cell::new(all.len() + 1));
    let then = Rc::new(Cell::new(Some(then)));
    let end = move || {
        if let Some(f) = then.take() {
            f();
        }
    };
    let late = end.clone();
    let one = move || {
        left.set(left.get() - 1);
        if left.get() == 0 {
            post(end.clone());
        }
    };
    for (p, web) in all {
        keep(&p, &web, one.clone());
    }
    one();
    later(1000, late);
}
