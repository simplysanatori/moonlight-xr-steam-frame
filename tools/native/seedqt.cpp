// Moonlight XR for Frame: the Moonlight Qt import. GPLv3. See seedqt.h.
#include "seedqt.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/stat.h>
#include <unistd.h>

#include "util.h"

namespace mlxr {
namespace seedqt {

namespace {

const char* const kFlatpakConf = "/.var/app/com.moonlight_stream.Moonlight/config/Moonlight Game Streaming Project/Moonlight.conf";
const char* const kNativeConf = "/.config/Moonlight Game Streaming Project/Moonlight.conf";

std::string strip(const std::string& s, const char* set = " \t\r\n\v\f") {
    size_t b = s.find_first_not_of(set), e = s.find_last_not_of(set);
    return b == std::string::npos ? std::string() : s.substr(b, e - b + 1);
}

// UTF-8 to code points, an undecodable byte becoming U+DC00 + byte (surrogateescape)
std::vector<unsigned> decodeUtf8Escape(const std::string& s) {
    std::vector<unsigned> out;
    size_t i = 0;
    while (i < s.size()) {
        unsigned char c = s[i];
        int n = c < 0x80 ? 0 : (c >= 0xC2 && c < 0xE0) ? 1 : (c >= 0xE0 && c < 0xF0) ? 2 : (c >= 0xF0 && c < 0xF5) ? 3 : -1;
        if (n == 0) { out.push_back(c); i++; continue; }
        if (n > 0 && i + (size_t)n < s.size()) {
            unsigned cp = c & (0x3F >> n);
            bool ok = true;
            for (int k = 1; k <= n; k++) {
                unsigned char cc = s[i + k];
                if ((cc & 0xC0) != 0x80) { ok = false; break; }
                cp = cp << 6 | (cc & 0x3F);
            }
            bool overlong = (n == 2 && cp < 0x800) || (n == 3 && (cp < 0x10000 || cp > 0x10FFFF)) || (cp >= 0xD800 && cp < 0xE000);
            if (ok && !overlong) { out.push_back(cp); i += n + 1; continue; }
        }
        out.push_back(0xDC00 + c);
        i++;
    }
    return out;
}

void putUtf8(std::string& out, unsigned cp) {
    if (cp >= 0xDC80 && cp <= 0xDCFF) { out += (char)(cp - 0xDC00); return; }   // surrogateescape back
    if (cp < 0x80) out += (char)cp;
    else if (cp < 0x800) { out += (char)(0xC0 | cp >> 6); out += (char)(0x80 | (cp & 63)); }
    else if (cp < 0x10000) { out += (char)(0xE0 | cp >> 12); out += (char)(0x80 | (cp >> 6 & 63)); out += (char)(0x80 | (cp & 63)); }
    else { out += (char)(0xF0 | cp >> 18); out += (char)(0x80 | (cp >> 12 & 63)); out += (char)(0x80 | (cp >> 6 & 63)); out += (char)(0x80 | (cp & 63)); }
}

bool isHex(unsigned c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
bool isOct(unsigned c) { return c >= '0' && c <= '7'; }

std::string lower(std::string s) { for (char& c : s) c = (char)std::tolower((unsigned char)c); return s; }

bool isLoopback(const std::string& a) { return a.compare(0, 4, "127.") == 0 || a == "::1" || a == "localhost"; }

std::string safeName(const std::string& uuid) {
    std::string u = uuid.empty() ? "host" : uuid, out;
    for (unsigned char c : u) {
        if (std::isalnum(c) && c < 0x80) out += (char)c;
        else if (c == '_' || c == '-') out += (char)c;
        else if ((c & 0xC0) != 0x80) out += '_';   // one underscore per character
    }
    return out;
}

std::string oneLine(std::string s) {
    for (char& c : s) if (c == '\n' || c == '\r') c = ' ';
    return s;
}

struct Host {
    std::string uuid;
    std::map<std::string, std::string> f;
};

std::vector<Host> readHostsIni(const std::string& path) {
    std::vector<Host> hosts;
    std::string text;
    if (!readFile(path, text)) return hosts;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t nl = text.find('\n', pos);
        std::string line = strip(text.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos));
        pos = nl == std::string::npos ? text.size() : nl + 1;
        if (line.empty() || line[0] == '#' || line[0] == ';') continue;
        if (line[0] == '[') {
            size_t e = line.find(']');
            hosts.push_back(Host{e == std::string::npos ? line.substr(1) : line.substr(1, e - 1), {}});
        } else if (!hosts.empty()) {
            size_t eq = line.find('=');
            if (eq != std::string::npos) hosts.back().f[strip(line.substr(0, eq))] = strip(line.substr(eq + 1));
        }
    }
    return hosts;
}

bool writeHostsIni(const std::string& path, const std::vector<Host>& hosts) {
    std::string out = "# Moonlight XR hosts. Pinned server certificates live in servercerts/.\n";
    for (const Host& h : hosts) {
        std::string u = oneLine(h.uuid);
        std::replace(u.begin(), u.end(), ']', '_');
        out += "\n[" + u + "]\n";
        for (const char* k : {"name", "address", "extra_addresses", "mac", "http_port", "https_port", "cert"}) {
            auto it = h.f.find(k);
            if (it != h.f.end() && !it->second.empty()) out += std::string(k) + " = " + oneLine(it->second) + "\n";
        }
    }
    return writeFileAtomic(path, out, 0600);
}

int toInt(const std::string& s, int fallback) {
    std::string t = strip(s);
    if (t.empty()) return fallback;
    char* end = nullptr;
    long v = std::strtol(t.c_str(), &end, 10);
    return *end ? fallback : (int)v;
}

}  // namespace

std::vector<unsigned> qtUnescape(const std::string& rawUtf8) {
    std::vector<unsigned> raw = decodeUtf8Escape(rawUtf8), out;
    size_t i = 0, n = raw.size();
    while (i < n) {
        unsigned c = raw[i];
        if (c == '"') { i++; }
        else if (c == '\\') {
            i++;
            if (i >= n) break;
            unsigned e = raw[i++];
            switch (e) {
            case 'a': out.push_back(7); break;
            case 'b': out.push_back(8); break;
            case 'f': out.push_back(12); break;
            case 'n': out.push_back(10); break;
            case 'r': out.push_back(13); break;
            case 't': out.push_back(9); break;
            case 'v': out.push_back(11); break;
            case '\'': out.push_back(39); break;
            case '"': out.push_back(34); break;
            case '?': out.push_back(63); break;
            case '\\': out.push_back(92); break;
            case 'x': {
                size_t j = i;
                while (j < n && isHex(raw[j])) j++;
                unsigned long v = 0;
                for (size_t k = i; k < j; k++) { unsigned d = raw[k] <= '9' ? raw[k] - '0' : (raw[k] | 0x20) - 'a' + 10; v = (v << 4 | d) & 0xFFFFFFFFul; }
                out.push_back((unsigned)(v & 0xFFFF));
                i = j;
                break;
            }
            default:
                if (isOct(e)) {
                    size_t j = i;
                    while (j < n && j < i + 2 && isOct(raw[j])) j++;
                    unsigned v = e - '0';
                    for (size_t k = i; k < j; k++) v = v * 8 + (raw[k] - '0');
                    out.push_back(v & 0xFFFF);
                    i = j;
                } else out.push_back(e);
            }
        } else { out.push_back(c); i++; }
    }
    return out;
}

Value decodeValue(const std::string& raw) {
    std::vector<unsigned> cps = qtUnescape(strip(raw));
    static const char kPre[] = "@ByteArray(";
    size_t pre = sizeof kPre - 1;
    Value v;
    bool isBA = cps.size() >= pre + 1 && cps.back() == ')';
    for (size_t k = 0; isBA && k < pre; k++) if (cps[k] != (unsigned)kPre[k]) isBA = false;
    if (isBA) {
        v.isBytes = true;
        bool latin = true;
        for (size_t k = pre; k + 1 < cps.size(); k++) if (cps[k] > 0xFF) latin = false;
        for (size_t k = pre; k + 1 < cps.size(); k++) {
            if (latin) v.data += (char)cps[k];
            else putUtf8(v.data, cps[k]);
        }
    } else {
        for (unsigned cp : cps) putUtf8(v.data, cp);
    }
    return v;
}

std::string asText(const Value& v) {
    if (!v.isBytes) return v.data;
    std::string out;
    for (unsigned cp : decodeUtf8Escape(v.data)) {
        if (cp >= 0xDC80 && cp <= 0xDCFF) putUtf8(out, 0xFFFD); else putUtf8(out, cp);
    }
    return out;
}

Ini parseIni(const std::string& text) {
    Ini ini;
    std::map<std::string, std::string>* cur = nullptr;
    size_t pos = 0;
    while (pos <= text.size()) {
        size_t nl = text.find('\n', pos);
        std::string line = text.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos);
        pos = nl == std::string::npos ? text.size() + 1 : nl + 1;
        while (!line.empty() && (line.back() == '\r')) line.pop_back();
        std::string t = strip(line);
        if (t.empty() || t[0] == ';' || t[0] == '#') continue;
        // ^\[(.*)\]\s*$ on the unstripped line
        if (!line.empty() && line[0] == '[') {
            std::string r = line;
            while (!r.empty() && std::isspace((unsigned char)r.back())) r.pop_back();
            if (r.size() >= 2 && r.back() == ']') { cur = &ini[r.substr(1, r.size() - 2)]; continue; }
        }
        size_t eq = line.find('=');
        if (!cur || eq == std::string::npos) continue;
        (*cur)[strip(line.substr(0, eq))] = line.substr(eq + 1);
    }
    return ini;
}

