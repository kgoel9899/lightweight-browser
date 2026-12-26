//! The memory manager: puts background tabs to sleep, frees the ones that have rested long enough, and keeps
//! the whole browser under a budget.
use std::rc::Rc;

use serde_json::Value;
use webview2_com::Microsoft::Web::WebView2::Win32::*;
use windows::Win32::Foundation::CloseHandle;
use windows::Win32::System::Diagnostics::ToolHelp::*;
use windows::Win32::System::ProcessStatus::*;
use windows::Win32::System::SystemInformation::*;
use windows::Win32::System::Threading::{GetCurrentProcessId, OpenProcess, PROCESS_QUERY_LIMITED_INFORMATION};
use windows::Win32::UI::WindowsAndMessaging::IsIconic;
use windows::core::{Interface, w};

use crate::app::app;
use crate::once;
use crate::tabs::{Tab, TabState, page_history};
use crate::util::*;

/// Notes what must survive if the page is closed (how far it was scrolled) and whether something has been typed
/// into it, because such a tab is never closed by us.
fn check(t: &Rc<Tab>, then: impl FnOnce(&Rc<Tab>) + 'static) {
    const JS: windows::core::PCWSTR = w!(
        "(()=>{let d=0;try{for(const e of document.querySelectorAll('input,textarea,select')){\
         if(e.type==='password'&&e.value){d=1;break}\
         if(['hidden','submit','button','reset','image','search'].includes(e.type)||e.disabled||e.readOnly)continue;\
         if(e.type==='checkbox'||e.type==='radio'){if(e.checked!==e.defaultChecked){d=1;break}continue}\
         if(e.type==='file'){if(e.files.length){d=1;break}continue}\
         if(e.tagName==='SELECT')continue;\
         if(e.value!==e.defaultValue&&e.value.trim()){d=1;break}}\
         if(!d&&navigator.userActivation&&navigator.userActivation.hasBeenActive)\
         for(const e of document.querySelectorAll('[contenteditable]:not([contenteditable=false])'))\
         if(e.textContent.trim()&&e.contains(getSelection().anchorNode)){d=1;break}}catch(e){}\
         return [d,Math.round(scrollY)]})()"
    );
    let Some(web) = t.web() else { return };
    let id = t.id;
    let done = once!(ExecuteScriptCompletedHandler, |_, text| {
        let Some(t) = app().tab(id).filter(|t| !t.fronts()) else { return Ok(()) };
        if let Ok(Value::Array(v)) = serde_json::from_str(&text) {
            if let [d, y] = v.as_slice() {
                t.dirty.set(d.as_i64() != Some(0));
                t.scroll.set(y.as_i64().unwrap_or(0));
            }
        }
        t.checked.set(true);
        then(&t);
    });
    let _ = unsafe { web.ExecuteScript(JS, done) };
}

/// Tabs that are left alone: in front, playing sound, on a call, loading, or on the person's own list.
fn protected(t: &Tab) -> bool {
    if t.fronts() || t.audible.get() || t.uses_camera.get() || t.loading.get() {
        return true;
    }
    let h = url_host(&t.url.borrow());
    app().set.borrow().never_sleep.iter().any(|n| h == *n || h.strip_suffix(n.as_str()).is_some_and(|r| r.ends_with('.')))
}

/// Freezes a page: it uses no processor time and hands most of its memory back.
pub fn sleep(t: &Rc<Tab>) {
    if t.state.get() != TabState::Live || protected(t) {
        return;
    }
    check(t, |t| {
        if t.state.get() != TabState::Live || protected(t) {
            return;
        }
        let Some(web) = t.web_as::<ICoreWebView2_3>() else { return };
        let id = t.id;
        let done = once!(TrySuspendCompletedHandler, |_, ok| {
            if let Some(t) = app().tab(id).filter(|t| ok && t.state.get() == TabState::Live && !t.fronts()) {
                t.state.set(TabState::Asleep);
                if let Some(w) = t.win() {
                    w.redraw(false);
                }
            }
        });
        let _ = unsafe { web.TrySuspend(done) };
    });
}

/// Closes a background tab's page and keeps the tab: it opens again, at the same place, when it's picked.
pub fn free(t: &Rc<Tab>, force: bool) {
    let Some(w) = t.win().filter(|_| matches!(t.state.get(), TabState::Live | TabState::Asleep) && t.has_page()) else { return };
    // An incognito window's cookies live only as long as its pages, so those are only put to sleep.
    if w.incognito || w.popup {
        return sleep(t);
    }
    if t.fronts() || (!force && protected(t)) {
        return;
    }
    let finish = move |t: &Rc<Tab>| {
        let Some(web) = t.web().filter(|_| force || !t.dirty.get()) else { return };
        let id = t.id;
        page_history(&web, move |back, forward| {
            let Some(t) = app().tab(id).filter(|t| !t.fronts() && (force || !protected(t))) else { return };
            {
                // What was saved from an earlier life of this tab lies further back.
                let mut b = t.back.borrow_mut();
                b.extend(back);
                let extra = b.len().saturating_sub(50);
                b.drain(..extra);
            }
            if !forward.is_empty() {
                t.forward.replace(forward.into_iter().rev().collect());
            }
            t.free();
        });
    };
    if t.checked.get() { finish(t) } else { check(t, finish) }
}

