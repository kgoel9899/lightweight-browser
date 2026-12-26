//! Text, web addresses, files, time, and the few Windows services the rest is built on.
use std::ffi::c_void;
use std::path::{Path, PathBuf};
use std::time::{SystemTime, UNIX_EPOCH};

use serde_json::Value;
use windows::Win32::Networking::WinHttp::*;
use windows::Win32::Security::Cryptography::*;
use windows::Win32::System::Com::CoTaskMemFree;
use windows::Win32::UI::Shell::{FOLDERID_LocalAppData, KF_FLAG_DEFAULT, SHGetKnownFolderPath};
use windows::core::{GUID, PCWSTR, PWSTR};

// ---------------------------------------------------------------- text

/// A UTF-16 copy that ends in a zero, for Windows calls.
pub fn wide(s: &str) -> Vec<u16> {
    s.encode_utf16().chain(Some(0)).collect()
}
/// Reads a buffer up to its first zero.
pub fn narrow(b: &[u16]) -> String {
    String::from_utf16_lossy(&b[..b.iter().position(|&c| c == 0).unwrap_or(b.len())])
}
/// Takes ownership of a string the engine or the shell allocated for us.
pub fn take(p: PWSTR) -> String {
    if p.is_null() {
        return String::new();
    }
    unsafe {
        let s = String::from_utf16_lossy(p.as_wide());
        CoTaskMemFree(Some(p.0 as *const c_void));
        s
    }
}
/// Calls a getter that fills in a string: `get_str(|p| web.Source(p))`.
pub fn get_str(f: impl FnOnce(*mut PWSTR) -> windows::core::Result<()>) -> String {
    let mut p = PWSTR::null();
    let ok = f(&mut p).is_ok();
    let s = take(p);
    if ok { s } else { String::new() }
}
pub fn get_bool(f: impl FnOnce(*mut windows::core::BOOL) -> windows::core::Result<()>) -> bool {
    let mut b = windows::core::BOOL(0);
    f(&mut b).is_ok() && b.as_bool()
}
/// The first `n` characters.
pub fn clip(s: &str, n: usize) -> String {
    s.chars().take(n).collect()
}
pub fn first_upper(s: &str) -> String {
    s.chars().next().map(|c| c.to_uppercase().collect()).unwrap_or_default()
}

/// Reading JSON without checking every step: a missing key is an empty value.
pub trait Json {
    fn str(&self, key: &str) -> String;
    fn int(&self, key: &str, or: i64) -> i64;
    fn truth(&self, key: &str, or: bool) -> bool;
    fn list(&self, key: &str) -> &[Value];
}
impl Json for Value {
    fn str(&self, key: &str) -> String {
        self[key].as_str().unwrap_or_default().to_string()
    }
    fn int(&self, key: &str, or: i64) -> i64 {
        self[key].as_i64().or_else(|| self[key].as_f64().map(|v| v as i64)).unwrap_or(or)
    }
    fn truth(&self, key: &str, or: bool) -> bool {
        self[key].as_bool().unwrap_or(or)
    }
    fn list(&self, key: &str) -> &[Value] {
        self[key].as_array().map(Vec::as_slice).unwrap_or(&[])
    }
}

// ---------------------------------------------------------------- web addresses

pub fn url_encode(s: &str) -> String {
    let mut r = String::with_capacity(s.len());
    for b in s.bytes() {
        if b.is_ascii_alphanumeric() || b"-_.~".contains(&b) {
            r.push(b as char);
        } else {
            r.push_str(&format!("%{b:02X}"));
        }
    }
    r
}

/// Lower case, without the colon; empty when there is none.
pub fn url_scheme(url: &str) -> String {
    match url.split_once(':') {
        Some((s, _)) if s.starts_with(|c: char| c.is_ascii_alphabetic()) && s.chars().all(|c| c.is_ascii_alphanumeric() || "+-.".contains(c)) => s.to_ascii_lowercase(),
        _ => String::new(),
    }
}

/// Lower case, without the port.
pub fn url_host(url: &str) -> String {
    let Some((_, rest)) = url.split_once("://") else { return String::new() };
    let h = &rest[..rest.find(['/', '?', '#']).unwrap_or(rest.len())];
    let h = h.rsplit('@').next().unwrap_or("");
    let end = if h.starts_with('[') { h.find(']').map_or(h.len(), |i| i + 1) } else { h.find(':').unwrap_or(h.len()) };
    h[..end].to_lowercase()
}

fn known_scheme(s: &str) -> bool {
    ["http", "https", "file", "about", "data", "blob", "view-source", "edge", "chrome", "feather", "chrome-extension", "ftp", "mailto"].contains(&s)
}
fn is_drive_path(t: &str) -> bool {
    let b = t.as_bytes();
    b.len() > 2 && b[0].is_ascii_alphabetic() && b[1] == b':' && (b[2] == b'\\' || b[2] == b'/')
}
fn is_ipv4(h: &str) -> bool {
    h.parse::<std::net::Ipv4Addr>().is_ok()
}
fn is_local(h: &str) -> bool {
    h == "localhost" || h.ends_with(".localhost") || is_ipv4(h)
}

