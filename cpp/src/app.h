// The browser's objects: App > Profile, Window > Tab.
#pragma once
#include "store.h"
#include "util.h"
#include "wv2.h"

#include <commctrl.h>

#include <functional>
#include <map>
#include <memory>

#define APP_NAME L"Feather"
#define APP_VERSION L"1.0.1"

struct Window;
struct Profile;

struct NavEntry { std::wstring url, title; };

// Where a tab is in its life. Only Live tabs have a web page in memory.
enum class TabState {
  Empty,      // the new tab page: drawn by us, uses no engine memory
  Loading,    // its web view is being created
  Live,
  Asleep,     // page frozen: no CPU, memory handed back to Windows
  Freed       // page closed; opens again when picked
};

struct Tab {
  int id = 0;
  Window* win = nullptr;
  TabState state = TabState::Empty;
  std::wstring url, title;
  HBITMAP icon = nullptr;
  bool pinned = false, muted = false, audible = false, loading = false;
  bool fullscreen = false, crashed = false, usesCamera = false, dirty = false;
  bool own = false;             // its view shows the browser's own pages, in an engine profile without extensions
  bool ownNavigation = false;   // the next navigation was started by us, not by a page
  bool stackNavigation = false; // ... and moves through the saved back/forward list
  bool checked = false;         // `dirty`, `scrollY` and the back list are up to date
  UINT64 navigation = 0;        // the engine's number for the newest one
  std::wstring going;           // and where it's going
  int typedNext = 0;
  int scrollY = 0;
  double zoom = 1;
  ULONGLONG hiddenSince = 0;    // tick count; 0 while in front
  std::vector<NavEntry> back, forward;  // kept when a tab is freed
  std::wstring omniText;        // what was being typed when the tab was left
  bool omniTyped = false;
  int opener = 0;
  ComPtr<ICoreWebView2Controller> ctrl;
  ComPtr<ICoreWebView2> web;
  ~Tab();
};

struct ExtInfo {
  std::wstring id, name, version, dir, popup, options, icon, description;
  bool enabled = true, pinned = false, fromStore = false;
  HBITMAP bmp = nullptr;
};

struct Login { std::wstring origin, user; };  // the password itself stays in its file: see passwords.cpp

struct Profile {
  std::wstring id, name, dir;
  int color = 0;
  History history;
  Bookmarks bookmarks;
  std::vector<ExtInfo> exts;
  std::map<std::wstring, HBITMAP> icons;  // site pictures by host
  std::vector<Login> logins;
  bool loginsRead = false;
  Json zooms = Json::Obj();               // by site, as in Chrome
  ULONGLONG adUntil = 0;                  // until then, pages may fail because of it
  bool adBusy = false;                    // the engine is being made to fit
  std::vector<std::function<void()>> whenAds;
  int adJob = 0;                          // counts the ad blocker's changes: see adblock.cpp
  bool synced = false;                    // settings and extensions have been handed to the engine
  ComPtr<ICoreWebView2Controller> helper; // a hidden view for what no page should be asked for: see WithHiddenView
  bool helperComing = false;
  int helperBusy = 0;                     // work the engine hasn't finished
  ULONGLONG helperMade = 0;
  std::vector<std::function<void(ICoreWebView2Profile*)>> whenHelper;
  enum { Gone, Restoring, Ready } cookies = Gone;  // the session's cookies: see cookies.cpp
  std::vector<std::function<void()>> whenCookies;
  std::string cookieText;                 // as last written

  HBITMAP IconFor(const std::wstring& url);
  void SaveIcon(const std::wstring& url, const std::string& png);
  void LoadExts();
  void SaveExts();
  ExtInfo* Ext(const std::wstring& id);
};

struct ClosedTab { std::wstring url, title; std::vector<NavEntry> back; bool window = false; std::vector<NavEntry> rest; std::wstring profile; };

struct Theme {
  COLORREF frame, toolbar, tabHover, text, dim, pill, pillHover, accent, line, hover, page, danger;
  bool dark;
};

