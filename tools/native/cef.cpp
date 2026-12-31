// Moonlight XR for Frame: Steam's CEF debugging port. GPLv3. See cef.h.
#include "cef.h"

#include <algorithm>
#include <arpa/inet.h>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <map>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <thread>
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
    "       mlxr-frame-tools cef --show APPID [SECONDS]\n"
    "                                             is the app's flat window really shown in the headset? If not, and the\n"
    "                                             dashboard is open, Steam is asked for it again and its frame docked again,\n"
    "                                             three times at the most. A closed dashboard is left closed. SECONDS (6):\n"
    "                                             how long SteamVR may take to have a frame for it. One line a step, the\n"
    "                                             time first. Exit 0 shown, 10 SteamVR has no frame for it after the last\n"
    "                                             try, 11 not shown after the last try, 12 cannot tell (no vrcmd, no\n"
    "                                             SteamVR, nothing that says whether the dashboard is open), 13 the\n"
    "                                             dashboard is closed\n"
    "       mlxr-frame-tools cef --look APPID     the same question answered once, nothing asked or moved: exit 0 shown,\n"
    "                                             10 no frame for it, 11 not shown, 12 cannot tell\n"
    "       mlxr-frame-tools cef --resolution APPID [WxH|Default]\n"
    "                                             Steam's game resolution for the app (Properties > Game Resolution):\n"
    "                                             with WxH, SteamClient.Apps.SetAppResolutionOverride first; then what\n"
    "                                             Steam keeps (appDetailsStore's strResolutionOverride; SteamClient.Apps\n"
    "                                             has no getter) and its calls named *Resolution*, as JSON\n"
    "STEAM_CEF_PORT changes the port (default 8080), MLXR_VRCMD the vrcmd of --show and --look.\n";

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

// Walks the chunks of `body`; true once the terminating 0-size chunk's line is there.
bool chunkedComplete(const std::string& body) {
    size_t at = 0;
    while (true) {
        size_t eol = body.find("\r\n", at);
        if (eol == std::string::npos) return false;
        size_t size = std::strtoul(body.substr(at, eol - at).c_str(), nullptr, 16);
        if (size == 0) return true;
        if (eol + 2 + size + 2 > body.size()) return false;
        at = eol + 2 + size + 2;
    }
}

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
    // Steam's DevTools server keeps the connection open after its answer even with "Connection: close", so the
    // answer ends where its Content-Length or its last chunk says; only without either does it end at the close.
    std::string all;
    size_t split = std::string::npos;
    bool chunked = false;
    long long length = -1;
    while (true) {
        if (split == std::string::npos) {
            split = all.find("\r\n\r\n");
            if (split != std::string::npos) {
                std::string head = all.substr(0, split);
                std::transform(head.begin(), head.end(), head.begin(), [](unsigned char c) { return (char)std::tolower(c); });
                chunked = head.find("transfer-encoding: chunked") != std::string::npos;
                size_t cl = head.find("content-length:");
                if (!chunked && cl != std::string::npos) length = std::strtoll(head.c_str() + cl + 15, nullptr, 10);
            }
        }
        if (split != std::string::npos) {
            if (length >= 0 && all.size() - (split + 4) >= (size_t)length) break;
            if (chunked && chunkedComplete(all.substr(split + 4))) break;
        }
        std::string c = s.recvSome();
        if (c.empty()) break;
        all += c;
        if (all.size() > (16u << 20)) break;
    }
    if (split == std::string::npos) split = all.find("\r\n\r\n");
    if (split == std::string::npos || all.compare(0, 5, "HTTP/") != 0)
        throw CefUnreachable("no HTTP answer");
    if (all.substr(0, all.find("\r\n")).find(" 200") == std::string::npos) throw CefUnreachable("HTTP error");
    std::string body = all.substr(split + 4);
    if (chunked) body = dechunk(body);
    else if (length >= 0 && body.size() > (size_t)length) body.resize((size_t)length);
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

bool validResolution(const std::string& s) {
    size_t x = s.find('x');
    if (x == std::string::npos || x == 0 || x + 1 >= s.size() || s.size() > 11) return false;
    for (size_t i = 0; i < s.size(); i++)
        if (i != x && (s[i] < '0' || s[i] > '9')) return false;
    long w = std::strtol(s.substr(0, x).c_str(), nullptr, 10), h = std::strtol(s.substr(x + 1).c_str(), nullptr, 10);
    return w >= 320 && w <= 16384 && h >= 200 && h <= 16384;
}

