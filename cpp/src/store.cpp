#include "store.h"

#include <algorithm>
#include <cmath>

// ---------------------------------------------------------------- history
//
// One line per change: "V<tab>time<tab>visits<tab>typed<tab>url<tab>title" sets an entry,
// "D<tab>url" removes one. The file is rewritten when it has grown well past its contents.

static std::wstring Clean(std::wstring s, size_t max) {
  for (auto& c : s) if (c == L'\t' || c == L'\n' || c == L'\r') c = L' ';
  if (s.size() > max) s.resize(max);
  return s;
}

void History::Open(const std::wstring& file) {
  file_ = file;
  v_.clear();
  at_.clear();
  lines_ = 0;
  std::string data;
  if (!ReadAll(file, data)) return;
  size_t i = 0;
  while (i < data.size()) {
    size_t e = data.find('\n', i);
    if (e == std::string::npos) break;  // an unfinished last line is ignored
    std::vector<std::string> f;
    size_t s = i;
    while (f.size() < 5) {
      size_t t = data.find('\t', s);
      if (t == std::string::npos || t > e) break;
      f.push_back(data.substr(s, t - s));
      s = t + 1;
    }
    f.push_back(data.substr(s, e - s));
    i = e + 1;
    ++lines_;
    if (f[0] == "V" && f.size() == 6) {
      std::wstring url = Wide(f[4]);
      auto it = at_.find(url);
      if (it == at_.end()) { it = at_.emplace(url, v_.size()).first; v_.emplace_back(); v_.back().url = url; }
      Visit& v = v_[it->second];
      v.last = atof(f[1].c_str());
      v.count = atoi(f[2].c_str());
      v.typed = atoi(f[3].c_str());
      v.title = Wide(f[5]);
    } else if (f[0] == "D" && f.size() == 2) {
      auto it = at_.find(Wide(f[1]));
      if (it != at_.end()) {
        size_t k = it->second;
        at_.erase(it);
        if (k + 1 != v_.size()) { v_[k] = std::move(v_.back()); at_[v_[k].url] = k; }
        v_.pop_back();
      }
    }
  }
  // Like Chrome, forget what's older than 90 days; and keep the list to a sane size.
  double old = Now() - 90 * 86400.0;
  size_t before = v_.size();
  v_.erase(std::remove_if(v_.begin(), v_.end(), [&](const Visit& v) { return v.last < old; }), v_.end());
  if (v_.size() > 20000) {
    std::sort(v_.begin(), v_.end(), [](const Visit& a, const Visit& b) { return a.last > b.last; });
    v_.resize(20000);
  }
  if (v_.size() != before) {
    at_.clear();
    for (size_t k = 0; k < v_.size(); ++k) at_[v_[k].url] = k;
  }
  if (v_.size() != before || lines_ > v_.size() * 3 + 500) Compact();
}

static std::string Line(const Visit& v) {
  char b[80];
  snprintf(b, sizeof b, "V\t%.0f\t%d\t%d\t", v.last, v.count, v.typed);
  return b + Utf8(v.url) + "\t" + Utf8(v.title) + "\n";
}

void History::Compact() {
  if (file_.empty()) return;
  std::string out;
  for (auto& v : v_) out += Line(v);
  if (WriteAll(file_, out)) lines_ = v_.size();
}

void History::Append(wchar_t kind, const Visit& v) {
  if (file_.empty()) return;
  std::string l = kind == L'V' ? Line(v) : "D\t" + Utf8(v.url) + "\n";
  HANDLE f = CreateFileW(file_.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS, 0, nullptr);
  if (f == INVALID_HANDLE_VALUE) return;
  DWORD n;
  WriteFile(f, l.data(), (DWORD)l.size(), &n, nullptr);
  CloseHandle(f);
  ++lines_;
}

void History::Add(const std::wstring& rawUrl, const std::wstring& title, double when, int visits, int typed) {
  if (rawUrl.size() > 4000) return;
  std::wstring url = Clean(rawUrl, 4000);
  auto it = at_.find(url);
  if (it == at_.end()) {
    it = at_.emplace(url, v_.size()).first;
    v_.emplace_back();
    v_.back().url = url;
  }
  Visit& v = v_[it->second];
  v.count += visits;
  v.typed += typed;
  v.last = std::max(v.last, when);
  if (!title.empty()) v.title = Clean(title, 300);
  Append(L'V', v);
}