struct Suggestion {
  enum Kind { Search, Url, History, Bookmark, OpenTab } kind = Search;
  std::wstring text, detail, url;
  int tabId = 0;
};

enum Hit {
  HNone, HTab, HTabClose, HTabSound, HNewTab, HMin, HMax, HClose, HBack, HForward, HReload, HHome, HOmni, HLock, HStar, HKey, HShield, HStore,
  HExt, HPuzzle, HMemory, HAvatar, HMenu, HBookmark, HBookmarkMore, HTile, HRetry, HNtpLink, HFindNext, HFindPrev, HFindClose
};
struct Hot { RECT r; Hit h; int i; };

struct Window {
  HWND hwnd = nullptr, edit = nullptr, list = nullptr, tip = nullptr;
  Profile* profile = nullptr;
  bool incognito = false, popup = false;  // popup: a page's own small window, without tabs
  std::vector<std::unique_ptr<Tab>> tabs;
  Tab* active = nullptr;
  std::vector<int> recentTabs;  // most recently used first
  int dpi = 96;
  bool full = false;            // F11 or a page's full screen
  WINDOWPLACEMENT before = {sizeof(WINDOWPLACEMENT)};
  LONG styleBefore = 0;
  HFONT font = nullptr, fontBold = nullptr, fontSmall = nullptr, fontBig = nullptr, fontEdit = nullptr;
  Theme th{};
  std::vector<Hot> hots;
  Hit hot = HNone, down = HNone;
  int hotI = -1, downI = -1;
  int tabScroll = 0, tabW = 0;
  bool dragging = false;
  int addressEnd = 0;           // where the buttons inside the address bar begin
  POINT downAt = {};
  int dragDX = 0, dragX = 0;
  std::wstring tipText;
  // Find bar (find.cpp)
  HWND findEdit = nullptr;
  bool finding = false;
  int findCount = 0, findAt = 0;
  // Last time's tabs (last.cpp)
  HWND offer = nullptr;
  RECT offerYes = {}, offerNo = {};
  int offerHot = 0;             // 1 yes, 2 no
  // Address bar
  std::vector<Suggestion> sug;
  int sugSel = -1;
  std::wstring typed;           // what the person typed, without the completed part
  bool editing = false, inEdit = false, deleting = false;
  int sugSeq = 0;
  POINT listPointer = {};       // where the pointer was when the list last changed
  std::vector<std::wstring> webSug;
  std::vector<Suggestion> completed;  // the address the box was completed to, if any
  std::vector<std::wstring> tileUrls;
  ULONGLONG shownAt = 0;

  int S(int v) const { return MulDiv(v, dpi, 96); }
  int Index(const Tab* t) const;
  int StripH() const;
  int ToolH() const;
  int BarH() const;
  int FindH() const { return finding ? S(40) : 0; }
  int TopH() const { return (full ? 0 : StripH() + ToolH() + BarH()) + FindH(); }
  RECT Content() const;

  void Create(const RECT* where, bool show, int showCmd = SW_SHOWNORMAL);
  void Fonts();
  void Colors();
  void Layout();              // places the edit box and the page
  void Redraw(bool all = false);
  void Paint(HDC dc);
  void PaintNtp(HDC dc, const RECT& r);
  void PaintCrash(HDC dc, const RECT& r);
  Hot At(POINT p) const;
  void Click(const Hot& h, bool middle, bool ctrl, bool shift);
  void SetFull(bool on);
  void UpdateTip(const Hot& h);

  // Address bar (omnibox.cpp)
  void ShowUrl(bool force = false);
  void FocusOmni(bool selectAll = true);
  std::wstring EditText() const;
  void OmniChanged();
  void OmniGo(bool newTab, bool addCom, bool newWindow);
  bool OmniKey(UINT vk);
  void BuildSuggestions(bool sameText = false);  // sameText: only the list changes, not what's in the box
  void ShowList();
  void HideList();
  void PaintList(HDC dc);
  void Pick(int i, bool newTab, bool newWindow);