std::string resolutionJs(const std::string& appid, const std::string& size) {
    if (!validAppId(appid)) throw CefError("bad appid " + appid);
    if (!size.empty() && size != "Default" && !validResolution(size)) throw CefError("bad size " + size);
    // SteamClient.Apps has the setter only (Steam's own Properties page calls it); what Steam keeps is read back from
    // its app details store (strResolutionOverride), the same field that page shows. The SteamClient.Apps calls with
    // Resolution in their name are listed too, in case a later Steam adds a getter.
    std::string set = size.empty() ? std::string()
                                   : "  try { r.set = await SteamClient.Apps.SetAppResolutionOverride(id, " + jsonString(size) +
                                         ") ?? null; r.asked = " + jsonString(size) + "; } catch (e) { r.setError = String(e); }\n"
                                         "  await new Promise(k => setTimeout(k, 500));\n";
    return "(async()=>{\n"
           "  const id = " + appid + ", r = {appid: id};\n" + set +
           "  r.calls = Object.keys(SteamClient.Apps).filter(k => /resolution/i.test(k));\n"
           "  const st = window.appDetailsStore;\n"
           "  const d = st && st.GetAppDetails ? st.GetAppDetails(id) : null;\n"
           "  r.readBack = d ? 'appDetailsStore.GetAppDetails(appid).strResolutionOverride' : 'none (no appDetailsStore or no details for the app)';\n"
           "  r.override = d ? (d.strResolutionOverride ?? null) : null;\n"
           "  return r;\n"
           "})()";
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

// ---- the flat window in the headset ------------------------------------------------------------------
// (1.3.4's steam_cef.py --show and --look.) ShowDashboard answers null whatever came of it: on 2026-11-18 the
// dashboard opened on the app's frame with nothing in it. Likely (nothing read SteamVR's side then): the stream,
// which fades the window out, took the overlay away, and the frame came up without the new one's picture.
// vrcmd --overlays says what SteamVR has. The way to read it and to dock a frame again is from Azahar for Frame,
// by the same owner. The overlay's size says nothing: on the Frame (2026-11-25) it reads 0x0 with the window on
// show, "visible" and one of its layers visible. So that is what shown means here.

namespace {

const char* const kVrcmd = "/opt/steamvr/bin/linuxarm64/vrcmd";
const unsigned kOverlayInDashboard = 0x8000;   // OpenVR's VROverlayFlags_VisibleInDashboard
// The docks before each ShowDashboard. Only into the dashboard, which is where the frame is meant to be: a try cut
// short (a stream starts) leaves it nowhere else.
const std::vector<std::vector<std::string>> kShowTries = {{}, {"dashboard"}, {"dashboard"}};
const double kShowDeadlineS = 35;              // no new step after this, whatever is left of the tries

std::string vrcmdPath() {
    std::string e = getEnv("MLXR_VRCMD");
    return e.empty() ? kVrcmd : e;
}

std::vector<std::string> splitLines(const std::string& text) {
    std::vector<std::string> out;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t nl = text.find('\n', pos);
        std::string l = text.substr(pos, nl == std::string::npos ? std::string::npos : nl - pos);
        if (!l.empty() && l.back() == '\r') l.pop_back();
        out.push_back(l);
        if (nl == std::string::npos) break;
        pos = nl + 1;
    }
    return out;
}

bool startsWith(const std::string& s, const std::string& p) { return s.compare(0, p.size(), p) == 0; }

std::string trim(const std::string& s) {
    size_t b = s.find_first_not_of(" \t\r\n\v\f"), e = s.find_last_not_of(" \t\r\n\v\f");
    return b == std::string::npos ? std::string() : s.substr(b, e - b + 1);
}

// The first n characters (UTF-8 code points, as Python's s[:n])
std::string headChars(const std::string& s, size_t n) {
    size_t chars = 0;
    for (size_t i = 0; i < s.size(); i++) {
        if (((unsigned char)s[i] & 0xC0) != 0x80) {
            if (chars == n) return s.substr(0, i);
            chars++;
        }
    }
    return s;
}

// The first " visible <suffix>" or " not_visible <suffix>" of a line: 1, 0, or -1 when neither is there
int visibleWord(const std::string& line, const std::string& suffix) {
    size_t v = line.find(" visible " + suffix), nv = line.find(" not_visible " + suffix);
    if (v == std::string::npos && nv == std::string::npos) return -1;
    return v < nv ? 1 : 0;
}

// Runs argv[0] (found on PATH when `path` is set) with stdin and stderr on /dev/null and without LD_PRELOAD and
// LD_LIBRARY_PATH, in this process group (the launcher ends a request by its group); its stdout into *out when
// out is given. The exit code, or -1 when it could not run or took longer than timeoutS (it is killed then).
int runChild(const std::vector<std::string>& argv, bool path, double timeoutS, std::string* out) {
    int fds[2] = {-1, -1};
    if (out && pipe2(fds, O_CLOEXEC) != 0) return -1;
    pid_t pid = fork();
    if (pid < 0) {
        if (out) { ::close(fds[0]); ::close(fds[1]); }
        return -1;
    }
    if (pid == 0) {
        int nul = ::open("/dev/null", O_RDWR);
        dup2(nul, 0);
        dup2(out ? fds[1] : nul, 1);
        dup2(nul, 2);
        unsetenv("LD_PRELOAD");
        unsetenv("LD_LIBRARY_PATH");
        std::vector<char*> a;
        for (const std::string& s : argv) a.push_back(const_cast<char*>(s.c_str()));
        a.push_back(nullptr);
        if (path) execvp(a[0], a.data());
        else execv(a[0], a.data());
        _exit(127);
    }
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds((long)(timeoutS * 1000));
    auto left = [&]() {
        return (int)std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count();
    };
    bool timedOut = false;
    if (out) {
        ::close(fds[1]);
        char buf[65536];
        while (true) {
            int ms = left();
            if (ms <= 0) { timedOut = true; break; }
            pollfd p{fds[0], POLLIN, 0};
            int r = poll(&p, 1, ms);
            if (r < 0 && errno == EINTR) continue;
            if (r <= 0) { timedOut = true; break; }
            ssize_t n = ::read(fds[0], buf, sizeof buf);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) break;
            out->append(buf, (size_t)n);
        }
        ::close(fds[0]);
    }
    int st = 0;
    while (!timedOut) {
        pid_t w = waitpid(pid, &st, WNOHANG);
        if (w == pid) return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
        if (w < 0 && errno != EINTR) return -1;
        if (left() <= 0) { timedOut = true; break; }
        usleep(10000);
    }
    ::kill(pid, SIGKILL);
    while (waitpid(pid, &st, 0) < 0 && errno == EINTR) {}
    return -1;
}

