// Unit and command line tests of the native helpers (tools/native). usage:
//   test_native_tools MLXR_FRAME_TOOLS FAKE_OPENVR_LIB BRANDING_DIR
// Everything runs under a temporary HOME; nothing outside it is touched.
#include <arpa/inet.h>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <functional>
#include <netinet/in.h>
#include <string>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <thread>
#include <tuple>
#include <unistd.h>
#include <vector>

#include "cef.h"
#include "dockicon.h"
#include "json.h"
#include "screen.h"
#include "seedqt.h"
#include "util.h"
#include "vrtiming.h"
#include "kbbutton.h"
#include "steamctl.h"
#include "steamkb.h"
#include "xr_steamwire.h"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "../../../ui/third_party/stb_image_write.h"

using namespace mlxr;

static int g_fail = 0, g_checks = 0;
#define CHECK(cond, what) do { g_checks++; if (!(cond)) { g_fail++; std::printf("FAIL: %s (line %d)\n", what, __LINE__); } } while (0)
#define CHECK_EQ(a, b, what) do { g_checks++; std::string _a = (a), _b = (b); if (_a != _b) { g_fail++; std::printf("FAIL: %s\n  got:  [%s]\n  want: [%s]\n", what, _a.c_str(), _b.c_str()); } } while (0)

static std::string g_tool, g_fakeOpenvr, g_fakeInput, g_fakeKb, g_branding, g_tmp;

// ---- running the program -------------------------------------------------------------------------------
struct Run { int code; std::string out; };
static Run runTool(const std::string& env, const std::string& args, const std::string& stdinText = "") {
    std::string cmd = "cd / && env " + env + " '" + g_tool + "' " + args + " 2>&1";
    if (!stdinText.empty()) {
        std::string f = g_tmp + "/stdin.txt";
        writeFileAtomic(f, stdinText);
        cmd = "cd / && env " + env + " '" + g_tool + "' " + args + " < '" + f + "' 2>&1";
    }
    FILE* p = popen(cmd.c_str(), "r");
    Run r{-1, ""};
    char buf[4096];
    size_t n;
    while (p && (n = fread(buf, 1, sizeof buf, p)) > 0) r.out.append(buf, n);
    int st = p ? pclose(p) : -1;
    r.code = WIFEXITED(st) ? WEXITSTATUS(st) : -1;
    return r;
}

static std::string makeTempDir() {
    std::string t = getEnv("TMPDIR", "/tmp") + "/mlxr-native-test.XXXXXX";
    return mkdtemp(&t[0]);
}