  void OfferLast();
  void PlaceOffer();
  void CloseOffer();
  void PaintOffer(HDC dc);

  bool Find(int dir);
  void FindChanged();
  void CloseFind();
  bool FindKey(UINT vk);
  void PaintFind(HDC dc);

  // Menus (menus.cpp)
  void MainMenu(POINT at);
  void TabMenu(int i, POINT at);
  void ExtMenu(POINT at);
  void ExtItemMenu(const std::wstring& id, POINT at);
  void AvatarMenu(POINT at);
  void BookmarkMenu(int id, POINT at);
  void BookmarkFolderMenu(const Bookmark& f, POINT at);
  void HistoryMenu(bool back, POINT at);
  void PickMenu(const std::vector<std::pair<std::wstring, std::function<void()>>>& items, POINT at);
  void FillLogin(POINT at);   // passwords.cpp
};

struct App {
  std::wstring dataDir;
  std::wstring chromeDir;             // tests only: a Chrome folder other than the real one
  HWND msg = nullptr;                       // hidden window for posted work and single-instance messages
  Settings set;
  std::vector<std::unique_ptr<Profile>> profiles;
  std::vector<std::unique_ptr<Window>> windows;
  std::vector<ClosedTab> closed;
  Json last, place;                         // last time's windows, until they're opened again; where the first one was
  ComPtr<ICoreWebView2Environment> env;
  bool engineStarting = false, quitting = false, sessionDirty = false, inMenu = false;
  std::vector<std::function<void()>> whenEngine;
  std::wstring engineVersion;
  size_t memoryMb = 0;
  int nextTab = 1;
  Window* front = nullptr;                  // last window that was in front
};
extern App g;

// app.cpp
void Post(std::function<void()> f);                       // run later on the main thread
void Background(std::function<void()> f);                 // run on a worker thread
void Later(int ms, std::function<void()> f);              // run on the main thread after a while
void Log(const wchar_t* f, ...);
Profile* AddProfile(const std::wstring& id, const std::wstring& name, int color);
Profile* FindProfile(const std::wstring& id);
void SaveProfiles();
std::wstring IconFile(const std::wstring& profileDir, const std::wstring& host);
void SaveSession();
bool OpenSession(const Json& windows, Window* into = nullptr);  // as SaveSession wrote them
void AddResting(Window* w, const std::vector<NavEntry>& v);  // tabs that load when they're picked

// last.cpp
void TakeLast();
int LastTabs();          // how many there are to open again
void ReopenLast(Window* w);
void ForgetLast(Profile* p);

// cookies.cpp: the cookies that end with a session
bool LastPage(Tab* t);   // is it the only page its profile has open?
void KeepCookies(Profile* p, ICoreWebView2* web, std::function<void()> then);
void RestoreCookies(Tab* t, std::function<void()> then);
void ForgetCookies(Profile* p);
bool Crypt(std::string in, std::string& out, bool protect);  // for this Windows account, or back
void KeepAllCookies();
void KeepAllCookies(std::function<void()> then);
void WithEngine(std::function<void()> f);
Window* NewWindow(Profile* p, bool incognito, const RECT* where = nullptr);
Window* FindWindowOf(HWND h);
void CloseWindowNow(Window* w);
void Quit();

// tabs.cpp
Tab* NewTab(Window* w, const std::wstring& url, bool front, int at = -1, Tab* opener = nullptr,
            ICoreWebView2NewWindowRequestedEventArgs* args = nullptr);
void Activate(Window* w, Tab* t);
void CloseTab(Tab* t, bool remember = true);
void MoveTab(Window* w, int from, int to);
void MoveToWindow(Tab* t, Window* to, int at);
void Go(Tab* t, const std::wstring& url, bool typed = false);
void GoBack(Tab* t);
void GoForward(Tab* t);
void Reload(Tab* t, bool hard);
void ReopenClosed(Window* w);
void ShowDownloads(Window* w);
void ApplyZoom(Tab* t);                                   // what the person last used on this site
void SleepTab(Tab* t);
void FreeTab(Tab* t, bool force = false);
Tab* TabById(int id);
void FindCounted(int tab);
void WireFind(Tab* t);
bool HandleKey(Window* w, UINT vk, bool ctrl, bool shift, bool alt, bool fromPage);
void MemoryTick();
size_t MeasureMb();
size_t ChromeMb(int* processes);
void SetIcon(Tab* t, const std::string& png);
void ApplyWindowVisible(Window* w);
void Toast(Window* w, const std::wstring& text);