// vrcmd's output, or false when it failed. A call takes about 2 s (it connects to SteamVR first).
bool vrcmd(const std::vector<std::string>& args, std::string* out = nullptr) {
    std::vector<std::string> argv{vrcmdPath()};
    argv.insert(argv.end(), args.begin(), args.end());
    std::string got;
    if (runChild(argv, false, 8, &got) != 0) return false;
    if (out) *out = got;
    return true;
}

// What SteamVR has of the app's window, one vrcmd --overlays a look; says what it read when that changed.
class Overlays {
public:
    explicit Overlays(const std::string& appid)
        : key("valve.steam.desktopgame." + std::to_string(std::stoull(appid))),
          page_("valve.steam.gamepadui.appoverlay." + std::to_string(std::stoull(appid)) + "."), start_(std::chrono::steady_clock::now()) {}
    const std::string key;
    bool known = false, shown = false, framed = false, listed = false;
    // Steam's overlay page of the app is what the dashboard shows, with nothing on it. SteamVR's frame of the app has
    // that page, the window's and one for VR; once the first was opened in VR (a keyboard Steam opens does) it can
    // stay for the window, and then neither asking for the window nor docking it changes a thing: only a new page does
    bool overlayPage = false;
    int dashboard = -1;   // dashboardOpen()

