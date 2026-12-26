#include "util.h"

#include <bcrypt.h>
#include <shlobj.h>
#include <winhttp.h>
#include <appmodel.h>

#include <algorithm>
#include <cstdarg>

std::string Utf8(const std::wstring& s) {
  if (s.empty()) return "";
  int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0, nullptr, nullptr);
  std::string r(n, 0);
  WideCharToMultiByte(CP_UTF8, 0, s.data(), (int)s.size(), &r[0], n, nullptr, nullptr);
  return r;
}
std::wstring Wide(const std::string& s) {
  if (s.empty()) return L"";
  int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
  std::wstring r(n, 0);
  MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &r[0], n);
  return r;
}
std::wstring Lower(std::wstring s) {
  if (!s.empty()) CharLowerBuffW(&s[0], (DWORD)s.size());
  return s;
}
std::wstring Trim(const std::wstring& s) {
  size_t a = 0, b = s.size();
  while (a < b && iswspace(s[a])) ++a;
  while (b > a && iswspace(s[b - 1])) --b;
  return s.substr(a, b - a);
}
bool Starts(const std::wstring& s, const std::wstring& p) { return s.size() >= p.size() && !s.compare(0, p.size(), p); }
bool Ends(const std::wstring& s, const std::wstring& p) {
  return s.size() >= p.size() && !s.compare(s.size() - p.size(), p.size(), p);
}
std::wstring Fmt(const wchar_t* f, ...) {
  va_list ap;
  va_start(ap, f);
  std::vector<wchar_t> b(2048);
  int n = _vsnwprintf(b.data(), b.size() - 1, f, ap);
  va_end(ap);
  if (n < 0) n = (int)b.size() - 1;
  return std::wstring(b.data(), n);
}
std::wstring Replace(std::wstring s, const std::wstring& from, const std::wstring& to) {
  for (size_t i = 0; (i = s.find(from, i)) != std::wstring::npos; i += to.size()) s.replace(i, from.size(), to);
  return s;
}

std::wstring UrlEncode(const std::wstring& s) {
  static const wchar_t* hex = L"0123456789ABCDEF";
  std::wstring r;
  for (unsigned char c : Utf8(s)) {
    if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || strchr("-_.~", c)) r += (wchar_t)c;
    else { r += L'%'; r += hex[c >> 4]; r += hex[c & 15]; }
  }
  return r;
}

std::wstring UrlScheme(const std::wstring& url) {
  size_t i = url.find(L':');
  if (i == std::wstring::npos || i == 0 || !iswalpha(url[0])) return L"";
  for (size_t k = 0; k < i; ++k)
    if (!(iswalnum(url[k]) || url[k] == L'+' || url[k] == L'-' || url[k] == L'.')) return L"";
  return Lower(url.substr(0, i));
}

std::wstring UrlHost(const std::wstring& url) {
  size_t i = url.find(L"://");
  if (i == std::wstring::npos) return L"";
  i += 3;
  size_t e = url.find_first_of(L"/?#", i);
  std::wstring h = url.substr(i, e == std::wstring::npos ? std::wstring::npos : e - i);
  size_t at = h.rfind(L'@');
  if (at != std::wstring::npos) h = h.substr(at + 1);
  if (!h.empty() && h[0] == L'[') {
    size_t c = h.find(L']');
    return Lower(c == std::wstring::npos ? h : h.substr(0, c + 1));
  }
  size_t c = h.find(L':');
  if (c != std::wstring::npos) h = h.substr(0, c);
  return Lower(h);
}

static bool KnownScheme(const std::wstring& s) {
  static const wchar_t* ok[] = {L"http", L"https", L"file", L"about", L"data", L"blob", L"view-source",
                                L"edge", L"chrome", L"feather", L"chrome-extension", L"ftp", L"mailto"};
  for (auto k : ok) if (s == k) return true;
  return false;
}

static bool IsIPv4(const std::wstring& h) {
  int parts = 0, v = -1;
  for (size_t i = 0; i <= h.size(); ++i) {
    if (i == h.size() || h[i] == L'.') {
      if (v < 0 || v > 255) return false;
      ++parts;
      v = -1;
    } else if (iswdigit(h[i])) v = (v < 0 ? 0 : v) * 10 + (h[i] - L'0');
    else return false;
    if (v > 255) return false;
  }
  return parts == 4;
}