void History::SetTitle(const std::wstring& url, const std::wstring& title) {
  auto it = at_.find(url);
  if (it == at_.end() || title.empty()) return;
  Visit& v = v_[it->second];
  std::wstring t = Clean(title, 300);
  if (t == v.title) return;
  v.title = t;
  Append(L'V', v);
}

const Visit* History::Get(const std::wstring& url) const {
  auto it = at_.find(url);
  return it == at_.end() ? nullptr : &v_[it->second];
}

void History::Remove(const std::wstring& url) {
  auto it = at_.find(url);
  if (it == at_.end()) return;
  size_t k = it->second;
  Append(L'D', v_[k]);
  at_.erase(it);
  if (k + 1 != v_.size()) { v_[k] = std::move(v_.back()); at_[v_[k].url] = k; }
  v_.pop_back();
}

void History::Clear(double since) {
  v_.erase(std::remove_if(v_.begin(), v_.end(), [&](const Visit& v) { return v.last >= since; }), v_.end());
  at_.clear();
  for (size_t k = 0; k < v_.size(); ++k) at_[v_[k].url] = k;
  Compact();
}

static double Score(const Visit& v, double now) {
  double days = std::max(0.0, (now - v.last) / 86400.0);
  return (v.count + 6.0 * v.typed) / (1.0 + days / 7.0);
}

std::vector<const Visit*> History::Search(const std::wstring& typedRaw, size_t max) const {
  std::wstring typed = Lower(Trim(typedRaw));
  std::vector<std::wstring> words;
  for (size_t i = 0; i < typed.size();) {
    size_t e = typed.find(L' ', i);
    if (e == std::wstring::npos) e = typed.size();
    if (e > i) words.push_back(typed.substr(i, e - i));
    i = e + 1;
  }
  std::vector<std::pair<double, const Visit*>> hit;
  if (words.empty()) return {};
  double now = Now();
  for (auto& v : v_) {
    std::wstring u = Lower(PrettyUrl(v.url));
    bool ok = true;
    double s = Score(v, now);
    std::wstring t;
    for (auto& w : words) {
      size_t p = u.find(w);
      if (p == 0) s = s * 4 + 40;
      else if (p != std::wstring::npos) s = s * 1.5 + 2;
      else {
        if (t.empty()) t = Lower(v.title);
        size_t q = t.find(w);
        if (q == std::wstring::npos) { ok = false; break; }
        if (q == 0 || !iswalnum(t[q - 1])) s = s * 1.5 + 2;
      }
    }
    if (ok) {
      if (u.find(L'/') == std::wstring::npos) s *= 1.5;  // a site's front page
      hit.emplace_back(s, &v);
    }
  }
  size_t n = std::min(max, hit.size());
  std::partial_sort(hit.begin(), hit.begin() + n, hit.end(), [](auto& a, auto& b) { return a.first > b.first; });
  std::vector<const Visit*> r;
  for (size_t i = 0; i < n; ++i) r.push_back(hit[i].second);
  return r;
}

std::vector<const Visit*> History::Top(size_t max) const {
  double now = Now();
  std::unordered_map<std::wstring, std::pair<double, const Visit*>> best;
  std::unordered_map<std::wstring, double> sum;
  for (auto& v : v_) {
    std::wstring h = UrlHost(v.url);
    if (h.empty() || !Starts(v.url, L"http")) continue;
    double s = Score(v, now);
    sum[h] += s;
    if (v.url.size() < 60) s += 0.01;
    auto& b = best[h];
    if (!b.second || s > b.first) b = {s, &v};
  }
  std::vector<std::pair<double, const Visit*>> l;
  for (auto& kv : best) l.emplace_back(sum[kv.first], kv.second.second);
  std::sort(l.begin(), l.end(), [](auto& a, auto& b) { return a.first > b.first; });
  std::vector<const Visit*> r;
  for (size_t i = 0; i < l.size() && i < max; ++i) r.push_back(l[i].second);
  return r;
}

// ---------------------------------------------------------------- bookmarks

