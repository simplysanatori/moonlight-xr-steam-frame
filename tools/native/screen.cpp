// Moonlight XR for Frame (lane flatvr-140): see screen.h. GPLv3.
#include "screen.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <regex>
#include <signal.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <thread>
#include <unistd.h>

#include "cef.h"
#include "util.h"

namespace mlxr {
namespace screen {

OverlayState parseOverlayLine(const std::string& line) {
    OverlayState s;
    static const std::regex kSize(R"( size=(\d+)x(\d+) )");
    static const std::regex kFlags(R"( flags=0x([0-9a-fA-F]+))");
    static const std::regex kVisible(R"( (visible|not_visible) VROverlayType)");
    std::smatch m;
    if (std::regex_search(line, m, kSize)) s.picture = std::atoll(m[1].str().c_str()) > 0 && std::atoll(m[2].str().c_str()) > 0;
    if (std::regex_search(line, m, kFlags)) s.inDashboard = (std::strtoull(m[1].str().c_str(), nullptr, 16) & 0x8000) != 0;
    if (std::regex_search(line, m, kVisible)) s.visible = m[1].str() == "visible";
    return s;
}

std::optional<std::string> findOverlayLine(const std::string& listing, const std::string& key) {
    const std::string prefix = "'" + key + "' ";
    size_t at = 0;
    while (at <= listing.size()) {
        size_t end = listing.find('\n', at);
        if (end == std::string::npos) end = listing.size();
        std::string line = listing.substr(at, end - at);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.compare(0, prefix.size(), prefix) == 0) return line;
        at = end + 1;
    }
    return std::nullopt;
}

namespace {

// vrcmd's stdout (10 s at the most; empty on failure), without LD_PRELOAD (Steam's overlay library)
std::string vrcmd(const std::vector<std::string>& args) {
    std::string exe = getEnv("MLXR_VRCMD", "/opt/steamvr/bin/linuxarm64/vrcmd");
    if (!isFile(exe)) {
        std::fprintf(stderr, "no vrcmd (%s)\n", exe.c_str());
        return {};
    }
    int fds[2];
    if (pipe(fds) != 0) return {};
    pid_t pid = fork();
    if (pid < 0) {
        close(fds[0]);
        close(fds[1]);
        return {};
    }
    if (pid == 0) {
        prctl(PR_SET_PDEATHSIG, SIGKILL); // the helper killed (a newer screen asked): vrcmd with it
        dup2(fds[1], 1);
        int null = open("/dev/null", O_WRONLY);
        if (null >= 0) dup2(null, 2);
        close(fds[0]);
        close(fds[1]);
        unsetenv("LD_PRELOAD");
        std::vector<char*> argv{const_cast<char*>(exe.c_str())};
        for (const auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
        argv.push_back(nullptr);
        execv(exe.c_str(), argv.data());
        _exit(127);
    }
    close(fds[1]);
    std::string out;
    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    bool timedOut = false;
    for (;;) {
        long left = (long)std::chrono::duration_cast<std::chrono::milliseconds>(deadline - std::chrono::steady_clock::now()).count();
        if (left <= 0) {
            timedOut = true;
            break;
        }
        pollfd p{fds[0], POLLIN, 0};
        int r = poll(&p, 1, (int)left);
        if (r == 0) {
            timedOut = true;
            break;
        }
        if (r < 0) continue;
        char buf[4096];
        ssize_t n = read(fds[0], buf, sizeof buf);
        if (n <= 0) break;
        out.append(buf, (size_t)n);
    }
    close(fds[0]);
    if (timedOut) {
        kill(pid, SIGKILL);
        out.clear();
    }
    int status = 0;
    waitpid(pid, &status, 0);
    return out;
}

std::optional<std::string> overlayLine(const std::string& key) { return findOverlayLine(vrcmd({"--overlays"}), key); }

std::string describe(const std::optional<std::string>& line) {
    if (!line) return "missing";
    OverlayState s = parseOverlayLine(*line);
    return std::string(s.picture ? "picture" : "no picture") + ", " + (s.inDashboard ? "in the dashboard" : "not in the dashboard")
         + ", " + (s.visible ? "visible" : "not visible");
}

bool showable(const std::optional<std::string>& line) {
    if (!line) return false;
    OverlayState s = parseOverlayLine(*line);
    return s.picture && s.inDashboard;
}

bool digits(const std::string& s) {
    if (s.empty() || s.size() > 10) return false;
    for (char c : s)
        if (c < '0' || c > '9') return false;
    return true;
}

void hideDashboard() {
    try {
        cef::evaluate("SteamClient.OpenVR.VROverlay.HideDashboard()");
    } catch (const std::exception& e) {
        std::fprintf(stderr, "HideDashboard failed: %s\n", e.what());
        vrcmd({"--hidedashboard"});
    }
}

}  // namespace

static int screenTo(const std::string& where, const std::string& appid, double seconds, bool afterVr) {
    const std::string key = "valve.steam.desktopgame." + std::to_string(std::strtoull(appid.c_str(), nullptr, 10));
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds((long long)(seconds * 1000));
    auto line = overlayLine(key);
    if (where != "theater") {
        if (!line) {
            std::printf("dashboard: no overlay %s, nothing moved\n", key.c_str());
            return 1;
        }
        vrcmd({"--dock-overlay", "dashboard", key});
        hideDashboard();
        std::printf("dashboard: docked %s, dashboard hidden\n", key.c_str());
        return 0;
    }
    while (!showable(line)) {
        if (std::chrono::steady_clock::now() >= deadline) {
            std::printf("theater: overlay %s %s, nothing moved\n", key.c_str(), describe(line).c_str());
            return 1;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
        line = overlayLine(key);
    }
    // The dashboard makes the frame a moment after the overlay can show (MLXR_SCREEN_SETTLE_MS: tests)
    std::this_thread::sleep_for(std::chrono::milliseconds(std::atoi(getEnv("MLXR_SCREEN_SETTLE_MS", "750").c_str())));
    vrcmd({"--dock-overlay", "theater", key});
    line = overlayLine(key);
    if (afterVr && !(line && parseOverlayLine(*line).visible)) {
        std::fprintf(stderr, "theater: overlay %s %s after the move, once more\n", key.c_str(), describe(line).c_str());
        vrcmd({"--dock-overlay", "world", key});
        vrcmd({"--dock-overlay", "theater", key});
        line = overlayLine(key);
    }
    std::printf("theater: docked %s (overlay %s)\n", key.c_str(), describe(line).c_str());
    return (!line || parseOverlayLine(*line).visible || !afterVr) ? 0 : 2;
}

int run(const std::vector<std::string>& raw) {
    std::vector<std::string> args;
    bool afterVr = false;
    for (const auto& a : raw) {
        if (a == "--after-vr") afterVr = true;
        else args.push_back(a);
    }
    if ((args.size() == 2 || args.size() == 3) && (args[0] == "theater" || args[0] == "dashboard") && digits(args[1])) {
        return screenTo(args[0], args[1], args.size() == 3 ? std::atof(args[2].c_str()) : 8.0, afterVr);
    }
    std::fputs("usage: mlxr-frame-tools screen theater|dashboard APPID [SECONDS] [--after-vr]\n", stderr);
    return cef::kExitUsage;
}

}  // namespace screen
}  // namespace mlxr
