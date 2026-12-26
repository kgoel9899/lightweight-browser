#include "crx.h"

#include <windows.h>
#include <bcrypt.h>
#include <wincrypt.h>
#include <zlib.h>

#include <vector>

#include "util.h"

std::string Base64(const void* data, size_t n) {
  static const char* T = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  const uint8_t* p = (const uint8_t*)data;
  std::string r;
  for (size_t i = 0; i < n; i += 3) {
    uint32_t v = p[i] << 16 | (i + 1 < n ? p[i + 1] << 8 : 0) | (i + 2 < n ? p[i + 2] : 0);
    r += T[v >> 18];
    r += T[v >> 12 & 63];
    r += i + 1 < n ? T[v >> 6 & 63] : '=';
    r += i + 2 < n ? T[v & 63] : '=';
  }
  return r;
}

bool UnBase64(const std::string& s, std::string& out) {
  out.clear();
  uint32_t v = 0;
  int bits = 0;
  for (char c : s) {
    int d;
    if (c >= 'A' && c <= 'Z') d = c - 'A';
    else if (c >= 'a' && c <= 'z') d = c - 'a' + 26;
    else if (c >= '0' && c <= '9') d = c - '0' + 52;
    else if (c == '+') d = 62;
    else if (c == '/') d = 63;
    else if (c == '=' || c == '\n' || c == '\r' || c == ' ') continue;
    else return false;
    v = v << 6 | d;
    bits += 6;
    if (bits >= 8) { bits -= 8; out += (char)(v >> bits & 255); }
  }
  return true;
}

std::string ExtensionIdFromKey(const std::string& der) {
  auto h = Sha256(der.data(), der.size());
  std::string id;
  for (size_t i = 0; i < 16 && i < h.size(); ++i) {
    id += (char)('a' + (h[i] >> 4));
    id += (char)('a' + (h[i] & 15));
  }
  return id;
}

namespace {
uint32_t U32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
uint32_t U16(const uint8_t* p) { return p[0] | p[1] << 8; }

// Just enough of the protocol buffer format for the CRX3 header.
struct Proto {
  const uint8_t *p, *e;
  bool Varint(uint64_t& v) {
    v = 0;
    for (int sh = 0; sh < 64 && p < e; sh += 7) {
      uint8_t b = *p++;
      v |= (uint64_t)(b & 127) << sh;
      if (!(b & 128)) return true;
    }
    return false;
  }
  // Next length-delimited field; other kinds are skipped. False at the end or on bad data.
  bool Next(uint32_t& field, std::string& data) {
    while (p < e) {
      uint64_t tag, n;
      if (!Varint(tag)) return false;
      switch (tag & 7) {
        case 0: if (!Varint(n)) return false; break;
        case 1: if (e - p < 8) return false; p += 8; break;
        case 5: if (e - p < 4) return false; p += 4; break;
        case 2:
          if (!Varint(n) || n > (uint64_t)(e - p)) return false;
          field = (uint32_t)(tag >> 3);
          data.assign((const char*)p, (size_t)n);
          p += n;
          return true;
        default: return false;
      }
    }
    return false;
  }
};

bool VerifyRsaSha256(const std::string& der, const std::string& sig, const std::vector<uint8_t>& hash) {
  CERT_PUBLIC_KEY_INFO* info = nullptr;
  DWORD n = 0;
  if (!CryptDecodeObjectEx(X509_ASN_ENCODING, X509_PUBLIC_KEY_INFO, (const BYTE*)der.data(), (DWORD)der.size(),
                           CRYPT_DECODE_ALLOC_FLAG, nullptr, &info, &n))
    return false;
  BCRYPT_KEY_HANDLE key = nullptr;
  bool ok = CryptImportPublicKeyInfoEx2(X509_ASN_ENCODING, info, 0, nullptr, &key);
  LocalFree(info);
  if (!ok) return false;
  BCRYPT_PKCS1_PADDING_INFO pad = {BCRYPT_SHA256_ALGORITHM};
  ok = BCryptVerifySignature(key, &pad, (PUCHAR)hash.data(), (ULONG)hash.size(), (PUCHAR)sig.data(), (ULONG)sig.size(),
                             BCRYPT_PAD_PKCS1) == 0;
  BCryptDestroyKey(key);
  return ok;
}
}  // namespace

