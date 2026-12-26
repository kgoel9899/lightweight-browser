#include "json.h"

#include <cmath>
#include <cwchar>

static void Quote(std::wstring& r, const std::wstring& s) {
  r += L'"';
  for (wchar_t c : s) {
    switch (c) {
      case L'"': r += L"\\\""; break;
      case L'\\': r += L"\\\\"; break;
      case L'\n': r += L"\\n"; break;
      case L'\r': r += L"\\r"; break;
      case L'\t': r += L"\\t"; break;
      default:
        // '<' and the two line separators are escaped so the text is also safe inside a script.
        if (c < 0x20 || c == L'<' || c == 0x2028 || c == 0x2029) {
          wchar_t b[8];
          swprintf(b, 8, L"\\u%04x", (unsigned)c);
          r += b;
        } else r += c;
    }
  }
  r += L'"';
}

void Json::Write(std::wstring& r, bool pretty, int depth) const {
  auto nl = [&](int d) { if (pretty) { r += L'\n'; r.append(d * 2, L' '); } };
  switch (type) {
    case Null: r += L"null"; break;
    case Bool: r += b ? L"true" : L"false"; break;
    case Number: {
      wchar_t t[40];
      if (std::floor(n) == n && std::fabs(n) < 9e15) swprintf(t, 40, L"%lld", (long long)n);
      else swprintf(t, 40, L"%.17g", n);
      r += t;
      break;
    }
    case String: Quote(r, s); break;
    case Array:
      r += L'[';
      for (size_t i = 0; i < a.size(); ++i) {
        if (i) r += L',';
        nl(depth + 1);
        a[i].Write(r, pretty, depth + 1);
      }
      if (!a.empty()) nl(depth);
      r += L']';
      break;
    case Object:
      r += L'{';
      for (size_t i = 0; i < o.size(); ++i) {
        if (i) r += L',';
        nl(depth + 1);
        Quote(r, o[i].first);
        r += pretty ? L": " : L":";
        o[i].second.Write(r, pretty, depth + 1);
      }
      if (!o.empty()) nl(depth);
      r += L'}';
      break;
  }
}

namespace {
struct Parser {
  const wchar_t* p;
  const wchar_t* e;
  int depth = 0;

  void Space() {
    for (;;) {
      while (p < e && (*p == L' ' || *p == L'\n' || *p == L'\r' || *p == L'\t' || *p == 0xFEFF)) ++p;
      // Extension manifests may contain // and /* */ comments; Chrome allows them.
      if (p + 1 < e && p[0] == L'/' && p[1] == L'/') { while (p < e && *p != L'\n') ++p; continue; }
      if (p + 1 < e && p[0] == L'/' && p[1] == L'*') {
        p += 2;
        while (p + 1 < e && !(p[0] == L'*' && p[1] == L'/')) ++p;
        p = p + 2 <= e ? p + 2 : e;
        continue;
      }
      return;
    }
  }
  bool Word(const wchar_t* w) {
    size_t n = wcslen(w);
    if ((size_t)(e - p) < n || wcsncmp(p, w, n)) return false;
    p += n;
    return true;
  }
  bool Str(std::wstring& s) {
    if (p >= e || *p != L'"') return false;
    ++p;
    while (p < e && *p != L'"') {
      if (*p != L'\\') { s += *p++; continue; }
      if (++p >= e) return false;
      wchar_t c = *p++;
      switch (c) {
        case L'n': s += L'\n'; break;
        case L't': s += L'\t'; break;
        case L'r': s += L'\r'; break;
        case L'b': s += L'\b'; break;
        case L'f': s += L'\f'; break;
        case L'u': {
          if (e - p < 4) return false;
          unsigned v = 0;
          for (int i = 0; i < 4; ++i) {
            wchar_t h = *p++;
            v <<= 4;
            if (h >= L'0' && h <= L'9') v |= h - L'0';
            else if (h >= L'a' && h <= L'f') v |= h - L'a' + 10;
            else if (h >= L'A' && h <= L'F') v |= h - L'A' + 10;
            else return false;
          }
          s += (wchar_t)v;
          break;
        }
        default: s += c;
      }
    }
    if (p >= e) return false;
    ++p;
    return true;
  }
  bool Value(Json& v) {
    if (++depth > 200) return false;
    bool ok = Inner(v);
    --depth;
    return ok;
  }
  bool Inner(Json& v) {
    Space();
    if (p >= e) return false;
    if (*p == L'{') {
      v = Json::Obj();
      ++p;
      for (;;) {
        Space();
        if (p < e && *p == L'}') { ++p; return true; }
        std::wstring k;
        if (!Str(k)) return false;
        Space();
        if (p >= e || *p++ != L':') return false;
        v.o.emplace_back(std::move(k), Json());
        if (!Value(v.o.back().second)) return false;
        Space();
        if (p < e && *p == L',') { ++p; continue; }
        if (p < e && *p == L'}') { ++p; return true; }
        return false;
      }
    }
    if (*p == L'[') {
      v = Json::Arr();
      ++p;
      for (;;) {
        Space();
        if (p < e && *p == L']') { ++p; return true; }
        v.a.emplace_back();
        if (!Value(v.a.back())) return false;
        Space();
        if (p < e && *p == L',') { ++p; continue; }
        if (p < e && *p == L']') { ++p; return true; }
        return false;
      }
    }
    if (*p == L'"') { v = Json(L""); return Str(v.s); }
    if (Word(L"true")) { v = Json(true); return true; }
    if (Word(L"false")) { v = Json(false); return true; }
    if (Word(L"null")) { v = Json(); return true; }
    std::wstring num;
    while (p < e && (iswdigit(*p) || wcschr(L"+-.eE", *p)) && *p) num += *p++;
    if (num.empty()) return false;
    v = Json(wcstod(num.c_str(), nullptr));
    return true;
  }
};
}  // namespace

bool Json::Parse(const std::wstring& text, Json& out) {
  Parser q{text.data(), text.data() + text.size()};
  Json v;
  if (!q.Value(v)) return false;
  q.Space();
  if (q.p != q.e) return false;
  out = std::move(v);
  return true;
}
