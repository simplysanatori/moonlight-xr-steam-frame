// Moonlight XR for Frame: imports the client identity and the paired hosts of Moonlight Qt into
// ~/.config/moonlight-xr. Replaces backend/seed_moonlight_qt.py. Read-only on the Qt side. Parses Qt's
// QSettings INI dialect (quoted strings, C escapes, @ByteArray(...)). Never prints the private key or
// full certificates: only SHA-256 fingerprints and lengths. GPLv3.
//
//   mlxr-frame-tools seed-moonlight-qt [--conf FILE] [--dest DIR] [--force]
#pragma once

#include <map>
#include <string>
#include <vector>

namespace mlxr {
namespace seedqt {

// A decoded settings value: bytes for @ByteArray(...), else text.
struct Value {
    bool isBytes = false;
    std::string data;   // the bytes, or the text as UTF-8
};

// Qt's iniUnescapedStringImpl on a raw value, as code points (the file's UTF-8 decoded with Python's
// surrogateescape: a byte that is not UTF-8 is U+DC00 + byte).
std::vector<unsigned> qtUnescape(const std::string& raw);
Value decodeValue(const std::string& raw);
std::string asText(const Value& v);   // bytes decoded as UTF-8 with replacement

typedef std::map<std::string, std::map<std::string, std::string>> Ini;
Ini parseIni(const std::string& text);

// SHA-256 (hex) of the first certificate in a PEM; "" when none or not base64.
std::string pemFingerprint(const std::string& pem);
bool looksLikeKey(const std::string& bytes);

int run(const std::vector<std::string>& args);

}  // namespace seedqt
}  // namespace mlxr
