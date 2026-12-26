#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstdint>
#include <string>
#include <vector>

#include "json.h"

// Text
std::string Utf8(const std::wstring& s);
std::wstring Wide(const std::string& s);
std::wstring Lower(std::wstring s);
std::wstring Trim(const std::wstring& s);
bool Starts(const std::wstring& s, const std::wstring& prefix);
bool Ends(const std::wstring& s, const std::wstring& suffix);
std::wstring Fmt(const wchar_t* f, ...);
std::wstring Replace(std::wstring s, const std::wstring& from, const std::wstring& to);

// Web addresses
std::wstring UrlEncode(const std::wstring& s);
std::wstring UrlScheme(const std::wstring& url);  // lower case, without ':'
std::wstring UrlHost(const std::wstring& url);    // lower case, without port
bool LooksLikeUrl(const std::wstring& typed);     // what Chrome would open rather than search for
std::wstring FixUrl(const std::wstring& typed);   // adds https:// where needed; "" if not an address
std::wstring PrettyUrl(const std::wstring& url);  // as the address bar shows it when it isn't being edited

// Files
std::wstring Join(const std::wstring& dir, const std::wstring& name);
bool Exists(const std::wstring& path);
bool IsDir(const std::wstring& path);
bool MakeDirs(const std::wstring& path);
bool ReadAll(const std::wstring& path, std::string& out);
bool WriteAll(const std::wstring& path, const std::string& data);  // via a temporary file, so never half written
bool RemoveTree(const std::wstring& dir);
std::vector<std::wstring> ListDir(const std::wstring& dir, bool dirs);
bool LoadJson(const std::wstring& path, Json& out);
bool SaveJson(const std::wstring& path, const Json& v);
std::wstring LocalAppData();
std::wstring DefaultDataDir();
std::wstring ExePath();
std::string Asset(const wchar_t* name);  // a file from shared/, stored in the program itself

// Time
double Now();  // seconds since 1970

std::vector<uint8_t> Sha256(const void* data, size_t n);

// Fetches an https address. Runs on the calling thread, so call it from a worker.
bool HttpGet(const std::wstring& url, std::string& body, size_t maxBytes);