static Json BmToJson(const Bookmark& b) {
  Json j = Json::Obj();
  j.Set(L"id", b.id);
  j.Set(L"title", b.title);
  if (b.folder) {
    Json k = Json::Arr();
    for (auto& c : b.kids) k.Push(BmToJson(c));
    j.Set(L"children", std::move(k));
  } else j.Set(L"url", b.url);
  return j;
}
static Bookmark BmFromJson(const Json& j, int& last) {
  Bookmark b;
  b.id = j[L"id"].Int();
  if (b.id <= 0) b.id = ++last;
  last = std::max(last, b.id);
  b.title = j[L"title"].Str();
  b.folder = j[L"children"].IsArray();
  if (b.folder) for (auto& c : j[L"children"].a) b.kids.push_back(BmFromJson(c, last));
  else b.url = j[L"url"].Str();
  return b;
}

void Bookmarks::Open(const std::wstring& file) {
  file_ = file;
  last_ = 2;
  Json j;
  bool ok = LoadJson(file, j) && j[L"bar"].IsObject();
  if (ok) {
    bar = BmFromJson(j[L"bar"], last_);
    other = BmFromJson(j[L"other"], last_);
  } else if (Exists(file)) {
    CopyFileW(file.c_str(), (file + L".damaged").c_str(), FALSE);  // never overwrite what we couldn't read
  }
  bar.id = 1;
  other.id = 2;
  bar.folder = other.folder = true;
  bar.title = L"Bookmarks bar";
  other.title = L"Other bookmarks";
}
Json Bookmarks::ToJson() const {
  Json j = Json::Obj();
  j.Set(L"bar", BmToJson(bar));
  j.Set(L"other", BmToJson(other));
  return j;
}
void Bookmarks::Save() { if (!file_.empty()) SaveJson(file_, ToJson()); }

static Bookmark* FindIn(Bookmark& b, const std::function<bool(const Bookmark&)>& f) {
  if (f(b)) return &b;
  for (auto& k : b.kids) if (Bookmark* r = FindIn(k, f)) return r;
  return nullptr;
}
Bookmark* Bookmarks::Find(int id) {
  auto f = [&](const Bookmark& b) { return b.id == id; };
  Bookmark* r = FindIn(bar, f);
  return r ? r : FindIn(other, f);
}
Bookmark* Bookmarks::FindUrl(const std::wstring& url) {
  auto f = [&](const Bookmark& b) { return !b.folder && b.url == url; };
  Bookmark* r = FindIn(bar, f);
  return r ? r : FindIn(other, f);
}
static bool RemoveIn(Bookmark& b, int id, Bookmark* out) {
  for (size_t i = 0; i < b.kids.size(); ++i) {
    if (b.kids[i].id == id) {
      if (out) *out = std::move(b.kids[i]);
      b.kids.erase(b.kids.begin() + i);
      return true;
    }
    if (RemoveIn(b.kids[i], id, out)) return true;
  }
  return false;
}
bool Bookmarks::Remove(int id, Bookmark* out) { return RemoveIn(bar, id, out) || RemoveIn(other, id, out); }
static void Each(const Bookmark& b, const std::function<void(const Bookmark&)>& f) {
  if (!b.folder) f(b);
  for (auto& k : b.kids) Each(k, f);
}
void Bookmarks::ForEach(const std::function<void(const Bookmark&)>& f) const { Each(bar, f); Each(other, f); }

int Bookmarks::ImportChrome(const Json& c, const std::wstring& folderName) {
  int added = 0;
  std::unordered_map<std::wstring, bool> have;
  ForEach([&](const Bookmark& b) { have[b.url] = true; });
  std::function<void(const Json&, Bookmark&)> walk = [&](const Json& from, Bookmark& to) {
    for (auto& k : from[L"children"].a) {
      Bookmark b;
      b.title = k[L"name"].Str();
      if (k[L"type"].Str() == L"folder") {
        b.folder = true;
        b.id = NewId();
        walk(k, b);
        if (!b.kids.empty()) to.kids.push_back(std::move(b));
      } else {
        b.url = k[L"url"].Str();
        std::wstring s = UrlScheme(b.url);
        if (b.url.empty() || have.count(b.url) || s == L"javascript") continue;
        have[b.url] = true;
        b.id = NewId();
        to.kids.push_back(std::move(b));
        ++added;
      }
    }
  };
  const Json& roots = c[L"roots"];
  if (bar.kids.empty()) walk(roots[L"bookmark_bar"], bar);
  else {
    Bookmark f;
    f.folder = true;
    f.id = NewId();
    f.title = folderName;
    walk(roots[L"bookmark_bar"], f);
    if (!f.kids.empty()) bar.kids.push_back(std::move(f));
  }
  walk(roots[L"other"], other);
  walk(roots[L"synced"], other);
  if (added) Save();
  return added;
}