/// What Chrome would open rather than search for.
pub fn looks_like_url(typed: &str) -> bool {
    let t = typed.trim();
    if t.is_empty() {
        return false;
    }
    let sch = url_scheme(t);
    if known_scheme(&sch) && (!t.contains(' ') || sch == "file" || sch == "data") {
        return true;
    }
    if is_drive_path(t) || t.starts_with("\\\\") {
        return true;
    }
    if t.contains([' ', '\t']) {
        return false;
    }
    let e = t.find(['/', '?', '#']);
    let mut h = t[..e.unwrap_or(t.len())].to_lowercase();
    let mut port = false;
    if !h.contains(']') {
        if let Some(c) = h.rfind(':') {
            if h[c + 1..].is_empty() || !h[c + 1..].bytes().all(|b| b.is_ascii_digit()) {
                return false;
            }
            h.truncate(c);
            port = true;
        }
    }
    if is_local(&h) || (h.len() > 2 && h.starts_with('[') && h.ends_with(']')) {
        return true;
    }
    if h.contains('@') {
        return false;
    }
    let Some(dot) = h.rfind('.') else {
        return port || (!h.is_empty() && e.is_some_and(|e| t[e..] == *"/"));
    };
    let top = &h[dot + 1..];
    // Needs a last part of two letters or more; "3.14" and "v1.2" are searches.
    dot > 0
        && top.chars().count() >= 2
        && !h.contains("..")
        && (top.starts_with("xn--") || !top.contains(|c: char| c.is_ascii_digit()))
        && h.chars().all(|c| c.is_alphanumeric() || ".-_".contains(c))
}

/// Adds https:// where it is needed. Empty when it isn't an address.
pub fn fix_url(typed: &str) -> String {
    let t = typed.trim();
    if !looks_like_url(t) {
        return String::new();
    }
    let sch = url_scheme(t);
    if sch == "chrome" && t.contains("://") {
        let rest = &t[9..];
        let h = rest.trim_end_matches('/').to_lowercase();
        if h == "newtab" {
            return "feather://newtab".into();
        }
        for k in ["settings", "history", "bookmarks", "extensions", "downloads"] {
            if h.starts_with(k) {
                return format!("feather://{k}");
            }
        }
        return format!("edge://{rest}");
    }
    if known_scheme(&sch) {
        return t.to_string();
    }
    if is_drive_path(t) || t.starts_with("\\\\") {
        let p = t.replace('\\', "/").replace('%', "%25").replace(' ', "%20").replace('#', "%23").replace('?', "%3F");
        return if p.starts_with("//") { format!("file:{p}") } else { format!("file:///{p}") };
    }
    let h = t[..t.find([':', '/', '?', '#']).unwrap_or(t.len())].to_lowercase();
    let plain = is_local(&h) || !h.contains('.');
    format!("{}{t}", if plain { "http://" } else { "https://" })
}

/// As the address bar shows it when it isn't being edited.
pub fn pretty_url(url: &str) -> String {
    let Some(mut u) = url.strip_prefix("https://").or_else(|| url.strip_prefix("http://")) else { return url.to_string() };
    if let Some(r) = u.strip_prefix("www.") {
        if r.contains('.') {
            u = r;
        }
    }
    if u.find('/') == Some(u.len().wrapping_sub(1)) {
        u = &u[..u.len() - 1];
    }
    u.to_string()
}

// ---------------------------------------------------------------- files

/// Writes through a temporary file, so a file is never left half written.
pub fn write_all(path: &Path, data: &[u8]) -> bool {
    use std::io::Write;
    let mut tmp = path.as_os_str().to_owned();
    tmp.push(".tmp");
    let tmp = PathBuf::from(tmp);
    let ok = std::fs::File::create(&tmp).and_then(|mut f| f.write_all(data).and_then(|_| f.sync_all())).and_then(|_| std::fs::rename(&tmp, path)).is_ok();
    if !ok {
        let _ = std::fs::remove_file(&tmp);
    }
    ok
}
pub fn load_json(path: &Path) -> Option<Value> {
    let b = std::fs::read(path).ok()?;
    serde_json::from_slice(b.strip_prefix(b"\xef\xbb\xbf").unwrap_or(&b)).ok()
}
pub fn save_json(path: &Path, v: &Value) -> bool {
    serde_json::to_vec_pretty(v).is_ok_and(|b| write_all(path, &b))
}
/// The names in a folder, sorted; only folders or only files.
pub fn list_dir(dir: &Path, dirs: bool) -> Vec<String> {
    let mut v: Vec<String> = std::fs::read_dir(dir)
        .into_iter()
        .flatten()
        .flatten()
        .filter(|e| e.file_type().is_ok_and(|t| t.is_dir() == dirs))
        .filter_map(|e| e.file_name().into_string().ok())
        .collect();
    v.sort();
    v
}
pub fn known_folder(id: &GUID) -> PathBuf {
    unsafe { SHGetKnownFolderPath(id, KF_FLAG_DEFAULT, None) }.map(|p| PathBuf::from(take(p))).unwrap_or_default()
}
pub fn local_app_data() -> PathBuf {
    known_folder(&FOLDERID_LocalAppData)
}
pub fn path_str(p: &Path) -> String {
    p.to_string_lossy().into_owned()
}

