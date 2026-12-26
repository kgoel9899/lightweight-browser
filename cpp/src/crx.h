// Chrome extension packages (.crx): checks who signed one, and unpacks it.
#pragma once
#include <string>

// Checks that `crx` is a CRX3 package whose signature is valid and whose signing
// key belongs to extension `id` (an extension's id is a hash of its key).
// On success gives the zip part and the public key (base64).
bool CrxVerify(const std::string& crx, std::string& idInOut, std::string& zip, std::string& keyB64, std::wstring& err);

// Unpacks a zip into `dir`. Refuses names that would land outside `dir`.
bool Unzip(const std::string& zip, const std::wstring& dir, std::wstring& err);

std::string Base64(const void* data, size_t n);
bool UnBase64(const std::string& s, std::string& out);
std::string ExtensionIdFromKey(const std::string& derKey);