// ---------------------------------------------------------------- settings

Json Settings::ToJson() const {
  Json j = Json::Obj();
  j.Set(L"reopen", reopen);
  j.Set(L"keepCookies", keepCookies);
  j.Set(L"home", home);
  Json sp = Json::Arr();
  for (auto& u : startPages) sp.Push(u);
  j.Set(L"startPages", std::move(sp));
  j.Set(L"homeButton", homeButton);
  j.Set(L"bookmarksBar", bookmarksBar);
  j.Set(L"search", search);
  j.Set(L"searchName", searchName);
  j.Set(L"suggest", suggest);
  j.Set(L"sleepAfter", sleepAfter);
  j.Set(L"discardAfter", discardAfter);
  j.Set(L"budgetMb", budgetMb);
  j.Set(L"showMemory", showMemory);
  Json n = Json::Arr();
  for (auto& h : neverSleep) n.Push(h);
  j.Set(L"neverSleep", std::move(n));
  j.Set(L"adblock", adblock);
  Json a = Json::Arr();
  for (auto& h : adsAllowed) a.Push(h);
  j.Set(L"adsAllowed", std::move(a));
  j.Set(L"tracking", tracking);
  j.Set(L"theme", theme);
  j.Set(L"passwords", passwords);
  return j;
}
void Settings::FromJson(const Json& j) {
  auto clamp = [](int v, int a, int b) { return std::min(std::max(v, a), b); };
  // Older versions had one setting for both, and last time's tabs always won over the start pages.
  if (const Json& old = j[L"restore"]; old.type == Json::Bool) keepCookies = old.b;
  const bool hadTabs = j[L"restore"].Truth() && j[L"reopen"].type != Json::Bool;
  reopen = j[L"reopen"].Truth(reopen);
  keepCookies = j[L"keepCookies"].Truth(keepCookies);
  home = j[L"home"].Str(home);
  if (j[L"startPages"].IsArray() && !hadTabs) {
    startPages.clear();
    for (auto& u : j[L"startPages"].a) if (std::wstring f = FixUrl(u.Str()); Starts(f, L"http") && startPages.size() < 20) startPages.push_back(f);
  }
  homeButton = j[L"homeButton"].Truth(homeButton);
  bookmarksBar = j[L"bookmarksBar"].Truth(bookmarksBar);
  std::wstring s = j[L"search"].Str(search);
  if (s.find(L"%s") != std::wstring::npos && Starts(s, L"http")) search = s;
  searchName = j[L"searchName"].Str(searchName);
  suggest = j[L"suggest"].Truth(suggest);
  sleepAfter = clamp(j[L"sleepAfter"].Int(sleepAfter), 5, 86400);
  discardAfter = clamp(j[L"discardAfter"].Int(discardAfter), 0, 1440);
  budgetMb = clamp(j[L"budgetMb"].Int(budgetMb), 0, 65536);
  showMemory = j[L"showMemory"].Truth(showMemory);
  auto hosts = [&](const wchar_t* k, std::vector<std::wstring>& to) {
    if (!j[k].IsArray()) return;
    to.clear();
    for (auto& h : j[k].a) if (!Trim(h.Str()).empty()) to.push_back(Lower(Trim(h.Str())));
  };
  hosts(L"neverSleep", neverSleep);
  hosts(L"adsAllowed", adsAllowed);
  // These go into the engine's rules, which take plain host names only.
  for (auto& h : adsAllowed) if (Starts(h, L"www.")) h = h.substr(4);
  adsAllowed.erase(std::remove_if(adsAllowed.begin(), adsAllowed.end(), [](const std::wstring& h) {
    return !std::all_of(h.begin(), h.end(), [](wchar_t c) { return c < 128 && (iswalnum(c) || c == L'.' || c == L'-'); });
  }), adsAllowed.end());
  adblock = j[L"adblock"].Truth(adblock);
  tracking = clamp(j[L"tracking"].Int(tracking), 0, 3);
  theme = clamp(j[L"theme"].Int(theme), 0, 2);
  passwords = j[L"passwords"].Truth(passwords);
}
void Settings::Load(const std::wstring& f) {
  file = f;
  Json j;
  if (LoadJson(f, j)) FromJson(j);
}
void Settings::Save() const { if (!file.empty()) SaveJson(file, ToJson()); }
