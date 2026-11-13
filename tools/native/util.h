// Moonlight XR for Frame: small shared helpers of the native helpers (files, base64, SHA-256). GPLv3.
#pragma once

#include <string>
#include <vector>

namespace mlxr {

bool readFile(const std::string& path, std::string& out);
bool isFile(const std::string& path);
bool isDir(const std::string& path);
bool pathExists(const std::string& path);
// mkdir -p; mode applies to directories it creates. False on failure.
bool makeDirs(const std::string& path, unsigned mode = 0755);
// Writes through a temporary file in the same directory and renames it over `path`; mode is the file's.
bool writeFileAtomic(const std::string& path, const std::string& data, unsigned mode = 0644);
// Same bytes already there: leaves the file alone and returns false; otherwise writes (making the
// directory) and returns true. Failure to write: sets `failed`.
bool writeIfChanged(const std::string& path, const std::string& data, bool& failed);
std::string joinPath(const std::string& a, const std::string& b);
std::string homeDir();
std::string getEnv(const char* name, const std::string& fallback = "");
bool hasEnv(const char* name);
std::vector<std::string> listDir(const std::string& path);   // names, sorted; empty when unreadable
std::string stripTrailingSlashes(std::string p);

std::string base64Encode(const std::string& in);
// Standard alphabet, whitespace ignored; false on a bad character or length.
bool base64Decode(const std::string& in, std::string& out);
std::string sha256Hex(const std::string& data);
std::string toHex(const unsigned char* p, size_t n);

}  // namespace mlxr
