// The ad blocker. Feather hands the engine a set of rules once (see tools/adblock.py), as a built-in extension without
// any script. The engine checks each request against them itself, so no page waits for Feather and nothing runs per tab.
// A site where ads are allowed is one more rule, so changing that list makes a fresh copy of the extension.
#include "app.h"

#include <algorithm>

#include "crx.h"

static const wchar_t kId[] = L"bdnjkigmnmagdlpihemnhofppiffabpa";  // from the key in its manifest

static std::wstring Site(const std::wstring& url) {
  std::wstring h = UrlHost(url);
  return Starts(h, L"www.") ? h.substr(4) : h;
}
bool AdsAllowed(const std::wstring& url) {
  std::wstring h = Site(url);
  for (auto& s : g.set.adsAllowed) if (h == s || Ends(h, L"." + s)) return true;
  return false;
}

static std::wstring Copy() {  // the folder name of the copy that fits the settings
  std::string s = Utf8(APP_VERSION) + std::to_string(SizeofResource(nullptr, FindResourceW(nullptr, L"ADBLOCK", RT_RCDATA)));
  for (auto& h : g.set.adsAllowed) s += " " + Utf8(h);
  std::wstring r;
  auto d = Sha256(s.data(), s.size());
  for (int i = 0; i < 8; ++i) r += Fmt(L"%02x", d[i]);
  return r;
}

static bool Unpack(const std::wstring& to, const std::vector<std::wstring>& sites) {
  std::wstring err;
  if (!Unzip(Asset(L"ADBLOCK"), to, err)) return false;
  if (sites.empty()) return true;
  Json hosts = Json::Arr(), pages = Json::Arr();
  for (auto& s : sites) { hosts.Push(s); pages.Push(L"*://*." + s + L"/*"); }
  Json rules, m;
  if (!Json::Parse(L"[{\"id\":1,\"priority\":9,\"action\":{\"type\":\"allowAllRequests\"},\"condition\":{\"resourceTypes\":[\"main_frame\"]}},"
                   L"{\"id\":2,\"priority\":9,\"action\":{\"type\":\"allow\"},\"condition\":{}}]", rules) || !LoadJson(Join(to, L"manifest.json"), m)) return false;
  rules.a[0].Find(L"condition")->Set(L"requestDomains", hosts);
  rules.a[1].Find(L"condition")->Set(L"initiatorDomains", hosts);
  m.Find(L"content_scripts")->a[0].Set(L"exclude_matches", pages);
  return SaveJson(Join(to, L"sites.json"), rules) && SaveJson(Join(to, L"manifest.json"), m);
}

static void Tidy(const std::wstring& root, const std::wstring& keep) { for (auto& d : ListDir(root, true)) if (d != keep) RemoveTree(Join(root, d)); }

static void Later(int ms, std::function<void()> f) { Background([=] { Sleep(ms); Post(f); }); }
// The engine drops the connections of a profile when it takes in rules, and a page that's on its way then fails. So a new tab
// waits for the rules, and the rules wait until nothing is loading, for ten seconds at most (one, when the person has just
// switched it). A page that fails all the same is asked for again.
static void WhenQuiet(const std::wstring& profile, std::function<void()> f, int tries) {
  bool busy = false;
  for (auto& w : g.windows) if (w->profile->id == profile && !w->incognito) for (auto& t : w->tabs) busy = busy || (t->web && !t->own && t->loading && t->navigation);
  if (!busy || !tries) f();
  else Later(250, [=] { WhenQuiet(profile, f, tries - 1); });
}
static void Ready(const std::wstring& profile) {
  Profile* p = FindProfile(profile);
  if (!p) return;
  p->adBusy = false;
  auto q = std::move(p->whenAds);
  p->whenAds.clear();
  for (auto& f : q) f();
}
void WhenAdsReady(Tab* t, std::function<void()> f) {
  Profile* p = t->win->profile;
  if (!p->adBusy || t->own || t->win->incognito) { f(); return; }
  p->whenAds.push_back(std::move(f));
  const std::wstring id = p->id;
  if (p->whenAds.size() == 1) Later(5000, [id] { Ready(id); });
}
bool AskAgain(Tab* t, int why) {
  if (t->own || t->win->incognito || GetTickCount64() > t->win->profile->adUntil || !Starts(t->going, L"http")) return false;
  Log(L"a page failed while the ad blocker was added (%d); asking for it again", why);
  const int id = t->id;
  const UINT64 n = t->navigation;
  Later(400, [id, n] { Tab* t = TabById(id); if (t && t->web && t->navigation == n) { t->ownNavigation = true; t->web->Navigate(t->going.c_str()); } });
  return true;
}