// ---- a fake Steam CEF endpoint ---------------------------------------------------------------------------
class FakeCef {
public:
    typedef std::function<std::string(const std::string&)> Answer;   // expression -> JSON value, or "!boom" for an exception
    explicit FakeCef(std::string title = "SharedJSContext") : title_(std::move(title)) {
        fd_ = socket(AF_INET, SOCK_STREAM, 0);
        int one = 1;
        setsockopt(fd_, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
        sockaddr_in a{};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        bind(fd_, (sockaddr*)&a, sizeof a);
        socklen_t l = sizeof a;
        getsockname(fd_, (sockaddr*)&a, &l);
        port = ntohs(a.sin_port);
        listen(fd_, 8);
        th_ = std::thread([this] { loop(); });
    }
    ~FakeCef() { stop_ = true; shutdown(fd_, SHUT_RDWR); close(fd_); th_.join(); }
    int port = 0;
    // how /json is answered: Content-Length (default), chunked, or neither (ends at the close); keepOpen holds the
    // connection after the answer until the client closes it, as Steam's DevTools server does
    bool chunked = false, noLength = false, keepOpen = false;
    std::vector<std::string> expressions;
    Answer answer = [](const std::string&) { return std::string("null"); };

private:
    static std::string readUntil(int c, const std::string& end) {
        std::string s;
        char ch;
        while (s.size() < end.size() || s.compare(s.size() - end.size(), end.size(), end) != 0) {
            if (recv(c, &ch, 1, 0) != 1) break;
            s += ch;
        }
        return s;
    }
    static std::string frame(int opc, bool fin, const std::string& d) {
        std::string o;
        o += (char)((fin ? 0x80 : 0) | opc);
        if (d.size() < 126) o += (char)d.size();
        else if (d.size() < 65536) { o += (char)126; o += (char)(d.size() >> 8); o += (char)d.size(); }
        else { o += (char)127; for (int i = 7; i >= 0; i--) o += (char)((uint64_t)d.size() >> (8 * i)); }
        return o + d;
    }
    void loop() {
        while (!stop_) {
            int c = accept(fd_, nullptr, nullptr);
            if (c < 0) break;
            std::string head = readUntil(c, "\r\n\r\n");
            if (head.compare(0, 9, "GET /json") == 0) {
                std::string body = "[{\"title\": \"Other\", \"webSocketDebuggerUrl\": \"ws://127.0.0.1:1/x\"}, {\"title\": \"" + title_ +
                                   "\", \"type\": \"page\", \"webSocketDebuggerUrl\": \"ws://127.0.0.1:" + std::to_string(port) + "/devtools/page/SHARED\"}]";
                std::string resp;
                if (chunked) {
                    size_t half = body.size() / 2;
                    auto hex = [](size_t n) { char b[16]; snprintf(b, sizeof b, "%zx", n); return std::string(b); };
                    resp = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nTransfer-Encoding: chunked\r\n\r\n" + hex(half) + "\r\n" + body.substr(0, half) +
                           "\r\n" + hex(body.size() - half) + "\r\n" + body.substr(half) + "\r\n0\r\n\r\n";
                } else if (noLength) {
                    resp = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\n\r\n" + body;
                } else {
                    resp = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
                }
                send(c, resp.data(), resp.size(), MSG_NOSIGNAL);
                if (keepOpen) {
                    timeval tv{12, 0};
                    setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
                    char tmp[256];
                    while (recv(c, tmp, sizeof tmp, 0) > 0) {}
                }
            } else if (head.find("Upgrade: websocket") != std::string::npos) {
                std::string resp = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: x\r\n\r\n";
                send(c, resp.data(), resp.size(), MSG_NOSIGNAL);
                std::string buf;
                int op;
                bool fin;
                std::string payload;
                char tmp[4096];
                size_t used;
                while ((used = cef::wsParseFrame(buf, op, fin, payload)) == 0) {
                    ssize_t n = recv(c, tmp, sizeof tmp, 0);
                    if (n <= 0) break;
                    buf.append(tmp, (size_t)n);
                }
                if (used) {
                    auto req = Json::parse(payload);
                    std::string expr = req->find("params")->stringOr("expression", "");
                    expressions.push_back(expr);
                    std::string v = answer(expr), body;
                    if (!v.empty() && v[0] == '!') body = "{\"id\": 1, \"result\": {\"exceptionDetails\": {\"text\": \"" + v.substr(1) + "\"}}}";
                    else body = "{\"id\": 1, \"result\": {\"result\": {\"type\": \"object\", \"value\": " + v + "}}}";
                    // an unrelated message first (no id), a ping, then the answer split in two frames
                    size_t half = body.size() / 2;
                    std::string out = frame(1, true, "{\"method\": \"Noise\"}") + frame(9, true, "") + frame(1, false, body.substr(0, half)) + frame(0, true, body.substr(half));
                    send(c, out.data(), out.size(), MSG_NOSIGNAL);
                    recv(c, tmp, sizeof tmp, 0);
                }
            }
            close(c);
        }
    }
    std::string title_;
    int fd_;
    std::atomic<bool> stop_{false};
    std::thread th_;
};

static int freePort() {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    bind(fd, (sockaddr*)&a, sizeof a);
    socklen_t l = sizeof a;
    getsockname(fd, (sockaddr*)&a, &l);
    int p = ntohs(a.sin_port);
    close(fd);
    return p;
}

// ---- tests -------------------------------------------------------------------------------------------------

static void testJson() {
    CHECK_EQ(jsonString("a\"b\\c\n\t\x01"), "\"a\\\"b\\\\c\\n\\t\\u0001\"", "jsonString escapes");
    CHECK_EQ(jsonString("caf\xC3\xA9 \xE2\x82\xAC \xF0\x9F\x98\x80"), "\"caf\\u00e9 \\u20ac \\ud83d\\ude00\"", "jsonString ensure_ascii, surrogate pairs");
    auto j = Json::parse("{\"b\": [1, 2.50, -3e2, true, null, \"x\\u00e9\\ud83d\\ude00\"], \"a\": {}, \"c\": []}");
    CHECK(j.has_value(), "parse");
    if (!j) return;
    CHECK_EQ(j->dump(), "{\"b\": [1, 2.50, -3e2, true, null, \"x\\u00e9\\ud83d\\ude00\"], \"a\": {}, \"c\": []}", "dump keeps key order and number text");
    CHECK_EQ(j->dump(2), "{\n  \"b\": [\n    1,\n    2.50,\n    -3e2,\n    true,\n    null,\n    \"x\\u00e9\\ud83d\\ude00\"\n  ],\n  \"a\": {},\n  \"c\": []\n}", "dump with indent (Python's layout)");
    CHECK(!Json::parse("{\"a\": }").has_value() && !Json::parse("[1,]").has_value() && !Json::parse("{} x").has_value() && !Json::parse("").has_value(), "bad JSON refused");
    CHECK_EQ(j->find("b")->items()[5].text(), "x\xC3\xA9\xF0\x9F\x98\x80", "unicode escapes decode to UTF-8");
}

static void testUtil() {
    CHECK_EQ(sha256Hex("abc"), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", "sha256 abc");
    CHECK_EQ(sha256Hex(""), "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855", "sha256 empty");
    CHECK_EQ(sha256Hex(std::string(1000, 'a')), "41edece42d63e8d9bf515a9ba6932e1c20cbc9f5a5d134645adb5db1b9737ea3", "sha256 of 1000 a");
    CHECK_EQ(base64Encode("hello"), "aGVsbG8=", "base64 encode");
    std::string d;
    CHECK(base64Decode("aGVs\nbG8=", d) && d == "hello", "base64 decode");
    CHECK(!base64Decode("aGVs*G8=", d) && !base64Decode("aGVsb", d), "base64 refuses junk and bad length");
}

static void testWebsocket() {
    unsigned char mask[4] = {0x37, 0xfa, 0x21, 0x3d};
    // RFC 6455 section 5.7: a masked "Hello" single-frame text message
    std::string f = cef::wsTextFrame("Hello", mask);
    CHECK_EQ(toHex((const unsigned char*)f.data(), f.size()), "818537fa213d7f9f4d5158", "RFC 6455 masked Hello");
    int op;
    bool fin;
    std::string payload;
    CHECK(cef::wsParseFrame(f, op, fin, payload) == f.size() && op == 1 && fin && payload == "Hello", "parse the masked frame back");
    for (size_t n : {0u, 125u, 126u, 200u, 65535u, 65536u, 70000u}) {
        std::string text(n, 'x');
        for (size_t i = 0; i < n; i++) text[i] = (char)('a' + i % 26);
        std::string fr = cef::wsTextFrame(text, mask);
        size_t hdr = n < 126 ? 6 : n < 65536 ? 8 : 14;
        CHECK(fr.size() == hdr + n, "frame header size by length form");
        CHECK(cef::wsParseFrame(fr, op, fin, payload) == fr.size() && payload == text, "payload round trip for each length form");
        CHECK(cef::wsParseFrame(fr.substr(0, fr.size() - 1), op, fin, payload) == 0, "a partial frame is not parsed");
    }
    std::string ping("\x89\x00", 2), cont("\x00\x02hi", 4);
    CHECK(cef::wsParseFrame(ping, op, fin, payload) == 2 && op == 9 && fin, "ping");
    CHECK(cef::wsParseFrame(cont, op, fin, payload) == 4 && op == 0 && !fin && payload == "hi", "continuation frame, not final");
}

static void testJs() {
    std::string js = cef::mainShortcutJs("Moonlight XR for Frame", "Moonlight XR Native", "\"/h/app/moonlight-xr-launcher.sh\"", "\"/h/app\"", "4242");
    CHECK(js.find("const name=\"Moonlight XR for Frame\", oldname=\"Moonlight XR Native\", exe=\"\\\"/h/app/moonlight-xr-launcher.sh\\\"\", dir=\"\\\"/h/app\\\"\", known='4242';") != std::string::npos,
          "main shortcut JS declares every value as a JSON string");
    CHECK(js.find("SteamClient.Apps.AddShortcut(name, exe, dir, '')") != std::string::npos && js.find("SetShortcutLaunchOptions(id, '')") != std::string::npos, "main shortcut JS calls");
    std::string evil = cef::mainShortcutJs("a\"); alert(1); (\"", "o", "e'x", "d\\", "");
    CHECK(evil.find("name=\"a\\\"); alert(1); (\\\"\"") != std::string::npos && evil.find("dir=\"d\\\\\"") != std::string::npos, "quotes and backslashes cannot leave the string");
    bool threw = false;
    try { cef::mainShortcutJs("n", "o", "e", "d", "1'; alert(1); '"); } catch (const cef::CefError&) { threw = true; }
    CHECK(threw, "a known appid that is not digits is refused");
    std::string d = cef::namedShortcutJs("Desktop in VR", "\"/h/app/l.sh\"", "\"/h/app\"", "stream \"Office PC\" \"Desktop\"");
    CHECK(d.find("opts=\"stream \\\"Office PC\\\" \\\"Desktop\\\"\"") != std::string::npos && d.find("find(a=>a.display_name===name)") != std::string::npos, "named shortcut JS");
    CHECK_EQ(cef::setIconJs("123", "/x/y_icon.png"), "(()=>{SteamClient.Apps.SetShortcutIcon(123,\"/x/y_icon.png\"); return 1})()", "icon JS");
    CHECK_EQ(cef::customArtworkJs("123", "QUJD", "png", "0"), "(async()=>{ await SteamClient.Apps.SetCustomArtworkForApp(123, 'QUJD', 'png', 0); return 1 })()", "artwork JS (the old Python's repr form)");
    threw = false;
    try { cef::customArtworkJs("12x", "QQ==", "png", "0"); } catch (const cef::CefError&) { threw = true; }
    CHECK(threw && !cef::validAppId("") && !cef::validAppId("12345678901") && cef::validAppId("2761093165"), "app ids are digits, at most 10");
    CHECK(cef::jsApiCheck().find("\"ShowDashboard\": t(function () { return SteamClient.OpenVR.VROverlay.ShowDashboard; })") != std::string::npos, "api check JS");
}

static std::string vdfEntry(unsigned appid, const std::string& name, const std::string& exe) {
    std::string s("\0" "0\0" "\x02" "appid\0", 10);
    for (int i = 0; i < 4; i++) s += (char)(appid >> (8 * i));
    return s + "\x01" "AppName" + std::string(1, '\0') + name + std::string(1, '\0') + "\x01" "Exe" + std::string(1, '\0') + exe + std::string(1, '\0') + "\x08";
}

static void testVdfAndConf() {
    unsigned big = 2761093165u;
    std::string vdf = std::string("\0shortcuts\0", 11) + vdfEntry(111, "Other", "\"/bin/true\"") +
                      vdfEntry(big, "Moonlight XR for Frame", "\"/h/app/moonlight-xr-launcher.sh\"") + "\x08\x08";
    auto sc = cef::parseShortcutsVdf(vdf);
    CHECK(sc.size() == 2 && sc[0].appid == 111 && sc[1].appid == big && sc[1].name == "Moonlight XR for Frame" && sc[1].exe == "\"/h/app/moonlight-xr-launcher.sh\"",
          "shortcuts.vdf entries, appid little endian unsigned");
    CHECK(cef::parseShortcutsVdf(std::string("\x02" "appid\0\x01\x02", 9)).empty(), "a truncated entry is skipped");

    std::string home = g_tmp + "/vdfhome";
    makeDirs(home + "/.local/share/Steam/userdata/1/config");
    makeDirs(home + "/.local/share/Steam/userdata/2/config");
    bool f = false;
    writeIfChanged(home + "/.local/share/Steam/userdata/1/config/shortcuts.vdf",
                   std::string("\0shortcuts\0", 11) + vdfEntry(222, "Desktop in VR", "\"/h/app/moonlight-xr-launcher.sh\"") + "\x08\x08", f);
    writeIfChanged(home + "/.local/share/Steam/userdata/2/config/shortcuts.vdf", vdf, f);
    setenv("HOME", home.c_str(), 1);
    CHECK_EQ(cef::findShortcutAppid("/h/app", "Desktop in VR"), std::to_string(big), "the shortcut that runs DEST's launcher, skipping the Desktop in VR one");
    CHECK_EQ(cef::findShortcutAppid("/h/app", ""), "222", "without the skip, the first one");
    CHECK_EQ(cef::findShortcutAppid("/elsewhere", "x"), "", "none for another DEST");
    CHECK_EQ(cef::desktopPcFromConf("[hosts]\n1\\hostname=gaming-pc\n2\\hostname=laptop\nsize=2\n\n[mlxr]\nlast_pc=gaming-pc\n"), "gaming-pc", "last_pc wins");
    CHECK_EQ(cef::desktopPcFromConf("[hosts]\n1\\hostname=gaming-pc\n2\\hostname=laptop\nsize=2\n"), "", "two PCs and no last stream: none");
    CHECK_EQ(cef::desktopPcFromConf("[hosts]\r\n1\\hostname=gaming pc \r\nsize=1\r\n"), "gaming pc", "the only PC, CRLF, trimmed");
    CHECK_EQ(cef::desktopPcFromConf("[other]\nlast_pc=x\n"), "", "last_pc only counts in [mlxr]");
    // the Steam game id of a shortcut: appid << 32 | 0x02000000 (what the .desktop file runs)
    CHECK(dockicon::desktopText(big).find("Exec=steam steam://rungameid/11858804844917686272\n") != std::string::npos, "game id formula in the .desktop file");
}

// Steam's DevTools server does not close the connection after its answer: the client must stop at the
// Content-Length or at the last chunk, not wait for the close (which came after 5 s as "timed out")
static void testCefKeepAlive() {
    struct Mode { const char* what; bool chunked, keepOpen; };
    const Mode modes[] = {{"Content-Length, closed after", false, false}, {"Content-Length, held open", false, true},
                          {"chunked, closed after", true, false}, {"chunked, held open", true, true}};
    for (const Mode& m : modes) {
        FakeCef srv;
        srv.chunked = m.chunked;
        srv.keepOpen = m.keepOpen;
        auto t0 = std::chrono::steady_clock::now();
        bool ok = false;
        try { ok = cef::evaluate("1", srv.port).dump() == "null"; } catch (const std::exception& e) { std::fprintf(stderr, "  %s: %s\n", m.what, e.what()); }
        double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        CHECK(ok && secs < 3.0, m.what);
    }
    FakeCef nolen;
    nolen.noLength = true;
    CHECK(cef::evaluate("1", nolen.port).dump() == "null", "no length and no chunks: read to the close");
}

static void testCefClient() {
    FakeCef cefSrv;
    cefSrv.answer = [](const std::string& e) {
        if (e.find("typeof f()") != std::string::npos) return std::string("{\"ShowDashboard\": \"function\", \"userAgent\": \"Steam/1.0 \\u00e9\"}");
        if (e.find("boom") != std::string::npos) return std::string("!boom");
        if (e.find("AddShortcut") != std::string::npos) return std::string("4242");
        return std::string("{\"x\": [1, 2.5, \"s\"]}");
    };
    Json r = cef::evaluate("1+1", cefSrv.port);
    CHECK_EQ(r.dump(), "{\"x\": [1, 2.5, \"s\"]}", "evaluate returns the value despite noise, a ping and a fragmented answer");
    CHECK(cefSrv.expressions.size() == 1 && cefSrv.expressions[0] == "1+1", "the fake got the expression");
    bool err = false;
    try { cef::evaluate("boom", cefSrv.port); } catch (const cef::CefError& e) { err = std::string(e.what()).find("JS exception") == 0 && !dynamic_cast<const cef::CefUnreachable*>(&e); }
    CHECK(err, "a JS exception is a CefError, not unreachable");
    Json pr = cef::probe(cefSrv.port);
    CHECK(pr.find("ok")->asBool(), "probe ok");
    CHECK_EQ(pr.find("hint")->text(), "Steam's debugging port is fine.", "probe hint");
    CHECK_EQ(pr.find("userAgent")->text(), "Steam/1.0 \xC3\xA9", "probe user agent");
    std::string wantHead = "{\"port\": " + std::to_string(cefSrv.port) + ", \"reachable\": true, \"context\": true, \"api\": {\"ShowDashboard\": \"function\"}, \"userAgent\": ";
    CHECK_EQ(pr.dump().substr(0, wantHead.size()), wantHead, "probe key order as the old JSON");

    FakeCef noCtx("Other");
    bool noContext = false;
    try { cef::evaluate("1", noCtx.port); } catch (const cef::CefError& e) { noContext = std::string(e.what()).find("SharedJSContext not found") == 0; }
    CHECK(noContext, "no SharedJSContext");
    Json p2 = cef::probe(noCtx.port);
    CHECK(p2.find("reachable")->asBool() && !p2.find("context")->asBool() && !p2.find("ok")->asBool() && p2.find("hint")->text().find("no SharedJSContext yet") != std::string::npos, "probe without context");

    int dead = freePort();
    bool unreachable = false;
    try { cef::evaluate("1", dead); } catch (const cef::CefUnreachable&) { unreachable = true; }
    CHECK(unreachable, "nothing listening: CefUnreachable");
    Json p3 = cef::probe(dead);
    CHECK(!p3.find("reachable")->asBool() && p3.find("hint")->text().find("does not answer") != std::string::npos, "probe of a closed port");

    FakeCef missing;
    missing.answer = [](const std::string&) { return std::string("{\"ShowDashboard\": \"missing\", \"userAgent\": \"u\"}"); };
    Json p4 = cef::probe(missing.port);
    CHECK(!p4.find("ok")->asBool() && p4.find("hint")->text().find("lacks ShowDashboard") != std::string::npos, "probe: the call is missing");

    // the command line
    std::string env = "STEAM_CEF_PORT=" + std::to_string(cefSrv.port) + " STEAM_CEF_FLAG_FILE=/nonexistent";
    Run a = runTool(env, "cef '1+1'");
    CHECK(a.code == 0 && a.out == "{\"x\": [1, 2.5, \"s\"]}\n", "cef 'expression' prints the result as JSON");
    Run b = runTool(env, "cef -", "2+2\n");
    CHECK(b.code == 0 && cefSrv.expressions.back() == "2+2\n", "cef - reads the expression from stdin");
    CHECK(runTool(env, "cef boom").code == cef::kExitFailed, "cef exit 1 on a JS exception");
    CHECK(runTool(env, "cef --bogus").code == cef::kExitUsage && runTool(env, "cef").code == cef::kExitUsage, "cef usage exit 2");
    Run pb = runTool(env, "cef --probe");
    CHECK(pb.code == 0 && pb.out.find("\"ok\": true") != std::string::npos, "cef --probe exit 0");
    CHECK(runTool("STEAM_CEF_PORT=" + std::to_string(missing.port), "cef --probe").code == cef::kExitNoApi, "cef --probe exit 4 when the call is missing");
    Run pd = runTool("STEAM_CEF_PORT=" + std::to_string(dead) + " STEAM_CEF_FLAG_FILE=/nonexistent", "cef --probe");
    CHECK(pd.code == cef::kExitUnreachable && pd.out.find("\"flagFile\": false") != std::string::npos &&
              pd.out.find("flag file ~/.steam/steam/.cef-enable-remote-debugging is missing") != std::string::npos,
          "cef --probe exit 3 and the flag-file hint");
    Run ud = runTool("STEAM_CEF_PORT=" + std::to_string(dead), "cef 1");
    CHECK(ud.code == cef::kExitUnreachable && ud.out.find("cannot reach Steam's CEF port") == 0, "cef exit 3 and one line when Steam is not there");

    // steam-shortcut and steam-art through the program
    Run sc = runTool(env, "steam-shortcut main 'Moonlight XR for Frame' 'Moonlight XR Native' '\"/h/app/l.sh\"' '\"/h/app\"' 777");
    CHECK(sc.code == 0 && sc.out == "4242\n", "steam-shortcut main prints the appid");
    CHECK(cefSrv.expressions.back().find("known='777'") != std::string::npos, "...with the known appid in the JS");
    CHECK(runTool(env, "steam-shortcut main n o e d '1;x'").code == cef::kExitUsage, "a bad known appid is a usage error");
    Run dsk = runTool(env, "steam-shortcut named 'Desktop in VR' '\"/h/app/l.sh\"' '\"/h/app\"' 'stream \"Office PC\" \"Desktop\"'");
    CHECK(dsk.code == 0 && cefSrv.expressions.back().find("opts=\"stream \\\"Office PC\\\" \\\"Desktop\\\"\"") != std::string::npos, "steam-shortcut named");
    std::string png = g_tmp + "/art.png";
    unsigned char px[4 * 4 * 3];
    std::memset(px, 90, sizeof px);
    stbi_write_png(png.c_str(), 4, 4, 3, px, 12);
    std::string pngData;
    readFile(png, pngData);
    Run art = runTool(env, "steam-art custom 555 '" + png + "' 3");
    CHECK(art.code == 0 && cefSrv.expressions.back() == "(async()=>{ await SteamClient.Apps.SetCustomArtworkForApp(555, '" + base64Encode(pngData) + "', 'png', 3); return 1 })()",
          "steam-art custom sends the file base64 encoded");
    std::string jpg = g_tmp + "/art.jpg";
    writeFileAtomic(jpg, "notreallyjpeg");
    runTool(env, "steam-art custom 555 '" + jpg + "' 1");
    CHECK(cefSrv.expressions.back().find("'bm90cmVhbGx5anBlZw==', 'jpeg', 1)") != std::string::npos, "a .jpg is sent with the jpeg mime");
    runTool(env, "steam-art icon 555 '/x/a_icon.png'");
    CHECK_EQ(cefSrv.expressions.back(), "(()=>{SteamClient.Apps.SetShortcutIcon(555,\"/x/a_icon.png\"); return 1})()", "steam-art icon");
    CHECK(runTool(env, "steam-art custom 555/1 '" + png + "' 3").code == cef::kExitUsage && runTool(env, "steam-art custom 555 '" + png + "' 9").code == cef::kExitUsage, "bad appid or kind refused");
    std::string conf = g_tmp + "/ml.conf";
    writeFileAtomic(conf, "[hosts]\n1\\hostname=gaming-pc\nsize=1\n");
    CHECK(runTool("", "last-pc '" + conf + "'").out == "gaming-pc\n", "last-pc");
}

// ---- cef --show / --look: is the flat window shown in the headset? (1.3.4's steam_cef.py tests) -----------
static const std::string KEY = "valve.steam.desktopgame.1234567890";
// the other dashboard overlays of an open and of a closed dashboard (the app ids of one start as the other's do)
static const std::string OPEN =
    "'valve.steam.desktopgame.12345678900' -- 'another', size=0x0 not_visible VROverlayType_Dashboard_Main flags=0x8000\n"
    "'a.dashboard.main' -- 'Steam', size=64x64 visible VROverlayType_Dashboard_Main flags=0x29e28000 dashboard, smooth_scroll\n"
    "'a.hud' -- 'x', size=64x64 visible VROverlayType_World flags=0x0\n";

static std::string replaceAll(std::string s, const std::string& a, const std::string& b) {
    for (size_t at = s.find(a); at != std::string::npos; at = s.find(a, at + b.size())) s.replace(at, a.size(), b);
    return s;
}
static const std::string CLOSED = replaceAll(OPEN, "size=64x64 visible VROverlayType_Dashboard_Main", "size=64x64 not_visible VROverlayType_Dashboard_Main");

// The window's own line as the Frame's SteamVR writes it (2026-11-25), and its layers' (made up)
static std::string ovLine(const std::string& size = "0x0", const std::string& flags = "0x29e28000", const std::string& vis = "visible", int layers = 1) {
    std::string s = "'" + KEY + "' -- 'Moonlight XR for Frame', size=" + size + " " + vis + " VROverlayType_Dashboard_Main flags=" + flags +
                    " dashboard, smooth_scroll, is_premult overlayhandle=0x000000e600000027\n";
    for (int n = 0; n < layers; n++) s += "'" + KEY + ".layer" + std::to_string(n) + "' -- 'x', size=0x0 " + vis + " VROverlayType_Subview flags=0x0\n";
    return s;
}
static const std::string HIDDEN = ovLine("0x0", "0x29e28000", "not_visible");

static const char* const FAKE_VRCMD =
    "#!/bin/bash\n"
    "# --overlays prints $OVL/state (and from the Nth call on, $OVL/state.N); a dock to W makes $OVL/dock.W the state\n"
    "echo \"$*\" >> \"$OVL/log\"\n"
    "case \"$1\" in\n"
    "  --overlays) n=$(grep -c -- --overlays \"$OVL/log\"); [ -e \"$OVL/state.$n\" ] && cp \"$OVL/state.$n\" \"$OVL/state\"\n"
    "              cat \"$OVL/state\" 2>/dev/null; exit \"${VRCMD_EXIT:-0}\";;\n"
    "  --dock-overlay) [ -e \"$OVL/dock.$2\" ] && cp \"$OVL/dock.$2\" \"$OVL/state\"; exit 0;;\n"
    "esac\n";

struct ShowRun { int code; std::string out; std::vector<std::string> calls, js; };
struct ShowOpts {
    std::vector<std::pair<std::string, std::string>> files;
    std::string seconds = "1";
    bool cefFails = false;
    std::string env, path, app = "1234567890", cmd = "--show";
};
static int g_showN = 0;
static ShowRun runShow(const ShowOpts& o) {
    std::string d = g_tmp + "/show" + std::to_string(g_showN++);
    makeDirs(d);
    std::string exe = d + "/vrcmd";
    writeFileAtomic(exe, FAKE_VRCMD, 0755);
    for (const auto& f : o.files) writeFileAtomic(d + "/" + f.first, f.second);
    FakeCef cefSrv;
    bool fails = o.cefFails;
    cefSrv.answer = [fails](const std::string&) { return fails ? std::string("!x") : std::string("null"); };
    Run r = runTool("STEAM_CEF_PORT=" + std::to_string(cefSrv.port) + " MLXR_VRCMD='" + (o.path.empty() ? exe : o.path) + "' OVL='" + d + "' " + o.env,
                    "cef " + o.cmd + " " + o.app + (o.seconds.empty() ? "" : " " + o.seconds));
    ShowRun s{r.code, r.out, {}, cefSrv.expressions};
    std::string log;
    if (readFile(d + "/log", log)) {
        size_t pos = 0, nl;
        while ((nl = log.find('\n', pos)) != std::string::npos) { s.calls.push_back(log.substr(pos, nl - pos)); pos = nl + 1; }
    }
    return s;
}
static std::vector<std::string> docksOf(const std::vector<std::string>& calls) {
    std::vector<std::string> d;
    for (const std::string& c : calls) if (c.compare(0, 14, "--dock-overlay") == 0) d.push_back(c);
    return d;
}
static size_t countOf(const std::vector<std::string>& v, const std::string& x) { return (size_t)std::count(v.begin(), v.end(), x); }
static bool has(const std::string& s, const std::string& x) { return s.find(x) != std::string::npos; }

static void testShow() {
    // the parsers
    cef::OverlayLines ol = cef::overlayLines(OPEN + ovLine() + "'" + KEY + ".layer7' -- 'x', not_visible VROverlayType_Subview flags=0x0\n", KEY);
    std::string own = ovLine("0x0", "0x29e28000", "visible", 0);
    own.pop_back();
    CHECK(ol.listed && ol.own == own && ol.layers == 1, "--show: the window's own line and its visible layers");
    cef::OverlayLines none = cef::overlayLines(OPEN, KEY);
    CHECK(!none.listed && none.layers == 0, "--show: another app's overlay is not it");
    cef::OverlayState st = cef::overlayState(ovLine());
    CHECK(st.inDashboard && st.visible == 1, "overlay: in the dashboard, visible");
    st = cef::overlayState(ovLine("0x0", "0x10", "not_visible"));
    CHECK(!st.inDashboard && st.visible == 0, "overlay: nothing of it");
    st = cef::overlayState("'" + KEY + "' x size=64x64 flags=0x8000 visible VROverlayType");
    CHECK(st.inDashboard && st.visible == 1, "overlay: the fields in another order");
    st = cef::overlayState("'" + KEY + "' -- 'x', size=64x64 shown");
    CHECK(!st.inDashboard && st.visible == -1, "overlay: a line that does not say is not guessed at");
    st = cef::overlayState("'" + KEY + "' -- 'x', xflags=0x8000 not_visible VROverlayType");
    CHECK(!st.inDashboard && st.visible == 0, "overlay: flags= only as a word of its own");
    CHECK(cef::dashboardOpen(OPEN + HIDDEN, KEY) == 1, "dashboard: another of its overlays visible: open");
    CHECK(cef::dashboardOpen(CLOSED + HIDDEN, KEY) == 0, "dashboard: none of the others visible: closed");
    std::vector<std::string> by{"x"};
    CHECK(cef::dashboardOpen(ovLine() + "'a.hud' -- 'x', visible VROverlayType_World flags=0x0\n", KEY, &by) == -1 && by.empty(),
          "dashboard: the window's own lines and others say nothing of it");
    cef::dashboardOpen(OPEN, KEY, &by);
    CHECK(!by.empty() && by[0] == "a.dashboard.main visible", "dashboard: what it is told by is named");

    // a window on show has no size to SteamVR: visible with a layer is shown
    ShowRun r;
    for (const char* size : {"0x0", "1920x1080"}) {
        ShowOpts o;
        o.files = {{"state", OPEN + ovLine(size)}};
        r = runShow(o);
        CHECK(r.code == 0 && r.calls == std::vector<std::string>{"--overlays"} && r.js.empty(), (std::string("--show: shown at ") + size + ": one look, nothing asked or moved").c_str());
    }
    CHECK(has(r.out, "in the dashboard, visible, 1 layers visible") && has(r.out, "['" + KEY + "' -- "), "--show: SteamVR's own line is said");
    CHECK(has(r.out, "the dashboard is open [2 other dashboard overlays: a.dashboard.main visible"), "--show: and what says the dashboard is open");
    {
        ShowOpts o; o.files = {{"state", CLOSED + ovLine()}};
        CHECK(runShow(o).code == 0, "--show: shown, whatever the rest says");
    }
    {   // the overlay comes late (gamescope makes it again), and the dashboard shows it then
        ShowOpts o; o.files = {{"state", OPEN}, {"state.2", OPEN + ovLine("0x0", "0x0", "not_visible")}, {"state.3", OPEN + ovLine()}}; o.seconds = "5";
        r = runShow(o);
        CHECK(r.code == 0 && docksOf(r.calls).empty() && r.js.empty(), "--show: waits for the overlay, nothing moved");
        CHECK(has(r.out, "SteamVR has no overlay") && has(r.out, "not in the dashboard, not visible"), "--show: each state is said");
    }
    {   // not shown with the dashboard open: asked for first
        ShowOpts o; o.files = {{"state", OPEN + HIDDEN}, {"state.2", OPEN + ovLine()}};
        r = runShow(o);
        CHECK(r.code == 0 && r.js.size() == 1 && has(r.js[0], "ShowDashboard") && has(r.js[0], KEY) && docksOf(r.calls).empty(), "--show: asked Steam for it first");
        CHECK(r.js.size() == 1 && r.js[0] == "SteamClient.OpenVR.VROverlay.ShowDashboard(\"" + KEY + "\")", "--show: the call Steam gets");
    }
    {   // then docked again
        ShowOpts o; o.files = {{"state", OPEN + HIDDEN}, {"dock.dashboard", OPEN + ovLine()}};
        r = runShow(o);
        CHECK(r.code == 0 && r.js.size() == 2 && docksOf(r.calls) == std::vector<std::string>{"--dock-overlay dashboard " + KEY}, "--show: docked into the dashboard again");
        CHECK(has(r.out, "not shown, try 2 of 3: docking it again (dashboard) and asking Steam for it"), "--show: the try is said");
    }
    {
        ShowOpts o; o.files = {{"state", OPEN + HIDDEN}, {"state.4", OPEN + ovLine()}};
        r = runShow(o);
        CHECK(r.code == 0 && docksOf(r.calls) == std::vector<std::string>(2, "--dock-overlay dashboard " + KEY), "--show: and once more, never anywhere but the dashboard");
    }
    {   // bounded
        ShowOpts o; o.files = {{"state", OPEN + HIDDEN}};
        r = runShow(o);
        CHECK(r.code == cef::kExitNotShown && r.js.size() == 3 && docksOf(r.calls).size() == 2 && countOf(r.calls, "--overlays") == 4, "--show: three tries, then it says so");
    }
    {   // Steam's overlay page in its place: neither asked for nor docked, which wouldn't help; the launcher does
        const std::string page = "'valve.steam.gamepadui.appoverlay.1234567890.77' -- 'x', size=64x64 visible VROverlayType_Dashboard_Main flags=0x8000\n";
        ShowOpts o; o.files = {{"state", OPEN + page + HIDDEN}};
        r = runShow(o);
        CHECK(r.code == cef::kExitOverlayPage && r.js.empty() && docksOf(r.calls).empty() && has(r.out, "Steam's overlay page is up in its place"), "--show: Steam's overlay page in its place");
        o.cmd = "--look"; o.seconds = "";
        CHECK(runShow(o).code == cef::kExitOverlayPage, "--look: Steam's overlay page in its place");
        o.files = {{"state", OPEN + page + ovLine()}};
        CHECK(runShow(o).code == 0, "--look: shown beside it");
        o.files = {{"state", OPEN + replaceAll(page, "64x64 visible", "64x64 not_visible") + HIDDEN}};
        CHECK(runShow(o).code == cef::kExitNotShown, "--look: that page not shown either");
        o.files = {{"state", OPEN + replaceAll(page, "1234567890.77", "12345678900.77") + HIDDEN}};
        CHECK(runShow(o).code == cef::kExitNotShown, "--look: another app's");
    }
    // no frame of it in the dashboard: a dock would move whichever frame is active, so Steam is asked and nothing moved
    for (const auto& w : std::vector<std::pair<std::string, std::string>>{{"no flag", OPEN + ovLine("0x0", "0x10", "not_visible")}, {"no overlay", OPEN}}) {
        ShowOpts o; o.files = {{"state", w.second}};
        r = runShow(o);
        CHECK(r.code == cef::kExitNoFrame && r.js.size() == 3 && docksOf(r.calls).empty(), ("--show: " + w.first + ": asked for, nothing moved").c_str());
    }
    // a closed dashboard is never opened, nor one that closes meanwhile, nor one that cannot be told
    {
        ShowOpts o; o.files = {{"state", CLOSED + HIDDEN}};
        r = runShow(o);
        CHECK(r.code == cef::kExitClosed && r.js.empty() && docksOf(r.calls).empty() && has(r.out, "left alone, the dashboard is closed"), "--show: a closed dashboard is left closed");
    }
    {
        ShowOpts o; o.files = {{"state", CLOSED}};
        CHECK(runShow(o).code == cef::kExitClosed, "--show: closed, and no overlay: left alone");
    }
    {
        ShowOpts o; o.files = {{"state", OPEN + HIDDEN}, {"state.2", CLOSED + HIDDEN}};
        r = runShow(o);
        CHECK(r.code == cef::kExitClosed && r.js.size() == 1 && docksOf(r.calls).empty(), "--show: the dashboard closed meanwhile: no more tries");
    }
    {
        ShowOpts o; o.files = {{"state", HIDDEN}};
        r = runShow(o);
        CHECK(r.code == cef::kExitCannotTell && r.js.empty() && docksOf(r.calls).empty() && has(r.out, "cannot tell whether the dashboard is open"),
              "--show: nothing says whether the dashboard is open: left alone");
    }
    // nothing to tell it by
    {
        std::vector<std::pair<std::string, ShowOpts>> cases(5);
        cases[0].first = "vrcmd fails"; cases[0].second.files = {{"state", OPEN + HIDDEN}}; cases[0].second.env = "VRCMD_EXIT=1";
        cases[1].first = "an empty listing";
        cases[2].first = "another format"; cases[2].second.files = {{"state", OPEN + "'" + KEY + "' -- 'x', size=64x64 shown\n"}};
        cases[3].first = "visible without a layer"; cases[3].second.files = {{"state", OPEN + ovLine("0x0", "0x29e28000", "visible", 0)}};
        cases[4].first = "no vrcmd"; cases[4].second.path = "/nonexistent/vrcmd";
        for (const auto& c : cases) {
            r = runShow(c.second);
            CHECK(r.code == cef::kExitCannotTell && r.js.empty() && docksOf(r.calls).empty() && has(r.out, "cannot tell"), ("--show: " + c.first + ": cannot tell, nothing moved").c_str());
        }
    }
    {   // Steam does not answer: the docks still run
        ShowOpts o; o.files = {{"state", OPEN + HIDDEN}, {"dock.dashboard", OPEN + ovLine()}}; o.cefFails = true;
        r = runShow(o);
        CHECK(r.code == 0 && has(r.out, "ShowDashboard failed"), "--show: goes on without Steam");
    }
    {   // every line is out as it is said (the launcher reads them live and keeps the last), the time first
        ShowOpts o; o.files = {{"state", OPEN + HIDDEN}};
        r = runShow(o);
        CHECK(r.out.compare(0, 6, "0.0 s:") == 0 && has(r.out, " s: not shown, try 3 of 3: docking it again (dashboard) and asking Steam for it\n"), "--show: one line a step, the time first");
    }
    // --look: one reading, nothing asked or moved whatever it says
    for (const auto& w : std::vector<std::tuple<std::string, std::string, int>>{{"shown", OPEN + ovLine(), 0}, {"not shown", OPEN + HIDDEN, cef::kExitNotShown},
                                                                                {"no overlay", OPEN, cef::kExitNoFrame}, {"closed", CLOSED + HIDDEN, cef::kExitNotShown},
                                                                                {"an empty listing", "", cef::kExitCannotTell}}) {
        ShowOpts o; o.files = {{"state", std::get<1>(w)}}; o.seconds = ""; o.cmd = "--look";
        r = runShow(o);
        CHECK(r.code == std::get<2>(w) && r.calls == std::vector<std::string>{"--overlays"} && r.js.empty(), ("--look: " + std::get<0>(w) + ": one look").c_str());
    }
    CHECK(runTool("", "cef --look").code == cef::kExitUsage && runTool("", "cef --look 1 2").code == cef::kExitUsage, "usage: --look");
    for (const char* bad : {"--show", "--show 12a", "--show 12345678901", "--show 1 2 3", "--show 1 x"})
        CHECK(runTool("", std::string("cef ") + bad).code == cef::kExitUsage, (std::string("usage: ") + bad).c_str());
    // the app id as a number, as before
    {
        ShowOpts o; o.files = {{"state", OPEN + ovLine()}}; o.app = "001234567890"; o.cmd = "--look"; o.seconds = "";
        CHECK(runShow(o).code == cef::kExitUsage, "--look: twelve digits are too many");
        o.app = "01234567890";
        CHECK(runShow(o).code == cef::kExitUsage, "--look: eleven digits too");
    }
    // without MLXR_VRCMD SteamVR has to run first (here it does not): cannot tell, nothing run
    Run nv = runTool("MLXR_VRCMD= PATH=/nonexistent", "cef --look 1");
    CHECK(nv.code == cef::kExitCannotTell && has(nv.out, "cannot tell"), "--look: no vrcmd or no SteamVR: cannot tell");
}

static void testDockIcon() {
    std::string home = g_tmp + "/dockhome", dest = g_tmp + "/dockapp";
    makeDirs(home + "/.local/share/Steam/userdata/1/config");
    makeDirs(dest + "/assets");
    std::string cp = "cp -r '" + g_branding + "' '" + dest + "/assets/branding'";
    CHECK(system(cp.c_str()) == 0, "branding copied");
    writeFileAtomic(dest + "/moonlight-xr-launcher.sh", "#!/bin/sh\n", 0755);
    unsigned appid = 2761093165u;
    bool f = false;
    writeIfChanged(home + "/.local/share/Steam/userdata/1/config/shortcuts.vdf",
                   std::string("\0shortcuts\0", 11) + vdfEntry(111, "Other", "\"/bin/true\"") + vdfEntry(appid, "Moonlight XR for Frame", "\"" + dest + "/moonlight-xr-launcher.sh\"") + "\x08\x08", f);
    std::string env = "HOME='" + home + "' MLXR_VRSERVER_RUNNING=0 MLXR_VRCMD=" + g_tmp + "/no-vrcmd";
    Run r = runTool(env, "dock-icon install '" + dest + "/'");
    CHECK_EQ(r.out, "dock icon (steam.app.2761093165): 5 icon/desktop file(s) updated (moonlight-xr-launcher.png in hicolor, moonlight-xr-launcher.desktop); "
                    "SteamVR app manifest written; added to SteamVR's appconfig.json (SteamVR is not running: it is read at the next SteamVR start)\n",
             "install output (the appid found in shortcuts.vdf)");
    int bad = 0;
    for (int s : {64, 128, 256, 512}) {
        std::string p = home + "/.local/share/icons/hicolor/" + std::to_string(s) + "x" + std::to_string(s) + "/apps/moonlight-xr-launcher.png", d, src;
        readFile(p, d);
        readFile(dest + "/assets/branding/icon-" + std::to_string(s) + ".png", src);
        if (d.empty() || d != src) bad++;
    }
    CHECK(bad == 0, "every icon size installed byte for byte");
    std::string desk;
    readFile(home + "/.local/share/applications/moonlight-xr-launcher.desktop", desk);
    CHECK_EQ(desk, dockicon::desktopText(appid), "the .desktop file");
    CHECK(desk.find("Icon=moonlight-xr-launcher\n") != std::string::npos && desk.find("StartupWMClass=moonlight-xr-launcher\n") != std::string::npos &&
              desk.find("NoDisplay=true\n") != std::string::npos,
          ".desktop ties the window class to the icon");
    std::string man;
    readFile(dest + "/moonlight-xr.vrmanifest", man);
    auto mj = Json::parse(man);
    CHECK(mj && man.back() == '\n', "manifest is JSON ending in a newline");
    if (mj) {
        const Json& app = mj->find("applications")->items()[0];
        CHECK(app.stringOr("app_key", "") == "steam.app.2761093165" && app.stringOr("binary_path_linux_arm", "") == dest + "/moonlight-xr-launcher.sh" &&
                  app.stringOr("image_path", "") == dest + "/assets/branding/icon-512.png" && app.find("is_internal")->asBool() &&
                  app.find("strings")->find("en_us")->stringOr("name", "") == "Moonlight XR for Frame",
              "manifest fields");
        CHECK(app.find("image_path_capsule") != nullptr, "the portrait is the capsule image");
    }
    CHECK(man.compare(0, 44, "{\n  \"source\": \"builtin\",\n  \"applications\": [") == 0, "manifest layout as json.dumps(indent=2)");
    std::string ac;
    readFile(home + "/.config/openvr/config/appconfig.json", ac);
    CHECK_EQ(ac, "{\n   \"manifest_paths\": [\n      \"" + dest + "/moonlight-xr.vrmanifest\"\n   ]\n}", "appconfig.json (indent 3, no trailing newline)");
    struct stat s1, s2;
    std::string manPath = dest + "/moonlight-xr.vrmanifest";
    stat(manPath.c_str(), &s1);
    Run again = runTool(env, "dock-icon install '" + dest + "'");
    stat(manPath.c_str(), &s2);
    CHECK(again.code == 0 && again.out.find("0 icon/desktop file(s) updated") != std::string::npos && again.out.find("SteamVR app manifest unchanged") != std::string::npos &&
              again.out.find("added to SteamVR's appconfig.json") == std::string::npos,
          "a second run changes nothing");
    CHECK(s1.st_mtime == s2.st_mtime && s1.st_ino == s2.st_ino, "the manifest was not rewritten");

    // a running SteamVR with a vrcmd that succeeds, and one that fails
    writeFileAtomic(g_tmp + "/vrcmd-ok", "#!/bin/sh\necho \"$@\" > '" + g_tmp + "/vrcmd.args'; [ -z \"$LD_LIBRARY_PATH\" ] || echo LD >> '" + g_tmp + "/vrcmd.args'\n", 0755);
    Run ok = runTool("LD_LIBRARY_PATH=/x HOME='" + home + "' MLXR_VRSERVER_RUNNING=1 MLXR_VRCMD=" + g_tmp + "/vrcmd-ok", "dock-icon install '" + dest + "' --appid 2761093165");
    std::string args;
    readFile(g_tmp + "/vrcmd.args", args);
    CHECK(ok.out.find("SteamVR app manifest registered with the running SteamVR") != std::string::npos && args == "--appmanifest " + manPath + "\n", "vrcmd gets --appmanifest, without LD_LIBRARY_PATH");
    writeFileAtomic(g_tmp + "/vrcmd-bad", "#!/bin/sh\nexit 3\n", 0755);
    Run bad2 = runTool("HOME='" + home + "' MLXR_VRSERVER_RUNNING=1 MLXR_VRCMD=" + g_tmp + "/vrcmd-bad", "dock-icon install '" + dest + "'");
    CHECK(bad2.out.find("vrcmd could not register it (it loads at the next SteamVR start)") != std::string::npos, "a failing vrcmd is reported");
    // no shortcut: says so and exits 1
    Run none = runTool("HOME='" + g_tmp + "/emptyhome' MLXR_VRSERVER_RUNNING=0", "dock-icon install '" + dest + "'");
    CHECK(none.code == 1 && none.out == "dock icon: no Steam shortcut for this install yet; run install.sh again once the shortcut exists\n", "no shortcut yet");
    CHECK(runTool(env, "dock-icon").code == 2 && runTool(env, "dock-icon install '" + dest + "' --appid x").code == 2, "usage errors exit 2");
    Run rm = runTool(env, "dock-icon remove '" + dest + "'");
    CHECK(rm.code == 0 && rm.out == "dock icon: files removed (SteamVR forgets the manifest at its next start)\n", "remove output");
    CHECK(!pathExists(manPath) && !pathExists(home + "/.local/share/applications/moonlight-xr-launcher.desktop") &&
              !pathExists(home + "/.local/share/icons/hicolor/64x64/apps/moonlight-xr-launcher.png"),
          "remove deletes the files");
    readFile(home + "/.config/openvr/config/appconfig.json", ac);
    CHECK_EQ(ac, "{\n   \"manifest_paths\": []\n}", "remove drops the manifest path from appconfig.json");
    // appconfig editing keeps other keys, order and other paths
    auto e = dockicon::appconfigEdited("{\"a\": 1, \"manifest_paths\": [\"/x\", \"/y\"], \"z\": {\"k\": true}}", "/n", "/x");
    CHECK(e && *e == "{\n   \"a\": 1,\n   \"manifest_paths\": [\n      \"/y\",\n      \"/n\"\n   ],\n   \"z\": {\n      \"k\": true\n   }\n}", "appconfig edit keeps everything else");
    CHECK(!dockicon::appconfigEdited("{\"manifest_paths\": [\"/n\"]}", "/n", "").has_value(), "nothing to change: no write");
    auto fresh = dockicon::appconfigEdited("", "/n", "");
    CHECK(fresh && *fresh == "{\n   \"manifest_paths\": [\n      \"/n\"\n   ]\n}", "an absent appconfig.json is made");
}

static void testSeed() {
    auto un = [](const std::string& raw) {
        std::string o;
        for (unsigned c : seedqt::qtUnescape(raw)) o += c < 256 ? std::string(1, (char)c) : "?";
        return o;
    };
    CHECK_EQ(un("a\\nb\\x41\\x4a\\101\\\\\"q\"w"), "a\nbAJA\\qw", "Qt escapes: C escapes, greedy hex, octal, quotes toggle and vanish");
    auto v = seedqt::decodeValue("@ByteArray(-----BEGIN X-----\\n\\x01\\0\\377)");
    CHECK(v.isBytes && v.data == std::string("-----BEGIN X-----\n\x01") + std::string("\0\xFF", 2), "@ByteArray decodes to bytes");
    auto t = seedqt::decodeValue("  plain text ");
    CHECK(!t.isBytes && t.data == "plain text", "plain text");
    auto ini = seedqt::parseIni("; c\n[General]\nkey=v\\n=1\n  [x]\n[hosts]\n1\\uuid = abc\nsize=1\n[General]\nmore=2\r\n");
    CHECK(ini["General"]["key"] == "v\\n=1" && ini["General"]["more"] == "2" && ini["hosts"]["1\\uuid"] == " abc" && !ini.count("x"),
          "INI parse: first '=' splits, repeated sections merge, an indented [x] is no section");
    std::string fakePem = "-----BEGIN CERTIFICATE-----\naGVsbG8=\n-----END CERTIFICATE-----\n";
    CHECK_EQ(seedqt::pemFingerprint(fakePem), sha256Hex("hello"), "PEM fingerprint is the SHA-256 of the DER");
    CHECK(seedqt::pemFingerprint("-----BEGIN CERTIFICATE-----\nabc\n-----END CERTIFICATE-----").empty() && seedqt::pemFingerprint("nothing").empty(), "no fingerprint without a certificate");
    CHECK(seedqt::looksLikeKey("-----BEGIN RSA PRIVATE KEY-----\nx\n-----END RSA PRIVATE KEY-----") && !seedqt::looksLikeKey("-----BEGIN CERTIFICATE-----\n-----END CERTIFICATE-----"), "key detection");

    // the whole import
    std::string d = g_tmp + "/seed";
    makeDirs(d);
    std::string pem = "-----BEGIN CERTIFICATE-----\\naGVsbG8=\\n-----END CERTIFICATE-----\\n";
    std::string srv = "-----BEGIN CERTIFICATE-----\\nd29ybGQ=\\n-----END CERTIFICATE-----\\n";
    std::string key = "-----BEGIN PRIVATE KEY-----\\nS0VZ\\n-----END PRIVATE KEY-----\\n";
    std::string conf =
        "[General]\ncertificate=\"@ByteArray(" + pem + ")\"\nkey=\"@ByteArray(" + key + ")\"\nuniqueid=0123456789ABCDEF\n\n[hosts]\n"
        "1\\hostname=gaming-pc\n1\\uuid=6E1F0C2A-3B4D-4E5F-8A9B-0C1D2E3F4A5B\n1\\manualaddress=\n1\\localaddress=100.64.0.5\n1\\localport=47989\n"
        "1\\remoteaddress=203.0.113.7\n1\\remoteport=48000\n1\\ipv6address=127.0.0.1\n1\\mac=@ByteArray(\\xaa\\xbb\\xcc\\x1\\x2\\x3)\n"
        "1\\srvcert=\"@ByteArray(" + srv + ")\"\n1\\apps\\1\\name=Desktop\n1\\apps\\2\\name=Steam\n"
        "2\\hostname=No uuid\n3\\hostname=laptop\n3\\uuid=ab cd\n3\\localaddress=localhost\nsize=3\n";
    writeFileAtomic(d + "/Moonlight.conf", conf);
    std::string dest = d + "/dest", env = "HOME='" + d + "/h'";
    Run r = runTool(env, "seed-moonlight-qt --conf '" + d + "/Moonlight.conf' --dest '" + dest + "'");
    CHECK(r.code == 0, "seed exits 0");
    std::string want = "source: " + d + "/Moonlight.conf (" + std::to_string(conf.size()) + " bytes)\n"
        "identity: unique id imported\n"
        "identity: imported client.pem (sha256 " + sha256Hex("hello") + ") and client.key (" + std::to_string(std::string("-----BEGIN PRIVATE KEY-----\nS0VZ\n-----END PRIVATE KEY-----\n").size()) + " bytes, mode 0600)\n"
        "host #1: gaming-pc uuid=6E1F0C2A-3B4D-4E5F-8A9B-0C1D2E3F4A5B address=100.64.0.5 extra=203.0.113.7 mac=aa:bb:cc:01:02:03 paired(cert)=yes sha256=" + sha256Hex("world").substr(0, 16) + "... apps=2\n"
        "host #2 (No uuid): no uuid, skipped\n"
        "host #3: laptop uuid=ab cd address=- extra=- mac=- paired(cert)=NO apps=0\n"
        "hosts: 2 imported into " + dest + "/hosts.ini\n";
    CHECK_EQ(r.out, want, "seed output");
    std::string pemOut, keyOut, uid, hosts, cert;
    readFile(dest + "/client.pem", pemOut);
    readFile(dest + "/client.key", keyOut);
    readFile(dest + "/uniqueid", uid);
    readFile(dest + "/hosts.ini", hosts);
    CHECK_EQ(pemOut, "-----BEGIN CERTIFICATE-----\naGVsbG8=\n-----END CERTIFICATE-----\n", "client.pem");
    CHECK_EQ(keyOut, "-----BEGIN PRIVATE KEY-----\nS0VZ\n-----END PRIVATE KEY-----\n", "client.key");
    CHECK_EQ(uid, "0123456789abcdef\n", "uniqueid lower-cased");
    CHECK(hosts.compare(0, 72, "# Moonlight XR hosts. Pinned server certificates live in servercerts/.\n\n") == 0 &&
              hosts.find("[6E1F0C2A-3B4D-4E5F-8A9B-0C1D2E3F4A5B]\nname = gaming-pc\naddress = 100.64.0.5\nextra_addresses = 203.0.113.7\nmac = aa:bb:cc:01:02:03\nhttp_port = 47989\n"
                         "https_port = 47984\ncert = servercerts/6E1F0C2A-3B4D-4E5F-8A9B-0C1D2E3F4A5B.pem\n") != std::string::npos &&
              hosts.find("\n[ab cd]\nname = laptop\nhttp_port = 47989\nhttps_port = 47984\n") != std::string::npos,
          "hosts.ini keys in the old order, empty values left out");
    readFile(dest + "/servercerts/6E1F0C2A-3B4D-4E5F-8A9B-0C1D2E3F4A5B.pem", cert);
    CHECK_EQ(cert, "-----BEGIN CERTIFICATE-----\nd29ybGQ=\n-----END CERTIFICATE-----\n", "pinned server cert");
    auto mode = [](const std::string& p) { struct stat st; stat(p.c_str(), &st); return (unsigned)(st.st_mode & 07777); };
    CHECK(mode(dest) == 0700 && mode(dest + "/client.key") == 0600 && mode(dest + "/client.pem") == 0644 && mode(dest + "/hosts.ini") == 0600 &&
              mode(dest + "/servercerts") == 0700 && mode(dest + "/uniqueid") == 0600,
          "modes");
    std::string orig;
    readFile(d + "/Moonlight.conf", orig);
    CHECK(orig == conf, "the Qt config is untouched");
    Run again = runTool(env, "seed-moonlight-qt --conf '" + d + "/Moonlight.conf' --dest '" + dest + "'");
    CHECK(again.code == 0 && again.out.find("identity: destination already has client.pem/client.key, kept (use --force to replace)\n") != std::string::npos &&
              again.out.find("hosts: 2 imported") != std::string::npos,
          "an existing identity is kept; hosts are updated in place");
    std::string hosts2;
    readFile(dest + "/hosts.ini", hosts2);
    CHECK(hosts2 == hosts, "a second import leaves hosts.ini the same");
    // --force with no unique id removes the old one
    std::string conf2 = conf;
    conf2.replace(conf2.find("uniqueid=0123456789ABCDEF\n"), 26, "");
    writeFileAtomic(d + "/Moonlight2.conf", conf2);
    Run forced = runTool(env, "seed-moonlight-qt --conf '" + d + "/Moonlight2.conf' --dest '" + dest + "' --force");
    CHECK(forced.out.find("identity: Moonlight stored no unique id; a new one is created on first use\n") != std::string::npos && !pathExists(dest + "/uniqueid"),
          "--force without a unique id drops the old one");
    // no identity in the file
    writeFileAtomic(d + "/empty.conf", "[General]\nfoo=1\n");
    Run noId = runTool(env, "seed-moonlight-qt --conf '" + d + "/empty.conf' --dest '" + d + "/dest2'");
    CHECK(noId.code == 4 && noId.out.find("identity: certificate/key not found or unreadable in the [General] section\n") != std::string::npos &&
              noId.out.find("hosts: 0 imported into") != std::string::npos,
          "no identity: exit 4");
    Run noConf = runTool("HOME='" + d + "/nohome'", "seed-moonlight-qt");
    CHECK(noConf.code == 3 && noConf.out == "no Moonlight Qt config found (looked at the flatpak and native locations); nothing to import\n", "no Qt config: exit 3");
    // the default config locations
    makeDirs(d + "/h/.config/Moonlight Game Streaming Project");
    writeFileAtomic(d + "/h/.config/Moonlight Game Streaming Project/Moonlight.conf", "[General]\n");
    Run nat = runTool(env + " MLXR_CONFIG_DIR='" + d + "/dest3'", "seed-moonlight-qt");
    CHECK(nat.out.find("source: " + d + "/h/.config/Moonlight Game Streaming Project/Moonlight.conf") == 0 && pathExists(d + "/dest3"), "native location and MLXR_CONFIG_DIR");
}

static int steamRun(const std::string& env, std::vector<ScWire>& got) {
    std::string out = g_tmp + "/steam.bin";
    std::string cmd = "cd / && env XDG_CACHE_HOME='" + g_tmp + "/cache' MLXR_OPENVR_LIB='" + g_fakeInput + "' " + env + " '" + g_tool
            + "' steam-controller > '" + out + "' 2> '" + g_tmp + "/steam.err'";
    int st = system(cmd.c_str());
    std::string data;
    readFile(out, data);
    got.assign(data.size() / sizeof(ScWire), ScWire());
    if (!got.empty()) std::memcpy(got.data(), data.data(), got.size() * sizeof(ScWire));
    CHECK(data.size() % sizeof(ScWire) == 0, "whole samples and nothing else on stdout");
    return WIFEXITED(st) ? WEXITSTATUS(st) : -1;
}

// The Steam Controller's reader against a stand-in SteamVR: its files, its samples, and what it leaves alone
static void testSteamController() {
    if (g_fakeInput.empty()) return;
    std::vector<ScWire> got;
    CHECK(steamRun("FAKE_SC_POLLS=5", got) == 0 && got.size() == 5, "ends when SteamVR quits");
    if (!got.empty()) {
        const ScWire& w = got.back();
        CHECK(w.magic == SC_WIRE_MAGIC && w.ns > 0, "a sample");
        CHECK(w.flags == (SC_WIRE_LIVE | SC_WIRE_HEAD | SC_WIRE_BUMPER | SC_WIRE_PAD), "the right hand, its bumper and a finger on the pad");
        CHECK(w.trigger == 0.75f && w.grip == 0.25f && w.stick[0] == -0.5f && w.stick[1] == 1.0f, "trigger, grip and stick");
        CHECK(w.pad[0] == 1.5f && w.pad[1] == -2.0f, "the pad as it is, past its edge");
        CHECK(std::fabs(w.head[1] - 1.7f) < 1e-5f && std::fabs(w.head[6] - 1.0f) < 1e-5f, "the head");
        CHECK(std::fabs(w.body[4] - 0.70710678f) < 1e-5f && std::fabs(w.body[6] - 0.70710678f) < 1e-5f && w.body[0] == 0.1f, "the controller's pose");
        CHECK(std::fabs(w.cursor[4] - 0.38268343f) < 1e-5f && std::fabs(w.cursor[6] - 0.92387953f) < 1e-5f, "and where it points");
    }
    CHECK(steamRun("FAKE_SC_POLLS=2 FAKE_SC_HAND=left", got) == 0 && got.size() == 2 && (got[0].flags & SC_WIRE_LEFT) && (got[0].flags & SC_WIRE_LIVE), "the left hand");
    CHECK(steamRun("FAKE_SC_POLLS=2 FAKE_SC_TYPE=frame_controller", got) == 0 && got.size() == 2 && !(got[0].flags & SC_WIRE_LIVE), "another controller is not it");
    CHECK(steamRun("FAKE_SC_GAME=1", got) == 1 && got.empty(), "taken for the game: nothing loaded, nothing read");
    // What SteamVR was given
    std::string dir = g_tmp + "/cache/moonlight-xr/steam-controller", text;
    readFile(dir + "/app.vrmanifest", text);
    auto app = Json::parse(text);
    CHECK(app && app->find("applications")->items()[0].stringOr("app_key", "") == steamctl::kAppKey, "the application's key");
    char real[4096] = "";
    CHECK(app && realpath(g_tool.c_str(), real)
          && app->find("applications")->items()[0].stringOr("binary_path_linux_arm", "") == real, "its program");
    readFile(dir + "/actions.json", text);
    auto acts = Json::parse(text);
    CHECK(acts && acts->find("default_bindings")->items().size() == 1
          && acts->find("default_bindings")->items()[0].stringOr("controller_type", "") == steamctl::kControllerType, "a binding for that type alone");
    std::string file = acts ? acts->find("default_bindings")->items()[0].stringOr("binding_url", "") : "";
    readFile(dir + "/" + file, text);
    auto bind = Json::parse(text);
    const Json* set = bind ? bind->find("bindings")->find("/actions/pointer") : nullptr;
    CHECK(set && set->find("poses")->items().size() == 4 && set->find("sources")->items().size() == 12, "both hands' poses and sources");
    CHECK(bind && bind->stringOr("controller_type", "") == steamctl::kControllerType, "the binding's type");
    // Every output bound is an action, and every action is bound on both hands
    int outs = 0;
    std::string all = acts ? acts->find("actions")->dump() : "";
    if (set) {
        for (const Json& s : set->find("sources")->items())
            for (const auto& in : s.find("inputs")->members()) {
                outs++;
                CHECK(all.find("\"" + in.second.stringOr("output", "?") + "\"") != std::string::npos, "an output that is an action");
            }
        for (const Json& p : set->find("poses")->items()) CHECK(all.find("\"" + p.stringOr("output", "?") + "\"") != std::string::npos, "a pose that is an action");
    }
    CHECK(acts && outs + 4 == 2 * (int)acts->find("actions")->items().size(), "all of them on both hands");
    // Turned half round, about any axis
    const float half[3][4] = { { -1, 0, 0, 1 }, { 0, 1, 0, 2 }, { 0, 0, -1, 3 } };
    float p[7];
    steamctl::poseOfMatrix(half, p);
    CHECK(p[0] == 1 && p[1] == 2 && p[2] == 3 && std::fabs(std::fabs(p[4]) - 1) < 1e-5f && std::fabs(p[6]) < 1e-5f, "a half turn");
}

static void testVrtiming() {
    std::string log = g_tmp + "/vrtiming.log";
    Run r = runTool("MLXR_OPENVR_LIB='" + g_fakeOpenvr + "'", "vrtiming 3 '" + log + "'");
    std::string text;
    readFile(log, text);
    CHECK(r.code == 0 && r.out == text, "stdout and the file carry the same lines");
    std::vector<std::string> lines;
    for (size_t p = 0; p < text.size();) {
        size_t n = text.find('\n', p);
        lines.push_back(text.substr(p, n - p));
        p = n + 1;
    }
    CHECK(lines.size() >= 6, "header, rows and footers");
    if (lines.size() < 6) return;
    CHECK(lines[0].compare(0, 53, "# scene app pid 4242; per second: compositor frames, ") == 0, "first header line");
    CHECK(lines[1].size() == 21 && lines[1].compare(0, 2, "# ") == 0 && lines[1][6] == '-', "date line");
    CHECK_EQ(lines[2], "time      frames reused mispres dropped rp_cpu rp_gpu async motion  compGPU  interval(avg/max)  app(avg/max)  vsyncs", "column header");
    bool row = false;
    for (auto& l : lines)
        if (l.size() > 9 && l[2] == ':' && l[5] == ':' && l.find("2.50") != std::string::npos && l.find("11.10/11.10  ") != std::string::npos && l.find("2.00/2.00  ") != std::string::npos) row = true;
    CHECK(row, "a per-second row with the compositor's values");
    CHECK(lines[lines.size() - 2].compare(0, 28, "# window totals: {'frames': ") == 0, "window totals line, in Python's dict format");
    CHECK(lines.back().compare(0, 50, "# SteamVR cumulative for pid 4242 over the run: pr") == 0 && lines.back().find("frames with depth 0") != std::string::npos, "cumulative line");
    std::vector<vrtiming::Sample> win = {{1, 2, 1, 0, 1, 2.5f, 11.1f, 2.0f, 2}, {2, 1, 0, 3, 4, 3.5f, 22.2f, 0.0f, 3}};
    CHECK_EQ(vrtiming::rowText("12:34:56", win), "12:34:56      2      1       1       3      1      0     1      0    3.00    16.65/22.20       2.00/2.00     2.50", "row text");
    CHECK(vrtiming::nextRow(100, 100) == 101 && vrtiming::nextRow(100, 100.2) == 101 && vrtiming::nextRow(100, 101) == 101, "a row a second, late or not");
    CHECK(vrtiming::nextRow(100, 700) == 701 && vrtiming::nextRow(100, 101.25) == 102.25, "after a stretch with no frames, not one a look until it has caught up");
    Run noLib = runTool("MLXR_OPENVR_LIB=/nonexistent/lib.so", "vrtiming 1");
    CHECK(noLib.code == 1, "no library: exit 1");
}

static void testFrameModelsSmoke() {
    // a made-up pair: a tetrahedron body, a flat texture; the deep checks are tests/frame-models/test_converter.py
    std::string root = g_tmp + "/rm";
    for (const char* hand : {"left", "right"}) {
        std::string name = std::string("frame_controller_") + hand, d = root + "/" + name;
        makeDirs(d);
        const char* obj = "v 0 0 0\nv 1 0 0\nv 0 1 0\nv 0 0 1\nvt 0 0\nvt 1 0\nvt 0 1\nvn 0 0 -1\nvn 0 -1 0\nvn -1 0 0\nvn 1 1 1\n"
                          "f 1/1/1 3/3/1 2/2/1\nf 1/1/2 2/2/2 4/1/2\nf 1/1/3 4/1/3 3/3/3\nf 2/2/4 3/3/4 4/1/4\n";
        writeFileAtomic(d + "/" + name + "_body.obj", obj);
        writeFileAtomic(d + "/" + name + ".json",
                        "{\"components\": {\"body\": {\"filename\": \"" + name + "_body.obj\", \"component_local\": {\"origin\": [0,0,0]}},"
                        "\"openxr_grip\": {\"component_local\": {\"origin\": [0.5, 0, 0], \"rotate_xyz\": [0, 0, 90]}}}}");
        unsigned char px[2 * 2 * 3];
        std::memset(px, 200, sizeof px);
        stbi_write_png((d + "/" + name + "_color.png").c_str(), 2, 2, 3, px, 6);
    }
    std::string out = g_tmp + "/fm-out";
    Run r = runTool("", "frame-models '" + out + "' '" + root + "'");
    CHECK(r.code == 0 && r.out == "left: 4 triangles of 4, 12 vertices, 1 components, textures 2x2\nright: 4 triangles of 4, 12 vertices, 1 components, textures 2x2\n", "frame-models summary lines");
    std::string m;
    readFile(out + "/frame_controller_left.model", m);
    CHECK(m.size() == 32 + 208 + 12 * 48 + 12 * 4 + 2 * 2 * 2 * 4 && m.compare(0, 4, "MXFM") == 0 && m[4] == 2, "MXFM size and header");
    // optional textures are flat stand-ins: AO 255, normal (128, 127 after the green flip, 255), roughness 128
    size_t tex = m.size() - 2 * 16;
    CHECK((unsigned char)m[tex + 3] == 255 && (unsigned char)m[tex + 16] == 128 && (unsigned char)m[tex + 17] == 127 && (unsigned char)m[tex + 18] == 255 && (unsigned char)m[tex + 19] == 128,
          "flat AO, normal and roughness stand-ins");
    std::string again = g_tmp + "/fm-out2", m2;
    runTool("", "frame-models '" + again + "' '" + root + "'");
    readFile(again + "/frame_controller_left.model", m2);
    CHECK(m == m2, "the output is deterministic");
    // both hands or neither
    unlink((root + "/frame_controller_right/frame_controller_right_color.png").c_str());
    std::string none = g_tmp + "/fm-none";
    Run bad = runTool("", "frame-models '" + none + "' '" + root + "'");
    CHECK(bad.code == 1 && !pathExists(none) && bad.out.find("could not convert the Steam Frame controller models") != std::string::npos, "a bad hand writes nothing");
    Run nosrc = runTool("", "frame-models '" + none + "' '" + g_tmp + "/nosuch'");
    CHECK(nosrc.code == 1 && nosrc.out.find("no Steam Frame controller models here (is SteamVR installed?)") != std::string::npos, "no SteamVR");
}

// ---- lane flatvr-140: screen (the flat window to the theater, back into the dashboard) ------------------------
static void testScreen() {
    using namespace mlxr::screen;
    const std::string key = "valve.steam.desktopgame.123";
    std::string listing = "'valve.steam.other' size=10x10 flags=0x8000 visible VROverlayType_Dashboard\n"
                          "'" + key + "' size=1280x720 flags=0x8100 not_visible VROverlayType_Dashboard\r\n";
    auto line = findOverlayLine(listing, key);
    CHECK(line.has_value() && line->find("1280x720") != std::string::npos, "screen: the overlay's line");
    CHECK(!findOverlayLine(listing, "valve.steam.desktopgame.12").has_value(), "screen: a key's prefix is not the key");
    OverlayState st = parseOverlayLine(*line);
    CHECK(st.picture && st.inDashboard && !st.visible, "screen: picture, in the dashboard, not visible");
    st = parseOverlayLine("'k' size=0x0 flags=0x0100 visible VROverlayType_Dashboard");
    CHECK(!st.picture && !st.inDashboard && st.visible, "screen: no picture, not in the dashboard, visible");
    // The command line, against a fake vrcmd: the overlay shows up with a picture on its third listing; the dock is
    // asked only then, and the dashboard is never opened
    std::string dir = g_tmp + "/screen";
    makeDirs(dir);
    std::string fake = dir + "/vrcmd";
    writeFileAtomic(fake,
                    "#!/bin/sh\n"
                    "echo \"$*\" >> '" + dir + "/log'\n"
                    "if [ \"$1\" = --overlays ]; then\n"
                    "  n=$(cat '" + dir + "/n' 2>/dev/null || echo 0); n=$((n+1)); echo $n > '" + dir + "/n'\n"
                    "  if [ $n -ge 3 ]; then echo \"'" + key + "' size=1280x720 flags=0x8000 visible VROverlayType_Dashboard\";\n"
                    "  else echo \"'" + key + "' size=0x0 flags=0x0 not_visible VROverlayType_Dashboard\"; fi\n"
                    "fi\n", 0755);
    std::string env = "MLXR_VRCMD='" + fake + "' MLXR_SCREEN_SETTLE_MS=0 STEAM_CEF_PORT=1";
    Run r = runTool(env, "screen theater 123 5");
    std::string log;
    readFile(dir + "/log", log);
    CHECK(r.code == 0, "screen theater: docked");
    CHECK(log.find("--dock-overlay theater " + key) != std::string::npos, "screen theater: vrcmd --dock-overlay theater");
    CHECK(log.find("--dock-overlay theater") > log.find("--overlays\n--overlays\n--overlays"), "screen theater: only once showable");
    CHECK(log.find("showdashboard") == std::string::npos && log.find("ShowDashboard") == std::string::npos, "screen theater: no dashboard opened");
    // Never showable in time: nothing moved
    unlink((dir + "/log").c_str());
    writeFileAtomic(dir + "/n", "-100\n");
    r = runTool(env, "screen theater 123 0.5");
    readFile(dir + "/log", log);
    CHECK(r.code == 1 && log.find("--dock-overlay") == std::string::npos, "screen theater: not showable, nothing moved");
    // Back into the dashboard (Steam unreachable: vrcmd hides the dashboard)
    unlink((dir + "/log").c_str());
    writeFileAtomic(dir + "/n", "5\n");
    r = runTool(env, "screen dashboard 123");
    readFile(dir + "/log", log);
    CHECK(r.code == 0 && log.find("--dock-overlay dashboard " + key) != std::string::npos && log.find("--hidedashboard") != std::string::npos,
          "screen dashboard: docked back, dashboard hidden");
    CHECK(runTool(env, "screen theater abc").code == 2 && runTool(env, "screen sideways 123").code == 2, "screen: usage");
}

// cef --resolution: Steam's game resolution for the app, set and read back (the flat window's headset probe)
static void testResolution() {
    CHECK(cef::validResolution("3440x1440") && cef::validResolution("1920x1080") && cef::validResolution("16384x16384"),
          "--resolution: sizes");
    CHECK(!cef::validResolution("") && !cef::validResolution("x1080") && !cef::validResolution("1920x") &&
              !cef::validResolution("1920*1080") && !cef::validResolution("19a0x1080") && !cef::validResolution("100x100") &&
              !cef::validResolution("20000x1080") && !cef::validResolution("1920x1080'") && !cef::validResolution("1920x1080x60"),
          "--resolution: bad sizes refused");
    std::string js = cef::resolutionJs("4242", "3440x1440");
    CHECK(has(js, "SteamClient.Apps.SetAppResolutionOverride(id, \"3440x1440\")") && has(js, "const id = 4242,"),
          "--resolution: the setter with the size as a JSON string");
    CHECK(has(js, "appDetailsStore") && has(js, "strResolutionOverride") && has(js, "/resolution/i"),
          "--resolution: read back from the app details, the Resolution calls listed");
    CHECK(!has(cef::resolutionJs("4242", ""), "SetAppResolutionOverride"), "--resolution without a size only reads");
    bool bad = false;
    try { cef::resolutionJs("42a", "1920x1080"); } catch (const cef::CefError&) { bad = true; }
    CHECK(bad, "--resolution: a bad appid throws");
    FakeCef srv;
    srv.answer = [](const std::string& e) {
        return has(e, "SetAppResolutionOverride") ? std::string("{\"appid\": 4242, \"set\": null, \"override\": \"3440x1440\"}")
                                                  : std::string("{\"appid\": 4242, \"override\": \"1920x1080\"}");
    };
    Run r = runTool("STEAM_CEF_PORT=" + std::to_string(srv.port), "cef --resolution 4242 3440x1440");
    CHECK(r.code == 0 && has(r.out, "\"override\": \"3440x1440\""), "--resolution APPID WxH: set, then read back");
    r = runTool("STEAM_CEF_PORT=" + std::to_string(srv.port), "cef --resolution 4242");
    CHECK(r.code == 0 && has(r.out, "\"override\": \"1920x1080\""), "--resolution APPID: read only");
    CHECK(srv.expressions.size() == 2 && has(srv.expressions[0], "SetAppResolutionOverride") &&
              !has(srv.expressions[1], "SetAppResolutionOverride"), "--resolution: one call each, the read with no set");
    r = runTool("STEAM_CEF_PORT=" + std::to_string(srv.port), "cef --resolution 4242 big");
    CHECK(r.code == cef::kExitUsage && srv.expressions.size() == 2, "--resolution: a bad size is a usage error, nothing sent");
}

// Steam's keyboard against a stand-in SteamVR. in: what the client's end of stdin does
static std::string kbRun(const std::string& route, const std::string& env, int& code, std::string& calls, const std::string& in = "sleep 20") {
    std::string out = g_tmp + "/kb.out", err = g_tmp + "/kb.err";
    std::string cmd = "cd / && env MLXR_OPENVR_LIB='" + g_fakeKb + "' " + env + " '" + g_tool + "' steam-keyboard " + route + " > '" + out
            + "' 2> '" + err + "' < <(" + in + ")";
    int st = system(("bash -c \"" + cmd + "\"").c_str());
    code = WIFEXITED(st) ? WEXITSTATUS(st) : -1;
    std::string got;
    readFile(out, got);
    readFile(err, calls);
    return got;
}

static void testSteamKeyboard() {
    // In front of a head at 1.7 m that looks down the -z axis, turned to it, leaning away
    const float head[3][4] = { { 1, 0, 0, 0.5f }, { 0, 1, 0, 1.7f }, { 0, 0, 1, 0.25f } };
    float m[3][4];
    steamkb::placeFor(head, m);
    CHECK(m[0][3] == 0.5f && std::fabs(m[1][3] - 1.25f) < 1e-5f && std::fabs(m[2][3] + 0.45f) < 1e-5f, "in front and below");
    CHECK(m[0][0] == 1 && m[1][2] > 0.3f && m[2][2] > 0.6f && m[1][1] > 0.6f && m[2][1] < 0, "its face to the head and up");
    // Straight down at the floor, the top of the head to the right
    const float down[3][4] = { { 0, 1, 0, 0 }, { 0, 0, 1, 1.7f }, { 1, 0, 0, 0 } };
    steamkb::placeFor(down, m);
    CHECK(std::fabs(m[0][3] - 0.7f) < 1e-5f && std::fabs(m[2][3]) < 1e-5f, "looking straight down: where the top of the head points");
    for (int i = 0; i < 3; i++) {
        float d = 0, l = 0;
        for (int k = 0; k < 3; k++) {
            d += m[k][i] * m[k][(i + 1) % 3];
            l += m[k][i] * m[k][i];
        }
        CHECK(std::fabs(d) < 1e-5f && std::fabs(l - 1) < 1e-5f, "a rotation");
    }
    // The window route's keys
    CHECK(steamkb::keysymText('a', nullptr) == "a" && steamkb::keysymText(0xE9, nullptr) == "\xC3\xA9", "Latin letters");
    CHECK(steamkb::keysymText(0x0101F600, nullptr) == "\xF0\x9F\x98\x80" && steamkb::keysymText(0x01003042, nullptr) == "\xE3\x81\x82", "an emoji and a hiragana");
    CHECK(steamkb::keysymText(0xFF0D, nullptr) == "\n" && steamkb::keysymText(0xFF08, nullptr) == "\b" && steamkb::keysymText(0xFF51, nullptr) == "\x1b[D"
              && steamkb::keysymText(0xFFE1, nullptr).empty(), "keys, and Shift by itself nothing");

    CHECK(steamkb::keysymKey(0xFFBE) == 0x70 && steamkb::keysymKey(0xFFC9) == 0x7B && steamkb::keysymKey(0xFFE3) == 0xA2
              && steamkb::keysymKey(0xFFEB) == 0x5B && steamkb::keysymKey(0xFF08) == 0x08 && steamkb::keysymKey('a') == 0, "keys that type nothing");
    CHECK(steamkb::stateMods(0) == 0 && steamkb::stateMods(1 | 4) == 3 && steamkb::stateMods(8 | 64) == 12 && steamkb::stateMods(2 | 16) == 0,
          "Shift, Ctrl, Alt and Win of an event, and no locks");
    // X's state: 1 Shift, 2 Caps Lock, 4 Ctrl
    CHECK(steamkb::chordChar('C', 2 | 4) == 'c' && steamkb::chordChar('C', 1 | 2 | 4) == 'C' && steamkb::chordChar('C', 4) == 'C'
              && steamkb::chordChar('c', 2 | 4) == 'c' && steamkb::chordChar('!', 2 | 4) == '!', "Ctrl+C with Caps Lock on");

    // The dashboard Steam brings up with its keyboard
    steamkb::DashWatch w;
    CHECK(!w.close(true, 0), "nothing before a start");
    w.start(false, 10);
    CHECK(!w.close(false, 10.1) && w.close(true, 10.2) && !w.close(true, 10.3) && w.close(true, 10.35), "closed, and again if it stays or comes back");
    w.start(false, 20);
    CHECK(!w.close(true, 24.1) && !w.close(true, 24.2), "opened later: the user's");
    w.start(true, 30);
    CHECK(!w.close(true, 30.5), "open before: the user's");

    // A keyboard hidden on the keyboard itself
    steamkb::AwayWatch a;
    CHECK(!a.away(false, false, 1) && !a.away(false, false, 9), "never up: nothing to tell");
    CHECK(!a.away(true, false, 10) && !a.away(false, false, 11) && !a.away(true, false, 11.3) && !a.away(false, false, 11.4), "away for a moment");
    CHECK(!a.away(false, true, 12.5) && !a.away(false, false, 13) && !a.away(false, false, 13.4) && a.away(false, false, 13.6), "not under the dashboard, then away");
    // The button that opened Steam's
    steamkb::Press p;
    CHECK(!p.look(true, true) && !p.look(true, false) && !p.look(true, true) && !p.look(true, true) && p.look(true, false) && !p.look(true, false),
          "the press that opened it doesn't count, the next one does once it is let go of");
    CHECK(!p.look(true, true) && !p.look(false, false) && !p.look(true, false), "taken from us while it was down");
    CHECK(steamkb::buttonNames("right.y,left.trigger,left.view,") == std::vector<std::string>({ "right.y", "left.view" }) && steamkb::buttonNames("").empty(),
          "the trigger types");
    auto acts = Json::parse(steamkb::buttonActions("b.json")), bind = Json::parse(steamkb::buttonBinding());
    CHECK(acts && bind, "the files are JSON");
    if (acts && bind) {
        const auto& sources = bind->find("bindings")->find("/actions/keyboard")->find("sources")->items();
        const auto& list = acts->find("actions")->items();
        bool same = sources.size() == list.size() && !list.empty();
        for (size_t i = 0; same && i < list.size(); i++)
            same = sources[i].find("inputs")->find("click")->stringOr("output", "") == list[i].stringOr("name", "?");
        CHECK(same && bind->stringOr("app_key", "") == steamkb::kButtonAppKey && bind->stringOr("controller_type", "") == "frame_controller",
              "every action has its button");
    }

    if (g_fakeKb.empty()) return;
    int code = 0;
    std::string calls;
    if (!getEnv("DISPLAY").empty()) {
        std::string bin = g_tmp + "/kbbin";
        mkdir(bin.c_str(), 0755);
        writeFileAtomic(bin + "/steam", "#!/bin/sh\necho \"steam $1\" >&2\n");
        chmod((bin + "/steam").c_str(), 0755);
        FakeCef srv;
        std::string env = "PATH='" + bin + "':/usr/bin:/bin STEAM_CEF_PORT=" + std::to_string(srv.port);
        std::string keys = kbRun("keys", env + " FAKE_KB_DASH=5", code, calls, "sleep 1");
        if (keys.find("fail no X display") == std::string::npos) {
            CHECK(keys.find("open\n") == 0 && keys.find("dash 1\n") != std::string::npos && keys.find("dash 2\n") == std::string::npos, "the dashboard closed, once");
            CHECK(srv.expressions.size() == 1 && srv.expressions[0].find("VROverlay.HideDashboard()") != std::string::npos
                      && calls.find("steam steam://open/keyboard") != std::string::npos, "through Steam");
            keys = kbRun("keys", env, code, calls, "sleep 0.5");
            CHECK(keys.find("dash") == std::string::npos && srv.expressions.size() == 1, "none came up: nothing closed");
            // Hidden on the keyboard itself: closed, and Steam told
            keys = kbRun("keys", env + " FAKE_KB_PANEL=3", code, calls);
            CHECK(code == 0 && keys.find("panel 1\npanel 0\nclosed hidden on the keyboard\n") != std::string::npos
                      && calls.find("steam steam://close/keyboard") != std::string::npos, "hidden by hand");
            keys = kbRun("keys", env + " FAKE_KB_PANEL=0", code, calls, "sleep 1.5");
            CHECK(keys.find("panel 0\n") != std::string::npos && keys.find("closed") == std::string::npos, "never up: left alone");
            // 3 s of looking for the dashboard, then 3 with nothing to look for: it was 200 looks a second
            keys = kbRun("keys", env, code, calls, "sleep 6");
            size_t at = calls.find("looks ");
            int looks = at == std::string::npos ? -1 : std::atoi(calls.c_str() + at + 6);
            CHECK(looks > 0 && looks < 450, "it rests while there is nothing to do");
        }
    }
    std::string got = kbRun("overlay", "FAKE_KB=t61,tc3,ta9,t1b5b44,done", code, calls);
    CHECK(code == 0 && got == "open\nvisible 1\ntext 61\ntext c3\ntext a9\ntext 1b5b44\nvisible 0\nclosed KeyboardDone\n", "the text as it came, then Done");
    CHECK(calls.find("ShowKeyboardForOverlay key=moonlight-xr.keyboard flags=5\n") != std::string::npos, "minimal, with arrows, for our overlay");
    CHECK(calls.find("place ") == std::string::npos && calls.find("HideKeyboard") == std::string::npos
              && calls.find("DestroyOverlay\n") != std::string::npos, "left where Steam's handle moves it, and nothing closed that was closed");
    got = kbRun("overlay", "MLXR_STEAM_KEYBOARD_PLACE=1 FAKE_KB=done", code, calls);
    CHECK(code == 0 && calls.find("place 0.00 1.25 -0.70\n") != std::string::npos, "placed by us when asked to");
    got = kbRun("overlay", "FAKE_KB=t61,closed", code, calls);
    CHECK(code == 0 && got.find("text 61\nvisible 0\nclosed KeyboardClosed\n") != std::string::npos, "closed from Steam's side");
    got = kbRun("overlay", "FAKE_KB=t61", code, calls, "sleep 0.5");
    CHECK(code == 0 && got == "open\nvisible 1\ntext 61\n" && calls.find("HideKeyboard\n") != std::string::npos, "the client lets go: closed");
    // The app's queue is another route's
    got = kbRun("overlay", "FAKE_KB_APP=t7a FAKE_KB=t61,closed", code, calls);
    CHECK(got.find("text 7a") == std::string::npos && got.find("text 61") != std::string::npos, "no text twice");
    got = kbRun("app", "FAKE_KB_APP=t7a,closed", code, calls);
    CHECK(got.find("open\n") == 0 && got.find("text 7a\nvisible 0\nclosed KeyboardClosed\n") != std::string::npos && calls.find("ShowKeyboard flags=5\n") != std::string::npos, "the app route");
    std::string cache = "XDG_CACHE_HOME='" + g_tmp + "/kbcache' ";
    got = kbRun("overlay right.y", cache + "FAKE_KB_BUTTON=dduddu FAKE_KB=t61", code, calls, "sleep 0.5");
    CHECK(code == 0 && got.find("button right.y 1\n") != std::string::npos && got.find("press right.y\n") != std::string::npos
              && got.find("press right.y\n") == got.rfind("press right.y\n") && got.find("text 61\n") != std::string::npos
              && calls.find("action /actions/keyboard/in/right_y\n") != std::string::npos, "its button again");
    got = kbRun("overlay right.y", cache + "FAKE_KB_BUTTON=x FAKE_KB=t61", code, calls, "sleep 0.5");
    CHECK(got.find("button right.y 0\n") != std::string::npos && got.find("press") == std::string::npos && got.find("text 61\n") != std::string::npos, "SteamVR keeps the button");
    got = kbRun("overlay right.y", cache + "FAKE_KB_BUTTON=dud FAKE_KB_KEY=some.game FAKE_KB=t61,closed", code, calls);
    CHECK(code == 0 && got.find("button right.y 0 SteamVR takes this process for some.game (0)\n") != std::string::npos
              && got.find("text 61\n") != std::string::npos && got.find("press") == std::string::npos, "another application's: without it");
    got = kbRun("overlay right.y", cache + "FAKE_KB=t61,closed", code, calls);
    CHECK(code == 0 && got.find("button right.y 0 SteamVR has no ") != std::string::npos && got.find("text 61\n") != std::string::npos, "no IVRInput: without it");
    got = kbRun("overlay", "FAKE_KB_ERR=26", code, calls);
    CHECK(code == 1 && got.find("busy ShowKeyboardForOverlay: ") == 0, "somebody else's keyboard");
    got = kbRun("overlay", "FAKE_KB_ERR=20", code, calls);
    CHECK(code == 1 && got.find("fail ShowKeyboardForOverlay: ") == 0, "refused");
    got = kbRun("overlay", "FAKE_KB_NO_OVERLAY=1", code, calls);
    CHECK(code == 1 && got.find("fail SteamVR has no IVROverlay") == 0, "no interface");
    got = kbRun("overlay", "MLXR_OPENVR_LIB=/nowhere/lib.so", code, calls);
    CHECK(code == 1 && got == "fail no OpenVR library at /nowhere/lib.so\n", "no SteamVR");
    got = kbRun("overlay", "FAKE_KB=closed FAKE_KB_OTHER=60", code, calls);
    CHECK(code == 0 && got.find("other betterframe.keyboard\nclosed KeyboardClosed\n") != std::string::npos, "another keyboard in its place, until it goes");
    got = kbRun("nothing", "A=1", code, calls);
    CHECK(code == 2 && got.empty(), "no such route");
    // The probe: every route, and it ends by itself. No steam to run here
    got = kbRun("probe", "PATH=/nowhere DISPLAY= MLXR_STEAM_KEYBOARD_PROBE_S=0.3 FAKE_KB=t61,tf09f9880 FAKE_KB_APP=t62", code, calls);
    CHECK(code == 0 && got.find("log overlay: the call went through\n") != std::string::npos
              && got.find("log overlay: Steam's keyboard is visible\n") != std::string::npos
              && got.find("log overlay: char event 3: f09f9880 \"\xF0\x9F\x98\x80\" (our overlay's events, token ours, overlay 0x2a)\n") != std::string::npos
              && got.find("log overlay: result: opened, seen visible, ") != std::string::npos, "the overlay route, told");
    CHECK(got.find("log app: result: opened, seen visible, ") != std::string::npos && got.find("log window: the call was refused: ") != std::string::npos
              && got.find("\nlog done\n") != std::string::npos && got.find("text ") == std::string::npos, "the other two, and nothing typed to the PC");
}

int main(int argc, char** argv) {
    if (argc < 4) {
        std::fprintf(stderr, "usage: %s MLXR_FRAME_TOOLS FAKE_OPENVR_LIB BRANDING_DIR [FAKE_OPENVR_INPUT_LIB [FAKE_OPENVR_KB_LIB]]\n", argv[0]);
        return 2;
    }
    g_tool = argv[1];
    g_fakeOpenvr = argv[2];
    g_branding = argv[3];
    if (argc > 4) g_fakeInput = argv[4];
    if (argc > 5) g_fakeKb = argv[5];
    g_tmp = makeTempDir();
    testJson();
    testUtil();
    testWebsocket();
    testJs();
    testVdfAndConf();
    testCefKeepAlive();
    testCefClient();
    testResolution();
    testShow();
    testDockIcon();
    testSeed();
    testVrtiming();
    testSteamController();
    testSteamKeyboard();
    testFrameModelsSmoke();
    testScreen();
    std::printf("%d checks, %d failed\n", g_checks, g_fail);
    std::string rm = "rm -rf '" + g_tmp + "'";
    if (system(rm.c_str()) != 0) {}
    return g_fail ? 1 : 0;
}
