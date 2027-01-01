//! The ad blocker.
//!
//! Feather hands the engine a set of rules once (see tools/adblock.py), as a built-in extension without any script. The
//! engine checks each request against them itself, so no page waits for Feather and nothing runs per tab. A site where
//! ads are allowed is one more rule, so changing that list makes a fresh copy of the extension.
use std::path::Path;
use std::rc::Rc;
use std::time::{Duration, Instant};

use serde_json::{Value, json};
use webview2_com::Microsoft::Web::WebView2::Win32::*;
use windows::core::{HSTRING, Interface};

use crate::app::*;
use crate::extensions::{engine_list, hold_hidden_view, with_hidden_view, with_profile};
use crate::tabs::{self, Tab};
use crate::util::*;
use crate::window::Window;
use crate::{crx, once};

const ID: &str = "bdnjkigmnmagdlpihemnhofppiffabpa"; // from the key in its manifest
const RULES: &[u8] = include_bytes!("../../shared/adblock.zip");

fn site(url: &str) -> String {
    let h = url_host(url);
    h.strip_prefix("www.").unwrap_or(&h).into()
}
fn covers(entry: &str, host: &str) -> bool {
    host.strip_suffix(entry).is_some_and(|r| r.is_empty() || r.ends_with('.'))
}
/// Whether the person allows ads on this page's site.
pub fn allowed(url: &str) -> bool {
    let h = site(url);
    app().set.borrow().ads_allowed.iter().any(|s| covers(s, &h))
}

/// The folder name of the copy that fits the settings.
fn copy_name(sites: &[String]) -> String {
    sha256(format!("{VERSION}{} {}", RULES.len(), sites.join(" ")).as_bytes())[..8].iter().map(|b| format!("{b:02x}")).collect()
}

fn unpack(to: &Path, sites: &[String]) -> Option<()> {
    crx::unzip(RULES, to).ok()?;
    if sites.is_empty() {
        return Some(());
    }
    let rules = json!([
        {"id": 1, "priority": 9, "action": {"type": "allowAllRequests"}, "condition": {"requestDomains": sites, "resourceTypes": ["main_frame"]}},
        {"id": 2, "priority": 9, "action": {"type": "allow"}, "condition": {"initiatorDomains": sites}},
    ]);
    let file = to.join("manifest.json");
    let mut m = load_json(&file)?;
    m["content_scripts"][0]["exclude_matches"] = sites.iter().map(|s| Value::from(format!("*://*.{s}/*"))).collect();
    (save_json(&to.join("sites.json"), &rules) && save_json(&file, &m)).then_some(())
}

fn tidy(root: &Path, keep: &str) {
    list_dir(root, true).iter().filter(|d| *d != keep).for_each(|d| remove_tree(&root.join(d)));
}

/// The engine drops the connections of a profile when it takes in rules, and a page that's on its way then fails. So a new
/// tab waits for the rules, and the rules wait until nothing is loading, for ten seconds at most (one, when the person has
/// just switched it). A page that fails all the same is asked for again.
fn when_quiet(profile: String, tries: u32, f: impl FnOnce() + 'static) {
    let busy = |t: &Rc<Tab>| t.has_page() && !t.own.get() && t.loading.get() && t.navigation.get() != 0 && t.win().is_some_and(|w| !w.incognito && w.profile.id == profile);
    if tries == 0 || !app().tabs().iter().any(busy) {
        f();
    } else {
        later(250, move || when_quiet(profile, tries - 1, f));
    }
}
fn ready(p: &Profile) {
    for f in p.ad_waiting.take().unwrap_or_default() {
        f();
    }
}
/// Runs `f` once a tab may load its page, after five seconds at most.
pub fn when_ready(t: &Rc<Tab>, f: impl FnOnce() + 'static) {
    let w = t.win().filter(|w| !t.own.get() && !w.incognito);
    let Some(p) = w.map(|w| w.profile.clone()).filter(|p| p.ad_waiting.borrow().is_some()) else { return f() };
    let first = p.ad_waiting.borrow_mut().as_mut().is_some_and(|l| {
        l.push(Box::new(f));
        l.len() == 1
    });
    if first {
        later(5000, move || ready(&p));
    }
}
/// For a page that failed. False if it's not the ad blocker's fault.
pub fn ask_again(t: &Rc<Tab>, w: &Window, why: i32) -> bool {
    let until = w.profile.ad_until.get();
    if t.own.get() || w.incognito || until.is_none_or(|u| Instant::now() > u) || !t.going.borrow().starts_with("http") {
        return false;
    }
    log(&format!("a page failed while the ad blocker was added ({why}); asking for it again"));
    let (t, n) = (t.clone(), t.navigation.get());
    later(400, move || {
        if let Some(web) = t.web().filter(|_| t.navigation.get() == n) {
            t.own_navigation.set(true);
            let _ = unsafe { web.Navigate(&HSTRING::from(&*t.going.borrow())) };
        }
    });
    true
}

