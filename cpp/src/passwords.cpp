// Passwords brought over from Chrome. The engine saves the ones typed in Feather by itself, but has no way to be given
// any, so these are kept here: per profile, encrypted for the Windows account. They're only filled in when the person
// presses the key in the address bar, never by themselves, so a page can't get one just by being open.
#include "app.h"

#include <algorithm>

static std::wstring File(Profile* p) { return Join(p->dir, L"passwords"); }

static std::wstring Origin(const std::wstring& url) {
  std::wstring s = UrlScheme(url);
  if (s != L"http" && s != L"https") return L"";
  std::wstring h = url.substr(s.size() + 3);
  h = h.substr(0, h.find_first_of(L"/?#"));
  h = Lower(h.substr(h.find(L'@') == std::wstring::npos ? 0 : h.rfind(L'@') + 1));
  return h.empty() ? L"" : s + L"://" + h;
}
// Whether a password saved for `saved` may go to `page`: the same site, and never from a secure one to an open one.
static bool Fits(const std::wstring& saved, const std::wstring& page) {
  auto host = [](const std::wstring& o) { std::wstring h = o.substr(o.find(L"//") + 2); return Starts(h, L"www.") ? h.substr(4) : h; };
  return !page.empty() && host(saved) == host(page) && (Starts(page, L"https:") || Starts(saved, L"http:"));
}

static Json Read(Profile* p) {
  std::string sealed, text;
  Json a;
  if (ReadAll(File(p), sealed) && Crypt(sealed, text, false)) Json::Parse(Wide(text), a);
  return a.IsArray() ? a : Json::Arr();
}
static void Index(Profile* p, const Json& a) {
  p->logins.clear();
  for (auto& j : a.a) if (j.a.size() == 4) p->logins.push_back({j.a[0].s, j.a[1].s});
  p->loginsRead = true;
}
static bool Write(Profile* p, const Json& a) {
  std::string sealed;
  bool ok = a.a.empty() ? DeleteFileW(File(p).c_str()) || !Exists(File(p)) : Crypt(Utf8(a.Dump()), sealed, true) && WriteAll(File(p), sealed);
  Index(p, ok ? a : Read(p));
  return ok;
}

const std::vector<Login>& Logins(Profile* p) {
  if (!p->loginsRead) Index(p, Exists(File(p)) ? Read(p) : Json::Arr());
  return p->logins;
}
bool HasLogin(Profile* p, const std::wstring& url) {
  auto& l = Logins(p);
  if (l.empty()) return false;
  std::wstring o = Origin(url);
  return std::any_of(l.begin(), l.end(), [&](const Login& x) { return Fits(x.origin, o); });
}

static std::vector<std::vector<std::wstring>> ParseCsv(const std::wstring& s) {
  std::vector<std::vector<std::wstring>> rows(1);
  std::wstring f;
  bool quoted = false;
  for (size_t i = 0; i < s.size(); ++i) {
    wchar_t c = s[i];
    if (quoted) {
      if (c != L'"') f += c;
      else if (i + 1 < s.size() && s[i + 1] == L'"') { f += c; ++i; }
      else quoted = false;
    }
    else if (c == L'"') quoted = true;
    else if (c == L',' || c == L'\n') { rows.back().push_back(std::move(f)); f.clear(); if (c == L'\n') rows.emplace_back(); }
    else if (c != L'\r') f += c;
  }
  if (!f.empty() || !rows.back().empty()) rows.back().push_back(std::move(f));
  return rows;
}

// Chrome's own export: name, url, username, password, note. Returns how many came over, or -1 if it's another kind of file.
int ImportPasswords(Profile* p, const std::wstring& file) {
  std::string data;
  if (!ReadAll(file, data)) return -1;
  if (data.compare(0, 3, "\xEF\xBB\xBF") == 0) data.erase(0, 3);
  auto rows = ParseCsv(Wide(data));
  auto col = [&](const wchar_t* n) { for (size_t i = 0; i < rows[0].size(); ++i) if (Lower(Trim(rows[0][i])) == n) return (int)i; return -1; };
  const int url = col(L"url"), user = col(L"username"), pass = col(L"password");
  if (url < 0 || user < 0 || pass < 0) return -1;
  Json a = Read(p);
  int n = 0;
  for (size_t i = 1; i < rows.size(); ++i) {
    auto& r = rows[i];
    if ((int)r.size() <= std::max({url, user, pass})) continue;
    std::wstring o = Origin(Trim(r[url]));
    if (o.empty() || r[pass].empty()) continue;  // one saved by an Android app has no web address
    a.a.erase(std::remove_if(a.a.begin(), a.a.end(), [&](const Json& j) { return j.a.size() != 4 || (j.a[0].s == o && j.a[1].s == r[user]); }), a.a.end());
    Json j = Json::Arr();
    j.Push(o); j.Push(r[user]); j.Push(r[pass]); j.Push(Now());
    a.Push(j);
    ++n;
  }
  return !n || Write(p, a) ? n : -1;
}

void RemoveLogin(Profile* p, const std::wstring& origin, const std::wstring& user) {
  Json a = Read(p);
  a.a.erase(std::remove_if(a.a.begin(), a.a.end(), [&](const Json& j) { return j.a.size() == 4 && j.a[0].s == origin && j.a[1].s == user; }), a.a.end());
  Write(p, a);
}
void ClearLogins(Profile* p, double since) {
  Json a = Read(p);
  a.a.erase(std::remove_if(a.a.begin(), a.a.end(), [&](const Json& j) { return j.a.size() != 4 || j.a[3].Num() >= since; }), a.a.end());
  Write(p, a);
}

static void Fill(int tab, const std::wstring& origin, const std::wstring& user) {
  Tab* t = TabById(tab);
  if (!t || !t->web || !Fits(origin, Origin(t->url))) return;
  for (auto& j : Read(t->win->profile).a) {
    if (j.a.size() != 4 || j.a[0].s != origin || j.a[1].s != user) continue;
    std::wstring js = L"(" + Wide(Asset(L"FILLJS")) + L")(" + Json(Origin(t->url)).Dump() + L"," + j.a[1].Dump() + L"," + j.a[2].Dump() + L")";
    HWND hw = t->win->hwnd;
    t->web->ExecuteScript(js.c_str(), Cb<ICoreWebView2ExecuteScriptCompletedHandler>([hw](HRESULT, LPCWSTR r) {
      Window* w = FindWindowOf(hw);
      if (w && (!r || wcscmp(r, L"true"))) Toast(w, L"There's no box for a name or password on this page.");
    }).Get());
    if (t->ctrl) t->ctrl->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
    return;
  }
}

// The key in the address bar: fills in the only one there is, or asks which.
void Window::FillLogin(POINT at) {
  if (!active || incognito) return;
  std::vector<Login> v;
  const std::wstring o = Origin(active->url);
  for (auto& l : Logins(profile)) if (Fits(l.origin, o)) v.push_back(l);
  const int id = active->id;
  if (v.size() == 1) { Fill(id, v[0].origin, v[0].user); return; }
  std::vector<std::pair<std::wstring, std::function<void()>>> items;
  for (auto& l : v) items.push_back({l.user.empty() ? L"(no name)" : l.user, [id, l] { Fill(id, l.origin, l.user); }});
  PickMenu(items, at);
}