pub fn free_background() -> usize {
    let l: Vec<_> = app().tabs().into_iter().filter(|t| t.has_page() && !t.fronts()).collect();
    l.iter().for_each(|t| free(t, false));
    l.len()
}

/// The same number Task Manager shows (private working set). Older Windows only has the committed size.
fn private_bytes(pid: u32) -> usize {
    unsafe {
        let Ok(h) = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, false, pid) else { return 0 };
        let mut m = PROCESS_MEMORY_COUNTERS_EX2::default();
        let size = size_of_val(&m) as u32;
        m.cb = size;
        let mut r = 0;
        if K32GetProcessMemoryInfo(h, &mut m as *mut _ as *mut PROCESS_MEMORY_COUNTERS, size).as_bool() {
            r = m.PrivateWorkingSetSize;
        }
        if r == 0 {
            let mut e = PROCESS_MEMORY_COUNTERS_EX::default();
            let size = size_of_val(&e) as u32;
            if K32GetProcessMemoryInfo(h, &mut e as *mut _ as *mut PROCESS_MEMORY_COUNTERS, size).as_bool() {
                r = e.PrivateUsage.max(e.PagefileUsage).min(e.WorkingSetSize);
            }
        }
        let _ = CloseHandle(h);
        r
    }
}

/// The browser and every engine process it started, in MB.
pub fn measure_mb() -> usize {
    let mut sum = private_bytes(unsafe { GetCurrentProcessId() });
    let list = app().env().and_then(|e| unsafe { e.cast::<ICoreWebView2Environment8>().and_then(|e| e.GetProcessInfos()) }.ok());
    if let Some(l) = list {
        unsafe {
            let mut n = 0;
            let _ = l.Count(&mut n);
            for i in 0..n {
                let mut pid = 0;
                if l.GetValueAtIndex(i).and_then(|p| p.ProcessId(&mut pid)).is_ok() {
                    sum += private_bytes(pid as u32);
                }
            }
        }
    }
    sum >> 20
}

/// What Google Chrome is using right now: how many processes, and MB.
pub fn chrome_mb() -> (usize, usize) {
    let (mut n, mut sum) = (0, 0);
    unsafe {
        let Ok(s) = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0) else { return (0, 0) };
        let mut e = PROCESSENTRY32W { dwSize: size_of::<PROCESSENTRY32W>() as u32, ..Default::default() };
        let mut more = Process32FirstW(s, &mut e).is_ok();
        while more {
            if narrow(&e.szExeFile).eq_ignore_ascii_case("chrome.exe") {
                n += 1;
                sum += private_bytes(e.th32ProcessID);
            }
            more = Process32NextW(s, &mut e).is_ok();
        }
        let _ = CloseHandle(s);
    }
    (n, sum >> 20)
}

fn pc_memory() -> MEMORYSTATUSEX {
    let mut m = MEMORYSTATUSEX { dwLength: size_of::<MEMORYSTATUSEX>() as u32, ..Default::default() };
    let _ = unsafe { GlobalMemoryStatusEx(&mut m) };
    m
}
fn budget_mb(pc: &MEMORYSTATUSEX) -> usize {
    match app().set.borrow().budget_mb {
        0 => ((pc.ullTotalPhys >> 20) as usize / 5).clamp(700, 2048), // a fifth of the PC's memory
        mb => mb as usize,
    }
}

/// Runs every few seconds.
pub fn tick() {
    let a = app();
    let now = unsafe { GetTickCount64() };
    let (sleep_after, discard_after, show) = {
        let s = a.set.borrow();
        (s.sleep_after as u64, s.discard_after as u64 * 60, s.show_memory)
    };
    let (mut idle, mut any) = (vec![], false);
    for t in a.tabs().into_iter().filter(|t| t.has_page()) {
        any = true;
        if t.hidden_since.get() == 0 {
            continue;
        }
        let rest = now.saturating_sub(t.hidden_since.get()) / 1000;
        if t.state.get() == TabState::Live && rest >= sleep_after {
            sleep(&t);
        }
        if discard_after > 0 && rest >= discard_after {
            free(&t, false);
        } else if rest > 10 && t.win().is_some_and(|w| !w.incognito) {
            idle.push(t);
        }
    }
    if !any && a.memory_mb.get() == 0 {
        return;
    }
    let mb = measure_mb();
    if a.memory_mb.replace(mb) != mb && show {
        // Its width changes with the number, so the address box may have to move.
        for w in a.windows() {
            if !w.popup && !unsafe { IsIconic(w.hwnd()) }.as_bool() {
                w.layout();
                w.redraw(false);
            }
        }
    }
    let pc = pc_memory();
    if mb > budget_mb(&pc) || pc.dwMemoryLoad >= 92 {
        // Over the limit, or the PC itself is short of memory: the two that have rested longest go.
        idle.sort_by_key(|t| t.hidden_since.get());
        idle.iter().filter(|t| !protected(t) && !(t.checked.get() && t.dirty.get())).take(2).for_each(|t| free(t, false));
    }
}