/// Makes the engine's side of a profile fit the settings. `done` runs when it does, or can't.
pub fn sync(p: &Rc<Profile>, patience: u32, then: impl FnOnce() + 'static) {
    let job = p.ad_job.get() + 1;
    p.ad_job.set(job);
    p.ad_waiting.borrow_mut().get_or_insert_default();
    let q = p.clone();
    let done = move || {
        if q.ad_job.get() == job {
            ready(&q); // else a newer change is on its way
        }
        then();
    };
    let (on, sites) = {
        let s = app().set.borrow();
        (s.adblock, s.ads_allowed.clone())
    };
    let root = p.dir.join("AdBlock");
    let q = p.clone();
    with_profile(p, move |engine| {
        engine_list(engine, move |_, l| {
            let have = l.into_iter().find(|(id, _)| id == ID);
            if !on {
                let end = move || {
                    tidy(&root, "");
                    done();
                };
                return match have {
                    Some((_, x)) => drop(unsafe { x.Remove(once!(BrowserExtensionRemoveCompletedHandler, |_| { end() })) }),
                    None => end(),
                };
            }
            let name = copy_name(&sites);
            let dir = root.join(&name);
            if have.is_some() && dir.join("manifest.json").exists() {
                return done();
            }
            let to = dir.clone();
            background(move || unpack(&to, &sites).is_some(), move |ok| {
                if !ok {
                    log("the ad blocker couldn't be unpacked");
                    remove_tree(&dir);
                }
                when_quiet(q.id.clone(), patience, move || {
                    if !ok || q.ad_job.get() != job {
                        return done(); // or the settings changed again meanwhile
                    }
                    let pid = q.id.clone();
                    let begun = Instant::now();
                    q.ad_until.set(Some(Instant::now() + Duration::from_secs(30)));
                    with_hidden_view(&q, move |engine| {
                        let Some(p7) = engine.and_then(|e| e.cast::<ICoreWebView2Profile7>().ok()) else { return done() };
                        let path = HSTRING::from(dir.as_os_str());
                        let over = hold_hidden_view(&pid);
                        let added = once!(ProfileAddBrowserExtensionCompletedHandler, |r, _| {
                            over();
                            match r {
                                Ok(()) => {
                                    tidy(&root, &name);
                                    log(&format!("the ad blocker's rules went in, in {} ms", begun.elapsed().as_millis()));
                                }
                                Err(e) => {
                                    log(&format!("the ad blocker wasn't accepted: 0x{:08x}", e.code().0));
                                    remove_tree(&dir);
                                }
                            }
                            if let Some(p) = app().profile(&pid) {
                                p.ad_until.set(Some(Instant::now() + Duration::from_secs(3)));
                            }
                            done();
                        });
                        let _ = unsafe { p7.AddBrowserExtension(&path, added) };
                    });
                });
            });
        });
    });
}
/// After a change in the settings. A profile that hasn't been used yet gets it when it starts.
pub fn sync_all() {
    let l = app().profiles.borrow().clone();
    l.iter().filter(|p| p.synced.get()).for_each(|p| sync(p, 40, || {}));
}

/// Allows ads on a page's site, or blocks them there again, and loads the page again.
pub fn switch(t: &Rc<Tab>) {
    let Some(w) = t.win().filter(|w| !w.incognito) else { return };
    let url = t.url();
    let site = site(&url);
    if site.is_empty() {
        return;
    }
    let allow = !allowed(&url);
    {
        let mut s = app().set.borrow_mut();
        if allow { s.ads_allowed.push(site.clone()) } else { s.ads_allowed.retain(|e| !covers(e, &site)) }
        s.save();
    }
    app().refresh();
    w.toast(&format!("Ads are {} on {site} now.", if allow { "allowed" } else { "blocked" }));
    let l = app().profiles.borrow().clone();
    l.iter().filter(|p| p.synced.get() && p.id != w.profile.id).for_each(|p| sync(p, 40, || {}));
    let t = t.clone();
    sync(&w.profile, 4, move || tabs::reload(&t, false));
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn a_site_covers_its_subdomains() {
        assert!(covers("example.com", "example.com") && covers("example.com", "news.example.com"));
        assert!(!covers("example.com", "myexample.com") && !covers("news.example.com", "example.com"));
    }
}