    double elapsed() const {
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - start_).count();
    }
    void say(const std::string& text, const std::string& about = "") {
        if (about.empty() || said_[about] != text) {
            std::printf("%.1f s: %s\n", elapsed(), text.c_str());
            std::fflush(stdout);
        }
        if (!about.empty()) said_[about] = text;
    }
    // Whether there is a vrcmd and a SteamVR to ask
    bool ready() {
        if (::access(vrcmdPath().c_str(), X_OK) != 0) {
            say("cannot tell, no vrcmd at " + vrcmdPath());
            return false;
        }
        if (!getEnv("MLXR_VRCMD").empty()) return true;
        // vrcmd is for a SteamVR that runs
        bool up = runChild({"pgrep", "-x", "vrserver"}, true, 5, nullptr) == 0;
        if (!up) say("cannot tell, SteamVR is not running");
        return up;
    }
    // known: the listing says; listed, framed: the window's overlay is there, and is the dashboard's; shown: it is
    // visible and so is a layer of it; dashboard: open, closed or -1 (dashboardOpen)
    void look() {
        known = shown = framed = listed = overlayPage = false;
        dashboard = -1;
        std::string listing;
        if (!vrcmd({"--overlays"}, &listing)) return;
        bool any = false;
        for (const std::string& l : splitLines(listing)) any = any || (!l.empty() && l[0] == '\'');
        if (!any) return;
        std::vector<std::string> by;
        dashboard = dashboardOpen(listing, key, &by);
        for (const std::string& b : by) overlayPage |= startsWith(b, page_) && b.find(" visible") != std::string::npos;
        OverlayLines o = overlayLines(listing, key);
        if (!o.listed) {
            known = true;
            say("SteamVR has no overlay " + key, "window");
        } else {
            listed = true;
            OverlayState st = overlayState(o.own);
            framed = st.inDashboard;
            // (a SteamVR that writes the line another way is not guessed at, nor one visible without a layer)
            known = st.visible >= 0 && (st.visible == 0 || o.layers > 0);
            shown = st.visible == 1 && o.layers > 0;
            say(std::string(framed ? "in" : "not in") + " the dashboard, " + (st.visible == 1 ? "visible" : "not visible") + ", " +
                    std::to_string(o.layers) + " layers visible [" + headChars(o.own, 300) + "]",
                "window");
        }
        overlayPage &= known && framed && !shown;
        std::string joined;
        for (size_t i = 0; i < by.size(); i++) joined += (i ? ", " : "") + by[i];
        say(std::string("the dashboard is ") + (dashboard == 1 ? "open" : dashboard == 0 ? "closed" : "not known to be open or closed") +
                " [" + std::to_string(by.size()) + " other dashboard overlays" + (by.empty() ? "" : ": ") + headChars(joined, 300) + "]",
            "dashboard");
    }

private:
    const std::string page_;
    std::chrono::steady_clock::time_point start_;
    std::map<std::string, std::string> said_;
};

void sleepS(double s) { std::this_thread::sleep_for(std::chrono::milliseconds((long)(s * 1000))); }

}  // namespace

OverlayLines overlayLines(const std::string& listing, const std::string& key) {
    OverlayLines r;
    for (const std::string& line : splitLines(listing)) {
        if (startsWith(line, "'" + key + "' ")) {
            r.listed = true;
            r.own = trim(line);
        } else if (startsWith(line, "'" + key + ".") && line.find(" visible VROverlayType") != std::string::npos) {
            r.layers++;
        }
    }
    return r;
}

OverlayState overlayState(const std::string& line) {
    OverlayState st;
    // \bflags=0x([0-9a-fA-F]+): the flag is in the last four hex digits
    for (size_t at = line.find("flags=0x"); at != std::string::npos; at = line.find("flags=0x", at + 1)) {
        if (at > 0 && (std::isalnum((unsigned char)line[at - 1]) || line[at - 1] == '_')) continue;
        size_t b = at + 8, e = b;
        while (e < line.size() && std::isxdigit((unsigned char)line[e])) e++;
        if (e == b) continue;
        std::string low = line.substr(e - b > 4 ? e - 4 : b, e - b > 4 ? 4 : e - b);
        st.inDashboard = (std::strtoul(low.c_str(), nullptr, 16) & kOverlayInDashboard) != 0;
        break;
    }
    st.visible = visibleWord(line, "VROverlayType");
    return st;
}

int dashboardOpen(const std::string& listing, const std::string& key, std::vector<std::string>* by) {
    std::vector<std::pair<bool, std::string>> said;
    for (const std::string& line : splitLines(listing)) {
        // '([^']+)' at the start of the line
        if (line.size() < 4 || line[0] != '\'') continue;
        size_t q = line.find('\'', 1);
        if (q == std::string::npos || q == 1 || q + 1 >= line.size() || line[q + 1] != ' ') continue;
        std::string name = line.substr(1, q - 1);
        int vis = visibleWord(line, "VROverlayType_Dashboard");
        if (vis < 0 || name == key || startsWith(name, key + ".")) continue;
        said.emplace_back(vis == 1, name + (vis == 1 ? " visible" : " not_visible"));
    }
    std::stable_sort(said.begin(), said.end(), [](const auto& a, const auto& b) { return a.first && !b.first; });
    if (by) {
        by->clear();
        for (const auto& s : said) by->push_back(s.second);
    }
    if (said.empty()) return -1;
    return std::any_of(said.begin(), said.end(), [](const auto& s) { return s.first; }) ? 1 : 0;
}

