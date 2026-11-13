// Moonlight XR for Frame: the dock icon. GPLv3. See dockicon.h.
#include "dockicon.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <signal.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "cef.h"
#include "util.h"

extern char** environ;

namespace mlxr {
namespace dockicon {

namespace {

const char* const kId = "moonlight-xr-launcher";   // window class / Qt desktop file name / icon name
const char* const kName = "Moonlight XR for Frame";
const int kSizes[] = {64, 128, 256, 512};
const char* const kManifest = "moonlight-xr.vrmanifest";

std::string dataHome() {
    std::string x = getEnv("XDG_DATA_HOME");
    return x.empty() ? homeDir() + "/.local/share" : x;
}

std::string appconfigPath() { return homeDir() + "/.config/openvr/config/appconfig.json"; }

bool vrserverRunning() {
    if (hasEnv("MLXR_VRSERVER_RUNNING")) return getEnv("MLXR_VRSERVER_RUNNING") == "1";
    for (const std::string& pid : listDir("/proc")) {   // pgrep -x vrserver
        if (pid.find_first_not_of("0123456789") != std::string::npos) continue;
        std::string comm;
        if (readFile("/proc/" + pid + "/comm", comm)) {
            while (!comm.empty() && comm.back() == '\n') comm.pop_back();
            if (comm == "vrserver") return true;
        }
    }
    return false;
}

// vrcmd --appmanifest MANIFEST without LD_LIBRARY_PATH, 30 s at most; true when it exits 0.
bool runVrcmd(const std::string& vrcmd, const std::string& manifest) {
    std::vector<std::string> env;
    for (char** e = environ; e && *e; ++e)
        if (std::strncmp(*e, "LD_LIBRARY_PATH=", 16) != 0) env.push_back(*e);
    std::vector<char*> envp;
    for (auto& s : env) envp.push_back(const_cast<char*>(s.c_str()));
    envp.push_back(nullptr);
    pid_t pid = ::fork();
    if (pid < 0) return false;
    if (pid == 0) {
        if (!freopen("/dev/null", "w", stdout)) _exit(127);
        if (!freopen("/dev/null", "w", stderr)) _exit(127);
        char* argv[] = {const_cast<char*>(vrcmd.c_str()), const_cast<char*>("--appmanifest"), const_cast<char*>(manifest.c_str()), nullptr};
        execve(vrcmd.c_str(), argv, envp.data());
        _exit(127);
    }
    for (int waited = 0; waited < 300; waited++) {   // 30 s in 0.1 s steps
        int st;
        pid_t r = ::waitpid(pid, &st, WNOHANG);
        if (r == pid) return WIFEXITED(st) && WEXITSTATUS(st) == 0;
        if (r < 0) return false;
        struct timespec ts{0, 100 * 1000 * 1000};
        nanosleep(&ts, nullptr);
    }
    ::kill(pid, SIGKILL);
    ::waitpid(pid, nullptr, 0);
    return false;
}

// shortcut_appid of dock_icon.py: both Steam roots, users sorted, the first shortcut whose Exe is DEST's launcher or wrapper
std::optional<unsigned> shortcutAppid(const std::string& dest) {
    std::string home = homeDir();
    for (const std::string& root : {home + "/.local/share/Steam", home + "/.steam/steam"}) {
        std::string ud = root + "/userdata";
        if (!isDir(ud)) continue;
        for (const std::string& u : listDir(ud)) {
            std::string data;
            if (!readFile(ud + "/" + u + "/config/shortcuts.vdf", data)) continue;
            for (const auto& sc : cef::parseShortcutsVdf(data)) {
                std::string exe = sc.exe;
                size_t b = 0, e = exe.size();
                while (b < e && exe[b] == '"') b++;
                while (e > b && exe[e - 1] == '"') e--;
                exe = exe.substr(b, e - b);
                if (exe == dest + "/moonlight-xr-launcher.sh" || exe == dest + "/moonlight-xr.sh") return sc.appid;
            }
        }
    }
    return std::nullopt;
}

bool appconfigEdit(const std::string& add, const std::string& drop) {
    std::string cur;
    readFile(appconfigPath(), cur);
    auto out = appconfigEdited(cur, add, drop);
    if (!out) return false;
    std::string path = appconfigPath();
    makeDirs(path.substr(0, path.find_last_of('/')));
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    std::fwrite(out->data(), 1, out->size(), f);
    std::fclose(f);
    return true;
}

}  // namespace

std::string desktopText(unsigned appid) {
    unsigned long long gameid = ((unsigned long long)appid << 32) | 0x02000000ULL;
    return std::string("[Desktop Entry]\n") +
           "Name=" + kName + "\n"
           "Comment=Moonlight game streaming in the headset, through its Steam shortcut\n"
           "Exec=steam steam://rungameid/" + std::to_string(gameid) + "\n"
           "Icon=" + kId + "\n"
           "StartupWMClass=" + kId + "\n"
           "Terminal=false\n"
           "Type=Application\n"
           "Categories=Game;\n"
           "NoDisplay=true\n";
}

Json manifestObject(const std::string& dest, unsigned appid, const std::string& art, bool launcherExists, bool portraitExists) {
    std::string launcher = launcherExists ? dest + "/moonlight-xr-launcher.sh" : dest + "/moonlight-xr.sh";
    Json app = Json::object();
    app.set("app_key", Json::str("steam.app." + std::to_string(appid)));
    app.set("launch_type", Json::str("binary"));
    app.set("binary_path_linux", Json::str(launcher));
    app.set("binary_path_linux_arm", Json::str(launcher));
    app.set("working_directory", Json::str(dest));
    app.set("image_path", Json::str(joinPath(art, "icon-512.png")));
    app.set("is_internal", Json::boolean(true));
    Json name = Json::object();
    name.set("name", Json::str(kName));
    Json en = Json::object();
    en.set("en_us", std::move(name));
    app.set("strings", std::move(en));
    if (portraitExists) app.set("image_path_capsule", Json::str(joinPath(art, "portrait-600x900.png")));
    Json apps = Json::array();
    apps.push(std::move(app));
    Json top = Json::object();
    top.set("source", Json::str("builtin"));
    top.set("applications", std::move(apps));
    return top;
}

std::optional<std::string> appconfigEdited(const std::string& current, const std::string& add, const std::string& drop) {
    Json cfg = Json::object();
    if (auto p = Json::parse(current)) if (p->isObject()) cfg = std::move(*p);
    Json oldPaths = Json::array();
    if (const Json* mp = cfg.find("manifest_paths")) if (mp->isArray()) oldPaths = *mp;
    Json paths = Json::array();
    for (const Json& p : oldPaths.items())
        if (!(p.isString() && !drop.empty() && p.text() == drop)) paths.push(p);
    if (!add.empty()) {
        bool have = false;
        for (const Json& p : paths.items()) if (p.isString() && p.text() == add) have = true;
        if (!have) paths.push(Json::str(add));
    }
    if (paths.dump() == oldPaths.dump()) return std::nullopt;
    cfg.set("manifest_paths", std::move(paths));
    return cfg.dump(3);
}

static int doInstall(const std::string& dest, std::optional<unsigned> appid, const std::string& art) {
    std::vector<std::string> out;
    if (!appid) appid = shortcutAppid(dest);
    if (!appid) {
        std::printf("dock icon: no Steam shortcut for this install yet; run install.sh again once the shortcut exists\n");
        return 1;
    }
    bool failed = false;
    int n = 0;
    for (int s : kSizes) {
        std::string src = joinPath(art, "icon-" + std::to_string(s) + ".png");
        std::string data;
        if (!readFile(src, data)) continue;
        n += writeIfChanged(dataHome() + "/icons/hicolor/" + std::to_string(s) + "x" + std::to_string(s) + "/apps/" + kId + ".png", data, failed);
    }
    n += writeIfChanged(dataHome() + "/applications/" + kId + ".desktop", desktopText(*appid), failed);
    out.push_back(std::to_string(n) + " icon/desktop file(s) updated (" + kId + ".png in hicolor, " + kId + ".desktop)");
    std::string man = dest + "/" + kManifest;
    bool changed = writeIfChanged(man, manifestObject(dest, *appid, art, pathExists(dest + "/moonlight-xr-launcher.sh"),
                                                      pathExists(joinPath(art, "portrait-600x900.png"))).dump(2) + "\n", failed);
    if (failed) { std::fprintf(stderr, "dock icon: could not write its files\n"); return 1; }
    std::string vrcmd = getEnv("MLXR_VRCMD", "/opt/steamvr/bin/linuxarm64/vrcmd");
    if (pathExists(vrcmd) && vrserverRunning()) {
        bool ok = runVrcmd(vrcmd, man);
        out.push_back(ok ? "SteamVR app manifest registered with the running SteamVR"
                         : "SteamVR app manifest written; vrcmd could not register it (it loads at the next SteamVR start)");
        if (!ok) appconfigEdit(man, "");
    } else {
        bool added = appconfigEdit(man, "");
        out.push_back(std::string("SteamVR app manifest ") + (changed ? "written" : "unchanged") +
                      (added ? "; added to SteamVR's appconfig.json" : "") +
                      " (SteamVR is not running: it is read at the next SteamVR start)");
    }
    std::string line = "dock icon (steam.app." + std::to_string(*appid) + "): ";
    for (size_t i = 0; i < out.size(); i++) line += (i ? "; " : "") + out[i];
    std::printf("%s\n", line.c_str());
    return 0;
}

static int doRemove(const std::string& dest) {
    for (int s : kSizes) std::remove((dataHome() + "/icons/hicolor/" + std::to_string(s) + "x" + std::to_string(s) + "/apps/" + kId + ".png").c_str());
    std::remove((dataHome() + "/applications/" + kId + ".desktop").c_str());
    std::string man = dest + "/" + kManifest;
    if (!vrserverRunning()) appconfigEdit("", man);
    std::remove(man.c_str());
    std::printf("dock icon: files removed (SteamVR forgets the manifest at its next start)\n");
    return 0;
}

int run(const std::vector<std::string>& a) {
    if (a.size() < 2 || (a[0] != "install" && a[0] != "remove")) {
        std::fputs("usage: mlxr-frame-tools dock-icon install DEST [--appid N] [--art DIR]\n"
                   "       mlxr-frame-tools dock-icon remove  DEST [--appid N]\n", stdout);
        return 2;
    }
    std::string dest = stripTrailingSlashes(a[1]);
    std::optional<unsigned> appid;
    std::string art = dest + "/assets/branding";
    for (size_t i = 2; i < a.size();) {
        if (a[i] == "--appid" && i + 1 < a.size()) {
            if (!cef::validAppId(a[i + 1])) { std::printf("bad --appid %s\n", a[i + 1].c_str()); return 2; }
            appid = (unsigned)std::strtoull(a[i + 1].c_str(), nullptr, 10);
            i += 2;
        } else if (a[i] == "--art" && i + 1 < a.size()) { art = a[i + 1]; i += 2; }
        else { std::printf("unknown option %s\n", a[i].c_str()); return 2; }
    }
    return a[0] == "install" ? doInstall(dest, appid, art) : doRemove(dest);
}

}  // namespace dockicon
}  // namespace mlxr