bool LooksLikeUrl(const std::wstring& typed) {
  std::wstring t = Trim(typed);
  if (t.empty()) return false;
  std::wstring sch = UrlScheme(t);
  if (KnownScheme(sch) && t.find(L' ') == std::wstring::npos) return true;
  if (KnownScheme(sch) && (sch == L"file" || sch == L"data")) return true;
  if (t.size() > 2 && iswalpha(t[0]) && t[1] == L':' && (t[2] == L'\\' || t[2] == L'/')) return true;  // C:\...
  if (Starts(t, L"\\\\")) return true;
  if (t.find_first_of(L" \t") != std::wstring::npos) return false;
  size_t e = t.find_first_of(L"/?#");
  std::wstring h = Lower(t.substr(0, e));
  size_t c = h.rfind(L':');
  bool port = false;
  if (c != std::wstring::npos && h.find(L']') == std::wstring::npos) {
    if (c + 1 >= h.size()) return false;
    for (size_t i = c + 1; i < h.size(); ++i) if (!iswdigit(h[i])) return false;
    h = h.substr(0, c);
    port = true;
  }
  if (h == L"localhost" || Ends(h, L".localhost") || IsIPv4(h)) return true;
  if (h.size() > 2 && h[0] == L'[' && h.back() == L']') return true;
  if (h.find(L'@') != std::wstring::npos) return false;
  size_t dot = h.rfind(L'.');
  if (dot == std::wstring::npos) return port || (e != std::wstring::npos && t[e] == L'/' && !h.empty() && e + 1 == t.size());
  if (dot == 0 || dot + 2 >= h.size() + 0) return false;       // needs a top-level part of two letters or more
  if (h.find(L"..") != std::wstring::npos) return false;
  for (size_t i = dot + 1; i < h.size(); ++i)                 // "3.14" and "v1.2" are searches
    if (iswdigit(h[i]) && !Starts(h.substr(dot + 1), L"xn--")) return false;
  for (wchar_t ch : h) if (!(iswalnum(ch) || ch == L'.' || ch == L'-' || ch == L'_')) return false;
  return true;
}

std::wstring FixUrl(const std::wstring& typed) {
  std::wstring t = Trim(typed);
  if (!LooksLikeUrl(t)) return L"";
  std::wstring sch = UrlScheme(t);
  if (sch == L"chrome" && t.find(L"://") != std::wstring::npos) {  // chrome://settings and friends
    std::wstring h = Lower(t.substr(9));
    while (!h.empty() && h.back() == L'/') h.pop_back();
    if (h == L"newtab") return L"feather://newtab";
    for (auto k : {L"settings", L"history", L"bookmarks", L"extensions", L"downloads"})
      if (Starts(h, k)) return std::wstring(L"feather://") + k;
    return L"edge://" + t.substr(9);
  }
  if (KnownScheme(sch)) return t;
  if ((t.size() > 2 && t[1] == L':') || Starts(t, L"\\\\")) {  // a file path
    std::wstring p = Replace(t, L"\\", L"/");
    std::wstring enc;
    for (wchar_t ch : p) {
      if (ch == L' ') enc += L"%20";
      else if (ch == L'#') enc += L"%23";
      else if (ch == L'%') enc += L"%25";
      else if (ch == L'?') enc += L"%3F";
      else enc += ch;
    }
    return Starts(p, L"//") ? L"file:" + enc : L"file:///" + enc;
  }
  std::wstring h = Lower(t.substr(0, t.find_first_of(L":/?#")));
  bool local = h == L"localhost" || Ends(h, L".localhost") || IsIPv4(h) || h.find(L'.') == std::wstring::npos;
  return (local ? L"http://" : L"https://") + t;
}

std::wstring PrettyUrl(const std::wstring& url) {
  std::wstring u = url;
  if (Starts(u, L"https://")) u = u.substr(8);
  else if (Starts(u, L"http://")) u = u.substr(7);
  else return u;
  if (Starts(u, L"www.") && u.find(L'.', 4) != std::wstring::npos) u = u.substr(4);
  size_t s = u.find(L'/');
  if (s != std::wstring::npos && s + 1 == u.size()) u.pop_back();
  return u;
}

