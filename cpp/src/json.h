// A small JSON reader and writer (UTF-8 in and out, wide strings inside).
#pragma once
#include <map>
#include <string>
#include <utility>
#include <vector>

class Json {
 public:
  enum Type { Null, Bool, Number, String, Array, Object };
  Type type = Null;
  bool b = false;
  double n = 0;
  std::wstring s;
  std::vector<Json> a;
  std::vector<std::pair<std::wstring, Json>> o;  // keeps the order it was written in

  Json() {}
  Json(bool v) : type(Bool), b(v) {}
  Json(int v) : type(Number), n(v) {}
  Json(long long v) : type(Number), n((double)v) {}
  Json(size_t v) : type(Number), n((double)v) {}
  Json(double v) : type(Number), n(v) {}
  Json(const wchar_t* v) : type(String), s(v) {}
  Json(const std::wstring& v) : type(String), s(v) {}
  static Json Arr() { Json j; j.type = Array; return j; }
  static Json Obj() { Json j; j.type = Object; return j; }

  bool IsObject() const { return type == Object; }
  bool IsArray() const { return type == Array; }
  bool IsString() const { return type == String; }

  // Lookup that never fails: a missing key gives an empty value.
  const Json& operator[](const wchar_t* key) const {
    static const Json none;
    for (auto& kv : o) if (kv.first == key) return kv.second;
    return none;
  }
  Json* Find(const std::wstring& key) {
    for (auto& kv : o) if (kv.first == key) return &kv.second;
    return nullptr;
  }
  Json& Set(const std::wstring& key, Json v) {
    type = Object;
    if (Json* f = Find(key)) { *f = std::move(v); return *f; }
    o.emplace_back(key, std::move(v));
    return o.back().second;
  }
  void Erase(const std::wstring& key) {
    for (size_t i = 0; i < o.size(); ++i) if (o[i].first == key) { o.erase(o.begin() + i); return; }
  }
  void Push(Json v) { type = Array; a.push_back(std::move(v)); }

  std::wstring Str(const std::wstring& d = L"") const { return type == String ? s : d; }
  int Int(int d = 0) const { return type == Number ? (int)n : d; }
  double Num(double d = 0) const { return type == Number ? n : d; }
  bool Truth(bool d = false) const { return type == Bool ? b : d; }

  std::wstring Dump(bool pretty = false) const { std::wstring r; Write(r, pretty, 0); return r; }
  static bool Parse(const std::wstring& text, Json& out);

 private:
  void Write(std::wstring& r, bool pretty, int depth) const;
};