bool CrxVerify(const std::string& crx, std::string& id, std::string& zip, std::string& keyB64, std::wstring& err) {
  const uint8_t* d = (const uint8_t*)crx.data();
  if (crx.size() < 16 || memcmp(d, "Cr24", 4)) { err = L"This isn't an extension package."; return false; }
  if (U32(d + 4) != 3) { err = L"This package uses an old format that Chrome no longer accepts either."; return false; }
  uint32_t hlen = U32(d + 8);
  if (hlen > crx.size() - 12) { err = L"The package is damaged."; return false; }
  std::string header = crx.substr(12, hlen);
  zip = crx.substr(12 + hlen);

  struct Proof { std::string key, sig; };
  std::vector<Proof> rsa;
  std::string signedData, data;
  uint32_t f;
  Proto top{(const uint8_t*)header.data(), (const uint8_t*)header.data() + header.size()};
  while (top.Next(f, data)) {
    if (f == 2) {  // sha256_with_rsa
      Proto in{(const uint8_t*)data.data(), (const uint8_t*)data.data() + data.size()};
      Proof pr;
      std::string v;
      uint32_t g;
      while (in.Next(g, v)) { if (g == 1) pr.key = v; else if (g == 2) pr.sig = v; }
      rsa.push_back(pr);
    } else if (f == 10000) signedData = data;
  }
  std::string crxId;
  {
    Proto in{(const uint8_t*)signedData.data(), (const uint8_t*)signedData.data() + signedData.size()};
    uint32_t g;
    std::string v;
    while (in.Next(g, v)) if (g == 1) crxId = v;
  }
  if (crxId.size() != 16) { err = L"The package doesn't say which extension it is."; return false; }
  std::string idText;
  for (unsigned char c : crxId) { idText += (char)('a' + (c >> 4)); idText += (char)('a' + (c & 15)); }
  if (!id.empty() && id != idText) { err = L"The package is for a different extension."; return false; }

  std::string signedBytes("CRX3 SignedData\0", 16);
  uint32_t sl = (uint32_t)signedData.size();
  for (int i = 0; i < 4; ++i) signedBytes += (char)(sl >> (8 * i) & 255);
  signedBytes += signedData;
  signedBytes += zip;
  auto hash = Sha256(signedBytes.data(), signedBytes.size());
  if (hash.size() != 32) { err = L"Windows couldn't check the signature."; return false; }
  bool mine = false;
  for (auto& pr : rsa) {
    // Every signature must hold, and one of them must come from the extension's own key.
    if (!VerifyRsaSha256(pr.key, pr.sig, hash)) { err = L"The package's signature doesn't match its contents."; return false; }
    if (ExtensionIdFromKey(pr.key) == idText) { mine = true; keyB64 = Base64(pr.key.data(), pr.key.size()); }
  }
  if (!mine) { err = L"The package isn't signed by this extension's owner."; return false; }
  id = idText;
  return true;
}

bool Unzip(const std::string& z, const std::wstring& dir, std::wstring& err) {
  const uint8_t* d = (const uint8_t*)z.data();
  const size_t n = z.size();
  err = L"The package is damaged.";
  if (n < 22) return false;
  size_t eocd = std::string::npos;
  for (size_t i = n - 22;; --i) {
    if (U32(d + i) == 0x06054b50) { eocd = i; break; }
    if (i == 0 || n - i > 66000) break;
  }
  if (eocd == std::string::npos) return false;
  uint32_t count = U16(d + eocd + 10), at = U32(d + eocd + 16);
  uint64_t total = 0;
  if (!MakeDirs(dir)) { err = L"Couldn't create the extension's folder."; return false; }
  for (uint32_t i = 0; i < count; ++i) {
    if ((uint64_t)at + 46 > n || U32(d + at) != 0x02014b50) return false;
    uint32_t method = U16(d + at + 10), crc = U32(d + at + 16), csize = U32(d + at + 20), usize = U32(d + at + 24);
    uint32_t nl = U16(d + at + 28), xl = U16(d + at + 30), cl = U16(d + at + 32), lh = U32(d + at + 42);
    if ((uint64_t)at + 46 + nl > n) return false;
    std::string name((const char*)d + at + 46, nl);
    at += 46 + nl + xl + cl;
    if ((uint64_t)lh + 30 > n || U32(d + lh) != 0x04034b50) return false;
    uint64_t body = (uint64_t)lh + 30 + U16(d + lh + 26) + U16(d + lh + 28);
    if (body + csize > n) return false;
    total += usize;
    if (total > (1ull << 30)) { err = L"The extension is too big."; return false; }

    std::wstring rel = Replace(Wide(name), L"/", L"\\");
    bool folder = !rel.empty() && rel.back() == L'\\';
    while (!rel.empty() && rel.back() == L'\\') rel.pop_back();
    if (rel.empty()) continue;
    // No absolute paths, drive letters or "..".
    bool bad = rel[0] == L'\\' || rel.find(L':') != std::wstring::npos;
    std::wstring first;
    for (size_t s = 0; s <= rel.size();) {
      size_t e = rel.find(L'\\', s);
      if (e == std::wstring::npos) e = rel.size();
      std::wstring part = rel.substr(s, e - s);
      if (part == L".." || part == L"." || part.empty()) bad = true;
      if (s == 0) first = part;
      s = e + 1;
    }
    if (bad) { err = L"The package has an unsafe file name in it."; return false; }
    if (first == L"_metadata") continue;  // the store's own records; the engine refuses folders that have it
    std::wstring path = Join(dir, rel);
    if (folder) { MakeDirs(path); continue; }
    size_t sl = path.find_last_of(L'\\');
    if (!MakeDirs(path.substr(0, sl))) { err = L"Couldn't create the extension's folder."; return false; }

    std::string out(usize, 0);
    if (method == 0) {
      if (csize != usize) return false;
      out.assign((const char*)d + body, usize);
    } else if (method == 8) {
      z_stream zs = {};
      if (inflateInit2(&zs, -MAX_WBITS) != Z_OK) return false;
      zs.next_in = (Bytef*)(d + body);
      zs.avail_in = csize;
      Bytef dummy;
      zs.next_out = usize ? (Bytef*)&out[0] : &dummy;
      zs.avail_out = usize ? usize : 1;
      int r = inflate(&zs, Z_FINISH);
      bool good = r == Z_STREAM_END && zs.total_out == usize;
      inflateEnd(&zs);
      if (!good) return false;
    } else return false;
    if (crc32(0, (const Bytef*)out.data(), (uInt)out.size()) != crc) return false;
    if (!WriteAll(path, out)) { err = L"Couldn't write the extension's files."; return false; }
  }
  err.clear();
  return true;
}
