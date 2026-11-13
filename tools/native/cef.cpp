// Moonlight XR for Frame: Steam's CEF debugging port. GPLv3. See cef.h.
#include "cef.h"

#include <algorithm>
#include <arpa/inet.h>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include "util.h"

namespace mlxr {
namespace cef {

namespace {

const char* const kUsage =
    "usage: mlxr-frame-tools cef 'expression'     print the awaited result as JSON\n"
    "       mlxr-frame-tools cef -                the same, the expression read from stdin\n"
    "       mlxr-frame-tools cef --probe          does the port answer, is SharedJSContext there, is the call the\n"
    "                                             flat launcher brings its window back with (ShowDashboard) present?\n"
    "                                             JSON; exit 0 ok, 3 unreachable, 4 the call missing\n"
    "STEAM_CEF_PORT changes the port (default 8080).\n";

// The call the flat launcher brings its window back with after a stream
const char* const kApiName = "ShowDashboard";
const char* const kApiPath = "SteamClient.OpenVR.VROverlay.ShowDashboard";

class Socket {
public:
    ~Socket() { if (fd_ >= 0) ::close(fd_); }
    void connect(const std::string& host, int port, int timeoutS) {
        fd_ = ::socket(AF_INET, SOCK_STREAM, 0);
        if (fd_ < 0) throw CefUnreachable("no socket");
        timeval tv{timeoutS, 0};
        setsockopt(fd_, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        setsockopt(fd_, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_port = htons((uint16_t)port);
        inet_pton(AF_INET, host == "localhost" ? "127.0.0.1" : host.c_str(), &a.sin_addr);
        if (::connect(fd_, (sockaddr*)&a, sizeof a) != 0) throw CefUnreachable(std::strerror(errno));
    }
    void sendAll(const std::string& d) {
        size_t done = 0;
        while (done < d.size()) {
            ssize_t n = ::send(fd_, d.data() + done, d.size() - done, MSG_NOSIGNAL);
            if (n <= 0) throw CefUnreachable("connection closed");
            done += (size_t)n;
        }
    }
    // At least one byte; empty at the end of the stream; throws on a timeout.
    std::string recvSome() {
        char buf[65536];
        ssize_t n = ::recv(fd_, buf, sizeof buf, 0);
        if (n < 0) throw CefUnreachable(errno == EAGAIN ? "timed out" : std::strerror(errno));
        return std::string(buf, (size_t)n);
    }
private:
    int fd_ = -1;
};

std::string dechunk(const std::string& body) {
    std::string out;
    size_t at = 0;
    while (at < body.size()) {
        size_t eol = body.find("\r\n", at);
        if (eol == std::string::npos) break;
        size_t size = std::strtoul(body.substr(at, eol - at).c_str(), nullptr, 16);
        if (size == 0 || eol + 2 + size > body.size()) break;
        out += body.substr(eol + 2, size);
        at = eol + 2 + size + 2;
    }
    return out;
}

std::string httpGet(int port, const std::string& path) {
    Socket s;
    s.connect("127.0.0.1", port, 5);
    s.sendAll("GET " + path + " HTTP/1.1\r\nHost: 127.0.0.1:" + std::to_string(port) + "\r\nConnection: close\r\n\r\n");
    std::string all;
    while (true) {
        std::string c = s.recvSome();
        if (c.empty()) break;
        all += c;
        if (all.size() > (16u << 20)) break;
    }
    size_t split = all.find("\r\n\r\n");
    if (split == std::string::npos || all.compare(0, 5, "HTTP/") != 0)
        throw CefUnreachable("no HTTP answer");
    if (all.substr(0, all.find("\r\n")).find(" 200") == std::string::npos) throw CefUnreachable("HTTP error");
    std::string head = all.substr(0, split);
    std::transform(head.begin(), head.end(), head.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    std::string body = all.substr(split + 4);
    if (head.find("transfer-encoding: chunked") != std::string::npos) body = dechunk(body);
    return body;
}

void randomBytes(unsigned char* p, size_t n) {
    FILE* f = std::fopen("/dev/urandom", "rb");
    bool ok = f && std::fread(p, 1, n, f) == n;
    if (f) std::fclose(f);
    if (!ok) throw CefError("no random numbers");
}

}  // namespace

int port() {
    const char* e = std::getenv("STEAM_CEF_PORT");
    return e && *e ? std::atoi(e) : kDefaultPort;
}

std::string wsTextFrame(const std::string& text, const unsigned char mask[4]) {
    std::string out;
    out += (char)0x81;
    size_t n = text.size();
    if (n < 126) out += (char)(0x80 | n);
    else if (n < 65536) { out += (char)(0x80 | 126); out += (char)(n >> 8); out += (char)n; }
    else { out += (char)(0x80 | 127); for (int i = 7; i >= 0; i--) out += (char)((uint64_t)n >> (8 * i)); }
    out.append((const char*)mask, 4);
    for (size_t i = 0; i < n; i++) out += (char)((unsigned char)text[i] ^ mask[i % 4]);
    return out;
}

size_t wsParseFrame(const std::string& buf, int& opcode, bool& fin, std::string& payload) {
    if (buf.size() < 2) return 0;
    unsigned char b0 = buf[0], b1 = buf[1];
    uint64_t n = b1 & 0x7F;
    size_t at = 2;
    if (n == 126) {
        if (buf.size() < 4) return 0;
        n = (unsigned char)buf[2] << 8 | (unsigned char)buf[3];
        at = 4;
    } else if (n == 127) {
        if (buf.size() < 10) return 0;
        n = 0;
        for (int i = 0; i < 8; i++) n = n << 8 | (unsigned char)buf[2 + i];
        at = 10;
    }
    unsigned char mask[4] = {0, 0, 0, 0};
    bool masked = (b1 & 0x80) != 0;
    if (masked) {
        if (buf.size() < at + 4) return 0;
        std::memcpy(mask, buf.data() + at, 4);
        at += 4;
    }
    if (n > (64u << 20)) throw CefError("websocket message too large");
    if (buf.size() < at + n) return 0;
    payload.assign(buf, at, (size_t)n);
    if (masked) for (size_t i = 0; i < payload.size(); i++) payload[i] = (char)((unsigned char)payload[i] ^ mask[i % 4]);
    opcode = b0 & 0x0F;
    fin = (b0 & 0x80) != 0;
    return at + (size_t)n;
}

Json evaluate(const std::string& expr, int prt) {
    std::string body;
    try {
        body = httpGet(prt, "/json");
    } catch (const CefUnreachable& e) {
        throw CefUnreachable("cannot reach Steam's CEF port " + std::to_string(prt) + ": " + e.what());
    }
    auto targets = Json::parse(body);
    if (!targets) throw CefUnreachable("cannot reach Steam's CEF port " + std::to_string(prt) + ": bad JSON from the port");
    std::string wsUrl;
    if (targets->isArray())
        for (const Json& t : targets->items())
            if (t.isObject() && t.stringOr("title", "") == "SharedJSContext") { wsUrl = t.stringOr("webSocketDebuggerUrl", ""); break; }
    if (wsUrl.empty()) throw CefError("SharedJSContext not found: is Steam running with CEF remote debugging on?");
    // ws://host:port/path, and only a debugger on this machine
    if (wsUrl.compare(0, 5, "ws://") != 0) throw CefError("bad debugger URL");
    std::string rest = wsUrl.substr(5);
    size_t slash = rest.find('/');
    if (slash == std::string::npos) throw CefError("bad debugger URL");
    std::string hostport = rest.substr(0, slash), path = rest.substr(slash + 1);
    size_t colon = hostport.find(':');
    if (colon == std::string::npos) throw CefError("bad debugger URL");
    std::string host = hostport.substr(0, colon);
    int wsPort = std::atoi(hostport.c_str() + colon + 1);
    if (host != "127.0.0.1" && host != "localhost") throw CefError("the debugger is not on this machine");

    Socket s;
    try {
        s.connect(host, wsPort, 20);
        unsigned char keyRaw[16], mask[4];
        randomBytes(keyRaw, 16);
        randomBytes(mask, 4);
        s.sendAll("GET /" + path + " HTTP/1.1\r\nHost: " + hostport + "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                  "Sec-WebSocket-Key: " + base64Encode(std::string((char*)keyRaw, 16)) + "\r\nSec-WebSocket-Version: 13\r\n\r\n");
        std::string buf;
        while (buf.find("\r\n\r\n") == std::string::npos) {
            std::string c = s.recvSome();
            if (c.empty()) throw CefUnreachable("handshake closed");
            buf += c;
            if (buf.size() > 65536) throw CefError("bad handshake");
        }
        if (buf.substr(0, buf.find("\r\n")).find(" 101 ") == std::string::npos) throw CefError("handshake rejected: " + buf.substr(0, buf.find("\r\n")));
        buf.erase(0, buf.find("\r\n\r\n") + 4);   // what follows is the start of the first frame

        Json params = Json::object();
        params.set("expression", Json::str(expr));
        params.set("awaitPromise", Json::boolean(true));
        params.set("returnByValue", Json::boolean(true));
        Json req = Json::object();
        req.set("id", Json::number(1));
        req.set("method", Json::str("Runtime.evaluate"));
        req.set("params", std::move(params));
        s.sendAll(wsTextFrame(req.dump(), mask));

        std::string message;
        while (true) {
            int op; bool fin; std::string payload;
            size_t used;
            while ((used = wsParseFrame(buf, op, fin, payload)) == 0) {
                std::string c = s.recvSome();
                if (c.empty()) throw CefUnreachable("socket closed");
                buf += c;
            }
            buf.erase(0, used);
            if (op == 8) throw CefUnreachable("closed by peer");
            if (op == 9) { s.sendAll(std::string("\x8A\x80", 2) + std::string((char*)mask, 4)); continue; }
            if (op != 0 && op != 1 && op != 2) continue;
            message += payload;
            if (!fin) continue;
            auto m = Json::parse(message);
            message.clear();
            if (!m || !m->isObject()) continue;
            const Json* id = m->find("id");
            if (!id || !id->isNumber() || id->asDouble() != 1) continue;
            const Json* res = m->find("result");
            if (res && res->find("exceptionDetails"))
                throw CefError("JS exception: " + res->find("exceptionDetails")->dump().substr(0, 800));
            const Json* r = res ? res->find("result") : nullptr;
            const Json* v = r ? r->find("value") : nullptr;
            return v ? *v : Json::null();
        }
    } catch (const CefUnreachable& e) {
        throw CefUnreachable("cannot talk to Steam's CEF port " + std::to_string(prt) + ": " + e.what());
    }
}

// ---- the preflight ---------------------------------------------------------------------------------

std::string jsApiCheck() {
    return std::string("(function () { function t(f) { try { return typeof f(); } catch (e) { return \"missing\"; } }"
                       " return {") + jsonString(kApiName) + ": t(function () { return " + kApiPath + "; }), userAgent: navigator.userAgent}; })()";
}

std::string probeHint(const Json& r) {
    const Json* p = r.find("port");
    std::string prt = p ? p->text() : std::to_string(kDefaultPort);
    const Json* reach = r.find("reachable");
    if (!reach || !reach->asBool()) {
        const Json* flag = r.find("flagFile");
        std::string extra = flag && flag->isBool() && !flag->asBool()
            ? " The flag file ~/.steam/steam/.cef-enable-remote-debugging is missing: create it and restart Steam." : "";
        return "Steam's debugging port " + prt + " does not answer, so the flat window cannot be brought back after a "
               "stream and the installer cannot add its Steam shortcut. SteamOS can move or close it; set "
               "STEAM_CEF_PORT if it moved." + extra;
    }
    const Json* ctx = r.find("context");
    if (!ctx || !ctx->asBool()) return "Steam answers on the debugging port but has no SharedJSContext yet: wait for Steam to finish starting.";
    const Json* api = r.find("api");
    const Json* a = api ? api->find(kApiName) : nullptr;
    if (!a || a->text() != "function")
        return std::string("This Steam build lacks ") + kApiName + ": the flat window may not come back after a "
               "stream. Please report the probe output.";
    return "Steam's debugging port is fine.";
}

static bool flagFilePresent() {
    std::string over = getEnv("STEAM_CEF_FLAG_FILE");
    if (!over.empty()) return pathExists(over);
    std::string h = homeDir();
    return pathExists(h + "/.steam/steam/.cef-enable-remote-debugging") || pathExists(h + "/.local/share/Steam/.cef-enable-remote-debugging");
}

Json probe(int prt) {
    Json result = Json::object();
    result.set("port", Json::number(prt));
    result.set("reachable", Json::boolean(false));
    result.set("context", Json::boolean(false));
    result.set("api", Json::object());
    result.set("userAgent", Json::str(""));
    result.set("flagFile", Json::boolean(flagFilePresent()));
    try {
        Json got = evaluate(jsApiCheck(), prt);
        result.set("reachable", Json::boolean(true));
        result.set("context", Json::boolean(true));
        if (!got.isObject()) got = Json::object();
        Json api = Json::object();
        std::string ua;
        std::string err;
        bool hasErr = false;
        for (auto& m : got.members()) {
            if (m.first == "userAgent") ua = m.second.isString() ? m.second.text() : m.second.dump();
            else if (m.first == "error") { hasErr = true; err = m.second.isString() ? m.second.text() : m.second.dump(); }
            else api.set(m.first, m.second);
        }
        result.set("userAgent", Json::str(ua));
        result.set("api", std::move(api));
        if (hasErr) result.set("error", Json::str(err));
    } catch (const CefUnreachable& e) {
        result.set("error", Json::str(e.what()));
    } catch (const CefError& e) {
        result.set("reachable", Json::boolean(true));   // the port answered, there is no context
        result.set("error", Json::str(e.what()));
    }
    result.set("hint", Json::str(probeHint(result)));
    const Json* api = result.find("api");
    const Json* a = api ? api->find(kApiName) : nullptr;
    result.set("ok", Json::boolean(result.find("reachable")->asBool() && result.find("context")->asBool() && a && a->text() == "function"));
    return result;
}

// ---- JavaScript ---------------------------------------------------------------------------------------

bool validAppId(const std::string& s) {
    return !s.empty() && s.size() <= 10 && std::all_of(s.begin(), s.end(), [](char c) { return c >= '0' && c <= '9'; });
}

std::string mainShortcutJs(const std::string& name, const std::string& oldname, const std::string& exe,
                           const std::string& dir, const std::string& known) {
    if (!known.empty() && !validAppId(known)) throw CefError("bad appid " + known);
    return "(async()=>{\n"
           "  const name=" + jsonString(name) + ", oldname=" + jsonString(oldname) + ", exe=" + jsonString(exe) + ", dir=" + jsonString(dir) + ", known='" + known + "';\n"
           "  const shortcuts=[...appStore.allApps].filter(a=>a.app_type===1073741824);\n"
           "  const have=(known && shortcuts.find(a=>String(a.appid)===known)) || shortcuts.find(a=>a.display_name===name) || shortcuts.find(a=>a.display_name===oldname);\n"
           "  let id = have ? have.appid : await SteamClient.Apps.AddShortcut(name, exe, dir, '');\n"
           "  SteamClient.Apps.SetShortcutName(id, name);\n"
           "  SteamClient.Apps.SetShortcutExe(id, exe);\n"
           "  SteamClient.Apps.SetShortcutStartDir(id, dir);\n"
           "  SteamClient.Apps.SetShortcutLaunchOptions(id, '');\n"
           "  return id;\n"
           "})()";
}

std::string namedShortcutJs(const std::string& name, const std::string& exe, const std::string& dir, const std::string& opts) {
    return "(async()=>{\n"
           "  const name=" + jsonString(name) + ", exe=" + jsonString(exe) + ", dir=" + jsonString(dir) + ", opts=" + jsonString(opts) + ";\n"
           "  const have=[...appStore.allApps].filter(a=>a.app_type===1073741824).find(a=>a.display_name===name);\n"
           "  let id = have ? have.appid : await SteamClient.Apps.AddShortcut(name, exe, dir, opts);\n"
           "  SteamClient.Apps.SetShortcutName(id, name);\n"
           "  SteamClient.Apps.SetShortcutExe(id, exe);\n"
           "  SteamClient.Apps.SetShortcutStartDir(id, dir);\n"
           "  SteamClient.Apps.SetShortcutLaunchOptions(id, opts);\n"
           "  return id;\n"
           "})()";
}

std::string setIconJs(const std::string& appid, const std::string& iconPath) {
    if (!validAppId(appid)) throw CefError("bad appid " + appid);
    return "(()=>{SteamClient.Apps.SetShortcutIcon(" + appid + "," + jsonString(iconPath) + "); return 1})()";
}

std::string customArtworkJs(const std::string& appid, const std::string& b64, const std::string& mime, const std::string& kind) {
    if (!validAppId(appid)) throw CefError("bad appid " + appid);
    if (kind.size() != 1 || kind[0] < '0' || kind[0] > '3') throw CefError("bad artwork kind " + kind);
    if (mime != "png" && mime != "jpeg") throw CefError("bad mime " + mime);
    return "(async()=>{ await SteamClient.Apps.SetCustomArtworkForApp(" + appid + ", '" + b64 + "', '" + mime + "', " + kind + "); return 1 })()";
}

// ---- shortcuts.vdf and Moonlight XR's config --------------------------------------------------------

std::vector<VdfShortcut> parseShortcutsVdf(const std::string& d) {
    static const std::string kApp("\x02" "appid\0", 7), kName("\x01" "AppName\0", 9), kExe("\x01" "Exe\0", 5);
    std::vector<VdfShortcut> out;
    size_t i = 0;
    while (true) {
        size_t a = d.find(kApp, i);
        if (a == std::string::npos) break;
        size_t p = a + kApp.size();
        bool ok = false;
        VdfShortcut sc{};
        if (p + 4 <= d.size()) {
            sc.appid = (unsigned char)d[p] | (unsigned char)d[p + 1] << 8 | (unsigned char)d[p + 2] << 16 | (unsigned)(unsigned char)d[p + 3] << 24;
            p += 4;
            if (d.compare(p, kName.size(), kName) == 0) {
                p += kName.size();
                size_t z = d.find('\0', p);
                if (z != std::string::npos) {
                    sc.name = d.substr(p, z - p);
                    p = z + 1;
                    if (d.compare(p, kExe.size(), kExe) == 0) {
                        p += kExe.size();
                        size_t z2 = d.find('\0', p);
                        if (z2 != std::string::npos) { sc.exe = d.substr(p, z2 - p); p = z2 + 1; ok = true; }
                    }
                }
            }
        }
        if (ok) { out.push_back(sc); i = p; }
        else i = a + 1;
    }
    return out;
}

static std::string stripQuotes(const std::string& s) {
    size_t b = 0, e = s.size();
    while (b < e && s[b] == '"') b++;
    while (e > b && s[e - 1] == '"') e--;
    return s.substr(b, e - b);
}

std::string findShortcutAppid(const std::string& dest, const std::string& skipName) {
    std::string base = homeDir() + "/.local/share/Steam/userdata";
    for (const std::string& u : listDir(base)) {   // the shell's glob order
        std::string data;
        if (!readFile(base + "/" + u + "/config/shortcuts.vdf", data)) continue;
        for (const VdfShortcut& sc : parseShortcutsVdf(data)) {
            std::string exe = stripQuotes(sc.exe);
            if (sc.name == skipName) continue;
            if (exe == dest + "/moonlight-xr-launcher.sh" || exe == dest + "/moonlight-xr.sh") return std::to_string(sc.appid);
        }
    }
    return "";
}

std::string desktopPcFromConf(const std::string& text) {
    std::string sec, last;
    std::vector<std::string> names;
    size_t pos = 0;
    auto strip = [](std::string s) {
        size_t b = s.find_first_not_of(" \t\r\n\v\f"), e = s.find_last_not_of(" \t\r\n\v\f");
        return b == std::string::npos ? std::string() : s.substr(b, e - b + 1);
    };
    while (pos <= text.size()) {
        size_t nl = text.find('\n', pos);
        std::string line = text.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos);
        pos = nl == std::string::npos ? text.size() + 1 : nl + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.size() >= 2 && line.front() == '[' && line.back() == ']') { sec = line.substr(1, line.size() - 2); continue; }
        if (sec == "mlxr" && line.compare(0, 8, "last_pc=") == 0) last = strip(line.substr(8));
        if (sec == "hosts") {
            size_t k = 0;
            while (k < line.size() && line[k] >= '0' && line[k] <= '9') k++;
            if (k > 0 && line.compare(k, 10, "\\hostname=") == 0) names.push_back(strip(line.substr(k + 10)));
        }
    }
    return !last.empty() ? last : (names.size() == 1 ? names[0] : "");
}

// ---- the command lines -------------------------------------------------------------------------------

int runCefCli(const std::vector<std::string>& args) {
    if (args.empty()) { std::fputs(kUsage, stderr); return kExitUsage; }
    const std::string& cmd = args[0];
    try {
        if (cmd == "--probe") {
            Json res = probe(port());
            std::printf("%s\n", res.dump().c_str());
            if (!res.find("reachable")->asBool()) return kExitUnreachable;
            return res.find("ok")->asBool() ? 0 : kExitNoApi;
        }
        if (cmd.compare(0, 2, "--") == 0 || args.size() != 1) { std::fputs(kUsage, stderr); return kExitUsage; }
        std::string expr = cmd;
        if (cmd == "-") {
            expr.clear();
            char buf[65536];
            size_t n;
            while ((n = std::fread(buf, 1, sizeof buf, stdin)) > 0) expr.append(buf, n);
        }
        std::printf("%s\n", evaluate(expr).dump().c_str());
        return 0;
    } catch (const CefUnreachable& e) {
        std::fprintf(stderr, "%s\n", e.what());
        return kExitUnreachable;
    } catch (const CefError& e) {
        std::fprintf(stderr, "%s\n", e.what());
        return kExitFailed;
    }
}

static int evalAndPrint(const std::string& js) {
    try {
        std::printf("%s\n", evaluate(js).dump().c_str());
        return 0;
    } catch (const CefUnreachable& e) {
        std::fprintf(stderr, "%s\n", e.what());
        return kExitUnreachable;
    } catch (const CefError& e) {
        std::fprintf(stderr, "%s\n", e.what());
        return kExitFailed;
    }
}

int runShortcutCli(const std::vector<std::string>& a) {
    // find-id DEST SKIPNAME            prints the appid of DEST's shortcut in shortcuts.vdf (nothing when none)
    // main NAME OLDNAME EXE DIR KNOWN  adds or updates the main shortcut; prints its appid
    // named NAME EXE DIR OPTS          adds or updates a shortcut found by its name; prints its appid
    if (a.size() == 3 && a[0] == "find-id") {
        std::string id = findShortcutAppid(stripTrailingSlashes(a[1]), a[2]);
        if (!id.empty()) std::printf("%s\n", id.c_str());
        return 0;
    }
    try {
        if (a.size() == 6 && a[0] == "main") return evalAndPrint(mainShortcutJs(a[1], a[2], a[3], a[4], a[5]));
        if (a.size() == 5 && a[0] == "named") return evalAndPrint(namedShortcutJs(a[1], a[2], a[3], a[4]));
    } catch (const CefError& e) {
        std::fprintf(stderr, "%s\n", e.what());
        return kExitUsage;
    }
    std::fputs("usage: mlxr-frame-tools steam-shortcut find-id DEST SKIPNAME\n"
               "       mlxr-frame-tools steam-shortcut main NAME OLDNAME EXE DIR KNOWNAPPID\n"
               "       mlxr-frame-tools steam-shortcut named NAME EXE DIR OPTIONS\n", stderr);
    return kExitUsage;
}

int runArtCli(const std::vector<std::string>& a) {
    // icon APPID FILE         SteamClient.Apps.SetShortcutIcon
    // custom APPID FILE KIND  SetCustomArtworkForApp (0 portrait, 1 hero, 2 logo, 3 wide)
    try {
        if (a.size() == 3 && a[0] == "icon") return evalAndPrint(setIconJs(a[1], a[2]));
        if (a.size() == 4 && a[0] == "custom") {
            std::string data;
            if (!readFile(a[2], data)) { std::fprintf(stderr, "cannot read %s\n", a[2].c_str()); return kExitFailed; }
            std::string ext = a[2].substr(a[2].find_last_of('.') == std::string::npos ? a[2].size() : a[2].find_last_of('.') + 1);
            return evalAndPrint(customArtworkJs(a[1], base64Encode(data), ext == "png" ? "png" : "jpeg", a[3]));
        }
    } catch (const CefError& e) {
        std::fprintf(stderr, "%s\n", e.what());
        return kExitUsage;
    }
    std::fputs("usage: mlxr-frame-tools steam-art icon APPID FILE\n"
               "       mlxr-frame-tools steam-art custom APPID FILE KIND   (KIND 0 portrait, 1 hero, 2 logo, 3 wide)\n", stderr);
    return kExitUsage;
}

int runLastPcCli(const std::vector<std::string>& a) {
    if (a.size() != 1) { std::fputs("usage: mlxr-frame-tools last-pc CONFFILE\n", stderr); return kExitUsage; }
    std::string text;
    if (!readFile(a[0], text)) return 1;
    std::printf("%s\n", desktopPcFromConf(text).c_str());
    return 0;
}

}  // namespace cef
}  // namespace mlxr