std::wstring Join(const std::wstring& d, const std::wstring& n) {
  return d.empty() || d.back() == L'\\' ? d + n : d + L"\\" + n;
}
bool Exists(const std::wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }
bool IsDir(const std::wstring& p) {
  DWORD a = GetFileAttributesW(p.c_str());
  return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}
bool MakeDirs(const std::wstring& p) {
  if (p.empty() || IsDir(p)) return true;
  size_t i = p.find_last_of(L"\\/");
  if (i != std::wstring::npos && i > 2 && !MakeDirs(p.substr(0, i))) return false;
  return CreateDirectoryW(p.c_str(), nullptr) || GetLastError() == ERROR_ALREADY_EXISTS;
}
bool ReadAll(const std::wstring& p, std::string& out) {
  HANDLE f = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                         OPEN_EXISTING, 0, nullptr);
  if (f == INVALID_HANDLE_VALUE) return false;
  LARGE_INTEGER sz;
  bool ok = GetFileSizeEx(f, &sz) && sz.QuadPart < (1LL << 30);
  if (ok) {
    out.resize((size_t)sz.QuadPart);
    size_t at = 0;
    while (at < out.size()) {
      DWORD got = 0;
      if (!ReadFile(f, &out[at], (DWORD)std::min<size_t>(out.size() - at, 1 << 24), &got, nullptr) || !got) break;
      at += got;
    }
    ok = at == out.size();
  }
  CloseHandle(f);
  return ok;
}
bool WriteAll(const std::wstring& p, const std::string& d) {
  std::wstring tmp = p + L".tmp";
  HANDLE f = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, 0, nullptr);
  if (f == INVALID_HANDLE_VALUE) return false;
  bool ok = true;
  size_t at = 0;
  while (ok && at < d.size()) {
    DWORD put = 0;
    ok = WriteFile(f, d.data() + at, (DWORD)std::min<size_t>(d.size() - at, 1 << 24), &put, nullptr) && put;
    at += put;
  }
  if (ok) FlushFileBuffers(f);
  CloseHandle(f);
  if (ok) ok = MoveFileExW(tmp.c_str(), p.c_str(), MOVEFILE_REPLACE_EXISTING);
  if (!ok) DeleteFileW(tmp.c_str());
  return ok;
}
bool RemoveTree(const std::wstring& dir) {
  WIN32_FIND_DATAW fd;
  HANDLE f = FindFirstFileW(Join(dir, L"*").c_str(), &fd);
  if (f != INVALID_HANDLE_VALUE) {
    do {
      if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
      std::wstring p = Join(dir, fd.cFileName);
      // A link is removed itself; what it points to is never touched.
      if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) && !(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) RemoveTree(p);
      else if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) RemoveDirectoryW(p.c_str());
      else {
        SetFileAttributesW(p.c_str(), FILE_ATTRIBUTE_NORMAL);
        DeleteFileW(p.c_str());
      }
    } while (FindNextFileW(f, &fd));
    FindClose(f);
  }
  return RemoveDirectoryW(dir.c_str()) || !Exists(dir);
}
std::vector<std::wstring> ListDir(const std::wstring& dir, bool dirs) {
  std::vector<std::wstring> r;
  WIN32_FIND_DATAW fd;
  HANDLE f = FindFirstFileW(Join(dir, L"*").c_str(), &fd);
  if (f == INVALID_HANDLE_VALUE) return r;
  do {
    if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
    if (!!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == dirs) r.push_back(fd.cFileName);
  } while (FindNextFileW(f, &fd));
  FindClose(f);
  std::sort(r.begin(), r.end());
  return r;
}
bool LoadJson(const std::wstring& p, Json& out) {
  std::string t;
  return ReadAll(p, t) && Json::Parse(Wide(t), out);
}
bool SaveJson(const std::wstring& p, const Json& v) { return WriteAll(p, Utf8(v.Dump(true))); }