// Makes the engine's side of a profile fit the settings. `done` runs when it does, or can't.
void SyncAdblock(Profile* p, std::function<void()> then, int patience) {
  const int job = ++p->adJob;
  const std::wstring pid = p->id, root = Join(p->dir, L"AdBlock"), name = g.set.adblock ? Copy() : L"", dir = Join(root, name);
  const auto sites = g.set.adsAllowed;
  p->adBusy = true;
  auto done = [pid, then, job] {
    Profile* p = FindProfile(pid);
    if (p && p->adJob == job) Ready(pid);  // else a newer change is on its way
    then();
  };
  WithEngineExt(p, kId, [=](ICoreWebView2BrowserExtension* x) {
    if (name.empty()) {
      if (x) x->Remove(Cb<ICoreWebView2BrowserExtensionRemoveCompletedHandler>([=](HRESULT) { Tidy(root, L""); done(); }).Get());
      else { Tidy(root, L""); done(); }
      return;
    }
    if (x && Exists(Join(dir, L"manifest.json"))) { done(); return; }
    Background([=] {
      bool ok = Unpack(dir, sites);
      if (!ok) RemoveTree(dir);
      Post([=] { WhenQuiet(pid, [=] {
        Profile* p = FindProfile(pid);
        if (!p || p->adJob != job) { done(); return; }  // the settings changed again meanwhile
        if (!ok) { Log(L"the ad blocker couldn't be unpacked"); done(); return; }
        p->adUntil = GetTickCount64() + 30000;
        const ULONGLONG begun = GetTickCount64();
        WithProfile(p, [=](ICoreWebView2Profile* e) {
          ComPtr<ICoreWebView2Profile7> p7;
          if (!e || FAILED(e->QueryInterface(IID_PPV_ARGS(&p7))) ||
              FAILED(p7->AddBrowserExtension(dir.c_str(), Cb<ICoreWebView2ProfileAddBrowserExtensionCompletedHandler>([=](HRESULT hr, ICoreWebView2BrowserExtension*) {
                if (FAILED(hr)) { Log(L"the ad blocker wasn't accepted: 0x%08lx", (unsigned long)hr); RemoveTree(dir); }
                else { Tidy(root, name); Log(L"the ad blocker's rules went in, in %d ms", (int)(GetTickCount64() - begun)); }
                if (Profile* p = FindProfile(pid)) p->adUntil = GetTickCount64() + 3000;
                done();
              }).Get()))) done();
        });
      }, patience); });
    });
  });
}

void SyncAdblock() { for (auto& p : g.profiles) if (p->synced) SyncAdblock(p.get(), [] {}); }

// Allows ads on a page's site, or blocks them there again, and loads the page again.
void SwitchAds(Tab* t) {
  const std::wstring site = Site(t->url);
  if (site.empty() || t->win->incognito) return;
  auto& v = g.set.adsAllowed;
  const bool allow = !AdsAllowed(t->url);
  if (allow) v.push_back(site);
  else v.erase(std::remove_if(v.begin(), v.end(), [&](const std::wstring& s) { return site == s || Ends(site, L"." + s); }), v.end());
  g.set.Save();
  for (auto& w : g.windows) w->Redraw(true);
  Toast(t->win, (allow ? L"Ads are allowed on " : L"Ads are blocked on ") + site + L" now.");
  const int id = t->id;
  for (auto& p : g.profiles) if (p->synced && p.get() != t->win->profile) SyncAdblock(p.get(), [] {});
  SyncAdblock(t->win->profile, [id] { if (Tab* t = TabById(id)) Reload(t, false); }, 4);
}