int look(const std::string& appid) {
    Overlays o(appid);
    if (!o.ready()) return kExitCannotTell;
    o.look();
    if (!o.known) {
        o.say("cannot tell from vrcmd --overlays");
        return kExitCannotTell;
    }
    return o.shown ? 0 : o.overlayPage ? kExitOverlayPage : o.framed ? kExitNotShown : kExitNoFrame;
}

int show(const std::string& appid, double seconds) {
    Overlays o(appid);
    if (!o.ready()) return kExitCannotTell;
    o.look();
    int unknown = o.known ? 0 : 1;
    while (!o.shown && !o.framed && unknown < 2 && o.elapsed() < seconds) {
        sleepS(0.25);
        o.look();
        unknown = o.known ? 0 : unknown + 1;
    }
    if (!o.known) {
        o.say("cannot tell from vrcmd --overlays");
        return kExitCannotTell;
    }
    if (o.shown) return 0;
    sleepS(0.75);   // the dashboard makes the frame a moment after the overlay can show
    for (size_t n = 1; n <= kShowTries.size(); n++) {
        std::vector<std::string> docks = kShowTries[n - 1];
        if (o.overlayPage) {
            o.say("not shown: Steam's overlay page is up in its place");
            return kExitOverlayPage;
        }
        // Nothing here opens a dashboard that is closed: the player closed it, or the headset is off
        if (o.dashboard < 0) {
            o.say("cannot tell whether the dashboard is open, left alone");
            return kExitCannotTell;
        }
        if (o.dashboard == 0) {
            o.say("left alone, the dashboard is closed");
            return kExitClosed;
        }
        if (o.elapsed() > kShowDeadlineS) {
            o.say("out of time");
            break;
        }
        // Without the flag the dashboard has no frame for the window, and a dock request moves whichever frame is
        // active (Steam's library): Steam is only asked then
        if (!o.framed) docks.clear();
        std::string where;
        for (size_t i = 0; i < docks.size(); i++) where += (i ? ", then " : "") + docks[i];
        o.say("not shown, try " + std::to_string(n) + " of " + std::to_string(kShowTries.size()) + ": " +
              (docks.empty() ? "" : "docking it again (" + where + ") and ") + "asking Steam for it");
        for (const std::string& d : docks)
            if (!vrcmd({"--dock-overlay", d, o.key})) o.say("vrcmd --dock-overlay " + d + " failed");
        try {
            evaluate("SteamClient.OpenVR.VROverlay.ShowDashboard(" + jsonString(o.key) + ")");
        } catch (const std::exception& e) {
            o.say(std::string("ShowDashboard failed: ") + e.what());
        }
        sleepS(0.5);
        o.look();
        if (o.shown) return 0;
        if (!o.known) {
            o.say("cannot tell from vrcmd --overlays");
            return kExitCannotTell;
        }
    }
    return o.overlayPage ? kExitOverlayPage : o.framed ? kExitNotShown : kExitNoFrame;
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
        if (cmd == "--show" || cmd == "--look") {
            bool isShow = cmd == "--show";
            if (!(isShow ? args.size() == 2 || args.size() == 3 : args.size() == 2) || !validAppId(args[1])) {
                std::fputs(kUsage, stderr);
                return kExitUsage;
            }
            if (!isShow) return look(args[1]);
            double seconds = 6.0;
            if (args.size() == 3) {
                char* end = nullptr;
                seconds = std::strtod(args[2].c_str(), &end);
                if (args[2].empty() || *end) { std::fprintf(stderr, "bad SECONDS %s\n", args[2].c_str()); return kExitUsage; }
            }
            return show(args[1], seconds);
        }
        if (cmd == "--resolution") {
            if ((args.size() != 2 && args.size() != 3) || !validAppId(args[1])
                || (args.size() == 3 && args[2] != "Default" && !validResolution(args[2]))) {
                std::fputs(kUsage, stderr);
                return kExitUsage;
            }
            std::printf("%s\n", evaluate(resolutionJs(args[1], args.size() == 3 ? args[2] : std::string())).dump().c_str());
            return 0;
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