std::string pemFingerprint(const std::string& pem) {
    static const std::string kB = "-----BEGIN CERTIFICATE-----", kE = "-----END CERTIFICATE-----";
    size_t b = pem.find(kB);
    if (b == std::string::npos) return "";
    size_t e = pem.find(kE, b + kB.size());
    if (e == std::string::npos) return "";
    std::string body, der;
    static const std::string alpha = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/=";
    for (char c : pem.substr(b + kB.size(), e - b - kB.size())) if (alpha.find(c) != std::string::npos) body += c;
    if (!base64Decode(body, der)) return "";
    return sha256Hex(der);
}

bool looksLikeKey(const std::string& b) {
    for (const char* h : {"-----BEGIN PRIVATE KEY-----", "-----BEGIN RSA PRIVATE KEY-----", "-----BEGIN EC PRIVATE KEY-----"})
        if (b.find(h) != std::string::npos) return b.find("-----END") != std::string::npos;
    return false;
}

int run(const std::vector<std::string>& args) {
    std::string conf, destArg;
    bool force = false;
    for (size_t i = 0; i < args.size(); i++) {
        if (args[i] == "--conf" && i + 1 < args.size()) conf = args[++i];
        else if (args[i] == "--dest" && i + 1 < args.size()) destArg = args[++i];
        else if (args[i] == "--force") force = true;
        else {
            std::fprintf(stderr, "usage: mlxr-frame-tools seed-moonlight-qt [--conf FILE] [--dest DIR] [--force]\n"
                                 "Import the client identity and paired hosts of Moonlight Qt into ~/.config/moonlight-xr.\n");
            return args[i] == "-h" || args[i] == "--help" ? 0 : 2;
        }
    }
    if (conf.empty()) {
        for (const char* c : {kFlatpakConf, kNativeConf}) {
            std::string p = homeDir() + c;
            if (isFile(p)) { conf = p; break; }
        }
    }
    if (conf.empty() || !isFile(conf)) {
        std::printf("no Moonlight Qt config found (looked at the flatpak and native locations); nothing to import\n");
        return 3;
    }
    std::string dest = destArg;
    if (dest.empty()) dest = getEnv("MLXR_CONFIG_DIR");
    if (dest.empty()) dest = homeDir() + "/.config/moonlight-xr";
    makeDirs(dest, 0700);
    ::chmod(dest.c_str(), 0700);

    std::string text;
    readFile(conf, text);   // read-only
    Ini ini = parseIni(text);
    std::map<std::string, std::string>& gen = ini["General"];
    std::printf("source: %s (%zu bytes)\n", conf.c_str(), decodeUtf8Escape(text).size());

    // ---- identity ----
    Value cert, key;
    if (gen.count("certificate")) cert = decodeValue(gen["certificate"]); else cert.isBytes = true;
    if (gen.count("key")) key = decodeValue(gen["key"]); else key.isBytes = true;
    int rc = 0;
    if (cert.isBytes && !pemFingerprint(cert.data).empty() && key.isBytes && looksLikeKey(key.data)) {
        std::string pc = dest + "/client.pem", pk = dest + "/client.key";
        if ((pathExists(pc) || pathExists(pk)) && !force) {
            std::printf("identity: destination already has client.pem/client.key, kept (use --force to replace)\n");
        } else {
            auto nl = [](const std::string& s) { return !s.empty() && s.back() == '\n' ? s : s + "\n"; };
            writeFileAtomic(pk, nl(key.data), 0600);
            writeFileAtomic(pc, nl(cert.data), 0644);
            std::string pu = dest + "/uniqueid";
            std::string uid = gen.count("uniqueid") ? strip(asText(decodeValue(gen["uniqueid"]))) : "";
            bool hex = !uid.empty() && uid.size() <= 16 && std::all_of(uid.begin(), uid.end(), [](char c) { return isHex((unsigned char)c); });
            if (hex) {
                std::string l = lower(uid);
                writeFileAtomic(pu, std::string(16 - l.size(), '0') + l + "\n", 0600);
                std::printf("identity: unique id imported\n");
            } else if (pathExists(pu) && force) {
                ::unlink(pu.c_str());   // new keypair -> a fresh unique id is generated on first use
                std::printf("identity: Moonlight stored no unique id; a new one is created on first use\n");
            } else {
                std::printf("identity: Moonlight stored no unique id; one is created on first use\n");
            }
            std::printf("identity: imported client.pem (sha256 %s) and client.key (%zu bytes, mode 0600)\n", pemFingerprint(cert.data).c_str(), key.data.size());
        }
    } else {
        std::printf("identity: certificate/key not found or unreadable in the [General] section\n");
        rc = 4;
    }

    // ---- hosts ----
    std::map<std::string, std::string>& hs = ini["hosts"];
    std::vector<long> idxs;
    for (auto& kv : hs) {
        size_t k = 0;
        while (k < kv.first.size() && kv.first[k] >= '0' && kv.first[k] <= '9') k++;
        if (k > 0 && k < kv.first.size() && kv.first[k] == '\\') idxs.push_back(std::strtol(kv.first.substr(0, k).c_str(), nullptr, 10));
    }
    std::sort(idxs.begin(), idxs.end());
    idxs.erase(std::unique(idxs.begin(), idxs.end()), idxs.end());
    std::string iniPath = dest + "/hosts.ini";
    std::vector<Host> existing = readHostsIni(iniPath);
    int imported = 0;
    for (long i : idxs) {
        auto g = [&](const std::string& name, const std::string& def) {
            auto it = hs.find(std::to_string(i) + "\\" + name);
            if (it != hs.end()) return decodeValue(it->second);
            Value v; v.data = def; return v;
        };
        std::string uuid = strip(asText(g("uuid", "")));
        std::string name = strip(asText(g("hostname", "")));
        if (name.empty()) name = "UNKNOWN";
        if (uuid.empty()) { std::printf("host #%ld (%s): no uuid, skipped\n", i, name.c_str()); continue; }
        Value mac = g("mac", "");
        std::string macS;
        bool any = false;
        for (unsigned char b : mac.data) if (b) any = true;
        if (mac.isBytes && mac.data.size() == 6 && any)
            for (size_t k = 0; k < 6; k++) { char b[4]; std::snprintf(b, sizeof b, "%02x", (unsigned char)mac.data[k]); macS += (k ? ":" : "") + std::string(b); }
        std::vector<std::pair<std::string, int>> addrs;
        const char* pairs[4][2] = {{"manualaddress", "manualport"}, {"localaddress", "localport"}, {"remoteaddress", "remoteport"}, {"ipv6address", "ipv6port"}};
        for (auto& p : pairs) {
            std::string addr = strip(asText(g(p[0], "")));
            int port = toInt(asText(g(p[1], "47989")), 47989);
            bool dup = false;
            for (auto& a : addrs) if (a.first == addr) dup = true;
            if (!addr.empty() && !isLoopback(addr) && !dup) addrs.emplace_back(addr, port);
        }
        Value srvcert = g("srvcert", "");
        std::string fp = srvcert.isBytes ? pemFingerprint(srvcert.data) : "";
        Host rec;
        rec.uuid = uuid;
        rec.f["name"] = name;
        rec.f["mac"] = macS;
        if (!addrs.empty()) {
            rec.f["address"] = addrs[0].first;
            rec.f["http_port"] = std::to_string(addrs[0].second);
            std::string extra;
            for (size_t k = 1; k < addrs.size(); k++) extra += (k > 1 ? "," : "") + addrs[k].first;
            rec.f["extra_addresses"] = extra;
        } else {
            rec.f["address"] = "";
            rec.f["http_port"] = "47989";
        }
        rec.f["https_port"] = "47984";   // Qt does not persist it; serverinfo reports the real one
        if (!fp.empty()) {
            makeDirs(dest + "/servercerts", 0700);
            std::string rel = "servercerts/" + safeName(uuid) + ".pem";
            writeFileAtomic(dest + "/" + rel, !srvcert.data.empty() && srvcert.data.back() == '\n' ? srvcert.data : srvcert.data + "\n", 0644);
            rec.f["cert"] = rel;
        }
        bool replaced = false;
        for (Host& e : existing) if (lower(e.uuid) == lower(uuid)) { e = rec; replaced = true; break; }
        if (!replaced) existing.push_back(rec);
        imported++;
        std::vector<std::string> appIds;
        std::string pre = std::to_string(i) + "\\apps\\";
        for (auto& kv : hs) {
            if (kv.first.compare(0, pre.size(), pre) != 0) continue;
            size_t k = pre.size();
            while (k < kv.first.size() && kv.first[k] >= '0' && kv.first[k] <= '9') k++;
            if (k > pre.size() && k < kv.first.size() && kv.first[k] == '\\') appIds.push_back(kv.first.substr(pre.size(), k - pre.size()));
        }
        std::sort(appIds.begin(), appIds.end());
        appIds.erase(std::unique(appIds.begin(), appIds.end()), appIds.end());
        std::printf("host #%ld: %s uuid=%s address=%s extra=%s mac=%s paired(cert)=%s%s apps=%zu\n", i, name.c_str(), uuid.c_str(),
                    rec.f["address"].empty() ? "-" : rec.f["address"].c_str(),
                    !rec.f.count("extra_addresses") || rec.f["extra_addresses"].empty() ? "-" : rec.f["extra_addresses"].c_str(),
                    macS.empty() ? "-" : macS.c_str(), fp.empty() ? "NO" : "yes", fp.empty() ? "" : (" sha256=" + fp.substr(0, 16) + "...").c_str(), appIds.size());
    }
    if (imported) writeHostsIni(iniPath, existing);
    std::printf("hosts: %d imported into %s\n", imported, iniPath.c_str());
    return rc;
}

}  // namespace seedqt
}  // namespace mlxr