// pages.cpp
bool IsOwnPage(const std::wstring& url);
std::wstring ToEngine(const std::wstring& url);           // feather://settings -> the address the engine sees
std::wstring FromEngine(const std::wstring& url);
void ShowExts(Profile* p);  // on the page of extensions, where it's open
std::string PageFor(Profile* p, const std::wstring& url, std::wstring& type);
void PageMessage(Tab* t, const Json& m);
void ChangeSettings(Json v);                              // takes over what `v` has, everywhere
void OpenOwn(Window* w, const std::wstring& name);        // e.g. "settings"; reuses an open one

// extensions.cpp
void ShowExtension(Window* w, const std::wstring& id, RECT anchor);
void HideExtension();
bool ExtensionPopupOpen();
void InstallFolder(Profile* p, const std::wstring& dir, bool fromStore, std::function<void(std::wstring err, std::wstring name)> done);
void InstallCrx(Profile* p, const std::string& crx, const std::string& wantId, bool fromStore, std::function<void(std::wstring err, std::wstring name)> done);
void InstallFromStore(Profile* p, const std::wstring& id, std::function<void(std::wstring err, std::wstring name)> done);
void RemoveExtension(Profile* p, const std::wstring& id);
void EnableExtension(Profile* p, const std::wstring& id, bool on);
void UpdateExtensions(Profile* p, std::function<void(int updated, std::wstring err)> done);
std::wstring StoreId(const std::wstring& url);            // extension id on a Chrome Web Store page, or ""
// Runs `f` with the engine's side of a profile, or null if there is none.
void WithProfile(Profile* p, std::function<void(ICoreWebView2Profile*)> f);
// For adding an extension: the answer is lost when the view it was asked through closes, as any page can.
void WithHiddenView(Profile* p, std::function<void(ICoreWebView2Profile*)> f);
std::function<void()> HoldHiddenView(Profile* p);  // keeps it open until the function is called
void SyncProfile(Profile* p);                            // once per run: settings, and any extension the engine has lost
void ApplyProfileSettings();
bool ReadManifest(const std::wstring& dir, ExtInfo& e, std::wstring& err);
// Runs `f` with the engine's side of an extension, or null if it hasn't got it.
void WithEngineExt(Profile* p, const std::wstring& id, std::function<void(ICoreWebView2BrowserExtension*)> f);

// adblock.cpp
bool AdsAllowed(const std::wstring& url);                 // by the person, on this page's site
void SwitchAds(Tab* t);
void WhenAdsReady(Tab* t, std::function<void()> f);   // five seconds at most
bool AskAgain(Tab* t, int why);                           // for a page that failed; false if it's not the ad blocker's fault
void SyncAdblock(Profile* p, std::function<void()> done, int patience = 40);
void SyncAdblock();                                       // after a change in the settings

// passwords.cpp
const std::vector<Login>& Logins(Profile* p);
bool HasLogin(Profile* p, const std::wstring& url);
int ImportPasswords(Profile* p, const std::wstring& file);
void RemoveLogin(Profile* p, const std::wstring& origin, const std::wstring& user);
void ClearLogins(Profile* p, double since);

// import.cpp
Json ScanChrome();
// `step` hears about each extension before it's added: which one, of how many.
void ImportChrome(Profile* p, const Json& what, std::function<void(std::wstring name, int at, int of)> step, std::function<void(Json result)> done);

// gfx.cpp
HBITMAP PngToBitmap(const std::string& png, int size);
Theme MakeTheme(bool dark, bool incognito);
bool SystemDark();
