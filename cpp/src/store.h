// What a profile remembers: history, bookmarks and small site pictures. And the app's settings.
#pragma once
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

#include "util.h"

struct Visit {
  std::wstring url, title;
  double last = 0;
  int count = 0;   // visits
  int typed = 0;   // times it was typed or picked in the address bar
};

// History: one entry per address, kept in memory and in an append-only file.
class History {
 public:
  void Open(const std::wstring& file);
  void Add(const std::wstring& url, const std::wstring& title, double when, int visits = 1, int typed = 0);
  // Same, without touching the file: for many at once, followed by Compact().
  void AddQuiet(const std::wstring& url, const std::wstring& title, double when, int visits, int typed) { std::wstring f = std::move(file_); file_.clear(); Add(url, title, when, visits, typed); file_ = std::move(f); }
  void SetTitle(const std::wstring& url, const std::wstring& title);
  void Remove(const std::wstring& url);
  void Clear(double since);  // removes what was last visited at or after `since`
  void Compact();
  const std::vector<Visit>& All() const { return v_; }
  const Visit* Get(const std::wstring& url) const;
  // Best matches for text typed in the address bar.
  std::vector<const Visit*> Search(const std::wstring& typed, size_t max) const;
  std::vector<const Visit*> Top(size_t max) const;  // most visited sites, one per host

 private:
  void Append(const wchar_t kind, const Visit& v);
  std::wstring file_;
  std::vector<Visit> v_;
  std::unordered_map<std::wstring, size_t> at_;
  size_t lines_ = 0;
};

struct Bookmark {
  int id = 0;
  bool folder = false;
  std::wstring title, url;
  std::vector<Bookmark> kids;
};

class Bookmarks {
 public:
  void Open(const std::wstring& file);
  void Save();
  Bookmark bar, other;
  int NewId() { return ++last_; }
  Bookmark* Find(int id);
  Bookmark* FindUrl(const std::wstring& url);
  bool Remove(int id, Bookmark* out = nullptr);
  void ForEach(const std::function<void(const Bookmark&)>& f) const;
  Json ToJson() const;
  // Chrome's own bookmarks file. Returns how many were added; ones already here are skipped.
  int ImportChrome(const Json& chromeFile, const std::wstring& folderName);

 private:
  std::wstring file_;
  int last_ = 0;
};

struct Settings {
  // Start
  bool reopen = false;               // open the last tabs again without asking: see last.cpp
  bool keepCookies = true;           // also those that end with a session: see cookies.cpp
  std::vector<std::wstring> startPages;  // opened at the start, when `reopen` is off
  std::wstring home = L"";           // "" = new tab page
  bool homeButton = false;
  bool bookmarksBar = false;         // always; it always shows on the new tab page, as in Chrome
  std::wstring search = L"https://www.google.com/search?q=%s";
  std::wstring searchName = L"Google";
  bool suggest = true;               // send what's typed to Google for suggestions, as Chrome does
  // Memory
  int sleepAfter = 60;               // seconds in the background before a tab is put to sleep
  int discardAfter = 15;             // minutes in the background before its memory is freed; 0 = never
  int budgetMb = 0;                  // free background tabs once the browser is above this; 0 = automatic
  bool showMemory = true;
  std::vector<std::wstring> neverSleep;  // hosts
  int tracking = 2;                  // 1 basic, 2 balanced, 3 strict
  bool adblock = true;               // ads and trackers: see adblock.cpp
  std::vector<std::wstring> adsAllowed;  // sites where they may stay
  int theme = 0;                     // 0 follow Windows, 1 light, 2 dark
  bool passwords = true;

  void Load(const std::wstring& file);
  void Save() const;
  Json ToJson() const;
  void FromJson(const Json& j);
  std::wstring file;
};