std::wstring LocalAppData() {
  PWSTR p = nullptr;
  std::wstring r;
  if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &p)) && p) r = p;
  CoTaskMemFree(p);
  return r;
}
// Installed from the Microsoft Store, the app has a folder of its own that goes when the app is removed.
std::wstring DefaultDataDir() {
  wchar_t family[128];
  UINT32 n = 128;
  if (GetCurrentPackageFamilyName(&n, family) == ERROR_SUCCESS) return Join(Join(Join(LocalAppData(), L"Packages"), family), L"LocalState");
  return Join(LocalAppData(), L"Feather");
}
std::wstring ExePath() {
  std::wstring s(MAX_PATH, 0);
  for (;;) {
    DWORD n = GetModuleFileNameW(nullptr, &s[0], (DWORD)s.size());
    if (n < s.size()) { s.resize(n); return s; }
    s.resize(s.size() * 2);
  }
}

std::string Asset(const wchar_t* name) {
  HRSRC r = FindResourceW(nullptr, name, RT_RCDATA);
  HGLOBAL h = r ? LoadResource(nullptr, r) : nullptr;
  const char* p = h ? (const char*)LockResource(h) : nullptr;
  return p ? std::string(p, SizeofResource(nullptr, r)) : std::string();
}

double Now() {
  FILETIME ft;
  GetSystemTimeAsFileTime(&ft);
  ULARGE_INTEGER u;
  u.LowPart = ft.dwLowDateTime;
  u.HighPart = ft.dwHighDateTime;
  return (double)(u.QuadPart / 10000) / 1000.0 - 11644473600.0;
}

std::vector<uint8_t> Sha256(const void* data, size_t n) {
  std::vector<uint8_t> out(32);
  BCRYPT_ALG_HANDLE alg = nullptr;
  BCRYPT_HASH_HANDLE h = nullptr;
  bool ok = !BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) &&
            !BCryptCreateHash(alg, &h, nullptr, 0, nullptr, 0, 0);
  const uint8_t* p = (const uint8_t*)data;
  while (ok && n) {
    ULONG k = (ULONG)std::min<size_t>(n, 1u << 30);
    ok = !BCryptHashData(h, (PUCHAR)p, k, 0);
    p += k;
    n -= k;
  }
  if (ok) ok = !BCryptFinishHash(h, out.data(), 32, 0);
  if (h) BCryptDestroyHash(h);
  if (alg) BCryptCloseAlgorithmProvider(alg, 0);
  if (!ok) out.clear();
  return out;
}

bool HttpGet(const std::wstring& url, std::string& body, size_t maxBytes) {
  body.clear();
  URL_COMPONENTSW uc = {};
  uc.dwStructSize = sizeof uc;
  wchar_t host[256] = {};
  uc.lpszHostName = host;
  uc.dwHostNameLength = 255;
  uc.dwUrlPathLength = (DWORD)-1;
  uc.dwExtraInfoLength = (DWORD)-1;
  if (!WinHttpCrackUrl(url.c_str(), 0, 0, &uc) || uc.nScheme != INTERNET_SCHEME_HTTPS) return false;
  std::wstring path = uc.lpszUrlPath ? uc.lpszUrlPath : L"/";  // runs to the end, so includes the query
  HINTERNET s = WinHttpOpen(L"Feather", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0);
  if (!s) return false;
  WinHttpSetTimeouts(s, 10000, 10000, 15000, 30000);
  HINTERNET c = WinHttpConnect(s, host, uc.nPort, 0);
  HINTERNET r = c ? WinHttpOpenRequest(c, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER,
                                       WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)
                  : nullptr;
  bool ok = r && WinHttpSendRequest(r, WINHTTP_NO_ADDITIONAL_HEADERS, 0, nullptr, 0, 0, 0) &&
            WinHttpReceiveResponse(r, nullptr);
  if (ok) {
    DWORD code = 0, n = sizeof code;
    WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &code, &n, nullptr);
    ok = code == 200;
  }
  while (ok) {
    DWORD avail = 0;
    if (!WinHttpQueryDataAvailable(r, &avail)) { ok = false; break; }
    if (!avail) break;
    if (body.size() + avail > maxBytes) { ok = false; break; }
    size_t at = body.size();
    body.resize(at + avail);
    DWORD got = 0;
    if (!WinHttpReadData(r, &body[at], avail, &got)) { ok = false; break; }
    body.resize(at + got);
  }
  if (r) WinHttpCloseHandle(r);
  if (c) WinHttpCloseHandle(c);
  WinHttpCloseHandle(s);
  return ok;
}