// ---------------------------------------------------------------- time, hashes, the network

/// Seconds since 1970.
pub fn now() -> f64 {
    SystemTime::now().duration_since(UNIX_EPOCH).map(|d| d.as_millis() as f64 / 1000.0).unwrap_or(0.0)
}

pub fn sha256(data: &[u8]) -> [u8; 32] {
    let mut out = [0u8; 32];
    let _ = unsafe { BCryptHash(BCRYPT_SHA256_ALG_HANDLE, None, data, &mut out) };
    out
}

/// Fetches an https address. Waits for the answer, so it is only called from a worker thread.
pub fn http_get(url: &str, max: usize) -> Option<Vec<u8>> {
    struct Handle(*mut c_void);
    impl Drop for Handle {
        fn drop(&mut self) {
            if !self.0.is_null() {
                let _ = unsafe { WinHttpCloseHandle(self.0) };
            }
        }
    }
    let open = |h: *mut c_void| if h.is_null() { None } else { Some(Handle(h)) };
    let rest = url.strip_prefix("https://")?;
    let (host, path) = rest.split_once('/').unwrap_or((rest, ""));
    let (host, path) = (wide(host), wide(&format!("/{path}")));
    unsafe {
        let s = open(WinHttpOpen(windows::core::w!("Feather"), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, None, None, 0))?;
        let _ = WinHttpSetTimeouts(s.0, 10_000, 10_000, 15_000, 30_000);
        let c = open(WinHttpConnect(s.0, PCWSTR(host.as_ptr()), 443, 0))?;
        let r = open(WinHttpOpenRequest(c.0, windows::core::w!("GET"), PCWSTR(path.as_ptr()), None, None, std::ptr::null(), WINHTTP_FLAG_SECURE))?;
        WinHttpSendRequest(r.0, None, None, 0, 0, 0).ok()?;
        WinHttpReceiveResponse(r.0, std::ptr::null_mut()).ok()?;
        let (mut code, mut n) = (0u32, 4u32);
        WinHttpQueryHeaders(r.0, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, None, Some(&mut code as *mut u32 as *mut c_void), &mut n, std::ptr::null_mut()).ok()?;
        if code != 200 {
            return None;
        }
        let mut body = Vec::new();
        loop {
            let mut avail = 0;
            WinHttpQueryDataAvailable(r.0, &mut avail).ok()?;
            if avail == 0 {
                return Some(body);
            }
            if body.len() + avail as usize > max {
                return None;
            }
            let at = body.len();
            body.resize(at + avail as usize, 0);
            let mut got = 0;
            WinHttpReadData(r.0, body[at..].as_mut_ptr() as *mut c_void, avail, &mut got).ok()?;
            body.truncate(at + got as usize);
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn addresses_and_searches() {
        for t in ["github.com", "localhost:8123/a", "10.0.0.1", "https://x.y", "C:\\a b.html", "site.co.in/path?q=1", "intranet/", "[::1]"] {
            assert!(looks_like_url(t), "{t}");
        }
        for t in ["3.14", "v1.2", "how to cook", "node.js tutorial", "a@b.com", "c++", "what?", "..", "foo.x"] {
            assert!(!looks_like_url(t), "{t}");
        }
    }
    #[test]
    fn fixing() {
        assert_eq!(fix_url("github.com"), "https://github.com");
        assert_eq!(fix_url("localhost:8123/a.html"), "http://localhost:8123/a.html");
        assert_eq!(fix_url("chrome://settings/privacy"), "feather://settings");
        assert_eq!(fix_url("chrome://flags"), "edge://flags");
        assert_eq!(fix_url("C:\\my files\\a#1.html"), "file:///C:/my%20files/a%231.html");
        assert_eq!(fix_url("two words"), "");
    }
    #[test]
    fn parts_of_an_address() {
        assert_eq!(pretty_url("https://www.example.com/"), "example.com");
        assert_eq!(pretty_url("http://a.b/c/"), "a.b/c/");
        assert_eq!(url_host("https://me@Example.com:81/x"), "example.com");
        assert_eq!(url_host("http://[::1]:80/"), "[::1]");
        assert_eq!(url_scheme("HTTPS://x"), "https");
        assert_eq!(url_encode("a b&ü"), "a%20b%26%C3%BC");
    }
    #[test]
    fn hashing() {
        assert_eq!(sha256(b"abc")[..4], [0xba, 0x78, 0x16, 0xbf]);
    }
}
