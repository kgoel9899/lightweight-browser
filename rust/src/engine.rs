//! Finding and starting the web engine that comes with Windows (Microsoft Edge WebView2).
use std::path::{Path, PathBuf};

use webview2_com::Microsoft::Web::WebView2::Win32::*;
use webview2_com::{CoreWebView2EnvironmentOptions, CreateCoreWebView2EnvironmentCompletedHandler};
use windows::Win32::Foundation::{E_FAIL, ERROR_FILE_NOT_FOUND};
use windows::Win32::System::LibraryLoader::{GetProcAddress, LoadLibraryW};
use windows::Win32::System::Registry::*;
use windows::core::{HRESULT, IUnknown, Interface, PCWSTR, Result, s, w};

use crate::util::{narrow, wide};

/// Adds an event handler: `on!(web, add_HistoryChanged, HistoryChangedEventHandler, |sender, args| { ... })`.
#[macro_export]
macro_rules! on {
    ($obj:expr, $add:ident, $handler:ident, |$a:pat_param, $b:pat_param| $body:block) => {{
        let handler = webview2_com::$handler::create(Box::new(move |$a, $b| { $body; Ok(()) }));
        let mut token = 0i64;
        #[allow(unused_unsafe)]
        let _ = unsafe { $obj.$add(&handler, &mut token) };
    }};
}
/// A handler that is called once: `once!(ExecuteScriptCompletedHandler, |result, text| { ... })`.
#[macro_export]
macro_rules! once {
    ($handler:ident, |$($a:pat_param),+| $body:block) => {
        &webview2_com::$handler::create(Box::new(move |$($a),+| { $body; Ok(()) }))
    };
}

const CLIENT: PCWSTR = w!("Software\\Microsoft\\EdgeUpdate\\ClientState\\{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}");
#[cfg(target_arch = "x86_64")]
const DLL: &str = "EBWebView\\x64\\EmbeddedBrowserWebView.dll";
#[cfg(target_arch = "aarch64")]
const DLL: &str = "EBWebView\\arm64\\EmbeddedBrowserWebView.dll";

/// Where the engine is installed, and its version. Windows keeps both up to date.
fn find() -> Option<(PathBuf, String, i32)> {
    // The same variable Microsoft's own loader honours: a folder with a particular engine in it.
    if let Some(dir) = std::env::var_os("WEBVIEW2_BROWSER_EXECUTABLE_FOLDER").filter(|d| !d.is_empty()) {
        let dll = Path::new(&dir).join(DLL);
        return dll.exists().then(|| (dll, "custom".into(), 1));
    }
    for root in [HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE] {
        let mut b = [0u16; 1024];
        let mut n = size_of_val(&b) as u32;
        let found = unsafe { RegGetValueW(root, CLIENT, w!("EBWebView"), RRF_RT_REG_SZ | RRF_SUBKEY_WOW6432KEY, None, Some(b.as_mut_ptr() as *mut _), Some(&mut n)) };
        if found.is_err() {
            continue;
        }
        let dir = PathBuf::from(narrow(&b));
        let version = dir.file_name().map(|v| v.to_string_lossy().into_owned()).unwrap_or_default();
        let dll = dir.join(DLL);
        if dll.exists() {
            return Some((dll, version, 0));
        }
    }
    None
}
pub fn installed() -> bool {
    find().is_some()
}

/// Starts the engine. `done` runs on this thread later.
pub fn start(data: &Path, args: &str, done: impl FnOnce(Result<ICoreWebView2Environment>) + 'static) -> Result<()> {
    let (dll, _, kind) = find().ok_or(HRESULT::from_win32(ERROR_FILE_NOT_FOUND.0))?;
    let options = CoreWebView2EnvironmentOptions::default();
    unsafe {
        options.set_additional_browser_arguments(args.to_string());
        options.set_target_compatible_browser_version("118.0.2088.41".to_string());
        options.set_are_browser_extensions_enabled(true);
        options.set_enable_tracking_prevention(true);
    }
    let options: ICoreWebView2EnvironmentOptions = options.into();
    let handler: ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler =
        CreateCoreWebView2EnvironmentCompletedHandler::create(Box::new(move |r, env| { done(r.and_then(|_| env.ok_or(E_FAIL.into()))); Ok(()) }));
    type Create = unsafe extern "system" fn(bool, i32, PCWSTR, *mut core::ffi::c_void, *mut core::ffi::c_void) -> HRESULT;
    let (dll, data) = (wide(&dll.to_string_lossy()), wide(&data.to_string_lossy()));
    unsafe {
        let m = LoadLibraryW(PCWSTR(dll.as_ptr()))?;
        let f = GetProcAddress(m, s!("CreateWebViewEnvironmentWithOptionsInternal")).ok_or(E_FAIL)?;
        let f: Create = std::mem::transmute(f);
        f(true, kind, PCWSTR(data.as_ptr()), options.cast::<IUnknown>()?.as_raw(), handler.as_raw()).ok()
    }
}
