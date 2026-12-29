// Moonlight XR for Frame: SteamVR frame timing logger. GPLv3. See vrtiming.h.
#include "vrtiming.h"

#include <algorithm>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <signal.h>
#include <sys/prctl.h>
#include <time.h>
#include <unistd.h>
#include <unordered_set>

#include "util.h"

namespace mlxr {
namespace vrtiming {

namespace {

// The OpenVR structs as the compositor fills them (natural alignment, openvr.h)
struct HmdMatrix34 { float m[12]; };
struct HmdVector3 { float v[3]; };
struct TrackedDevicePose { HmdMatrix34 mDeviceToAbsoluteTracking; HmdVector3 vVelocity, vAngularVelocity; int eTrackingResult; bool bPoseIsValid, bDeviceIsConnected; };
struct FrameTiming {
    uint32_t m_nSize, m_nFrameIndex, m_nNumFramePresents, m_nNumMisPresented, m_nNumDroppedFrames, m_nReprojectionFlags;
    double m_flSystemTimeInSeconds;
    float m_flPreSubmitGpuMs, m_flPostSubmitGpuMs, m_flTotalRenderGpuMs, m_flCompositorRenderGpuMs, m_flCompositorRenderCpuMs,
        m_flCompositorIdleCpuMs, m_flClientFrameIntervalMs, m_flPresentCallCpuMs, m_flWaitForPresentCpuMs, m_flSubmitFrameMs,
        m_flWaitGetPosesCalledMs, m_flNewPosesReadyMs, m_flNewFrameReadyMs, m_flCompositorUpdateStartMs, m_flCompositorUpdateEndMs,
        m_flCompositorRenderStartMs;
    TrackedDevicePose m_HmdPose;
    uint32_t m_nNumVSyncsReadyForUse, m_nNumVSyncsToFirstView;
};
struct CumulativeStats {
    uint32_t m_nPid, m_nNumFramePresents, m_nNumDroppedFrames, m_nNumReprojectedFrames, m_nNumFramePresentsOnStartup,
        m_nNumDroppedFramesOnStartup, m_nNumReprojectedFramesOnStartup, m_nNumLoading, m_nNumFramePresentsLoading,
        m_nNumDroppedFramesLoading, m_nNumReprojectedFramesLoading, m_nNumTimedOut, m_nNumFramePresentsTimedOut,
        m_nNumDroppedFramesTimedOut, m_nNumReprojectedFramesTimedOut, m_nNumFrameSubmits;
    double m_flSumCompositorCPUTimeMS, m_flSumCompositorGPUTimeMS, m_flSumTargetFrameTimes, m_flSumApplicationCPUTimeMS,
        m_flSumApplicationGPUTimeMS;
    uint32_t m_nNumFramesWithDepth;
};
static_assert(sizeof(TrackedDevicePose) == 80, "TrackedDevicePose_t layout");
static_assert(sizeof(FrameTiming) == 184, "Compositor_FrameTiming layout");
static_assert(sizeof(CumulativeStats) == 112, "Compositor_CumulativeStats layout");

double now() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec * 1e-9;
}

std::string strftimeNow(const char* fmt) {
    time_t t = time(nullptr);
    struct tm tmv;
    localtime_r(&t, &tmv);
    char b[64];
    strftime(b, sizeof b, fmt, &tmv);
    return b;
}

FILE* g_out = nullptr;
void say(const std::string& s) {
    std::printf("%s\n", s.c_str());
    std::fflush(stdout);
    if (g_out) { std::fprintf(g_out, "%s\n", s.c_str()); std::fflush(g_out); }
}

std::string fmt(const char* f, ...) __attribute__((format(printf, 1, 2)));
std::string fmt(const char* f, ...) {
    char b[1024];
    va_list ap;
    va_start(ap, f);
    vsnprintf(b, sizeof b, f, ap);
    va_end(ap);
    return b;
}

}  // namespace

std::string rowText(const std::string& clock, const std::vector<Sample>& win) {
    size_t k = win.size();
    int reused = 0, cpu = 0, gpu = 0, asy = 0, mot = 0;
    long mis = 0, dropped = 0;
    double comp = 0, vs = 0, ivSum = 0, ivMax = win.empty() ? 0 : win[0].intervalMs, appSum = 0, appMax = 0;
    int appN = 0;
    for (const Sample& w : win) {
        if (w.presents > 1) reused++;
        mis += w.mispresented; dropped += w.dropped;
        if (w.reprojFlags & 1) cpu++;
        if (w.reprojFlags & 2) gpu++;
        if (w.reprojFlags & 4) asy++;
        if (w.reprojFlags & 8) mot++;
        comp += w.compGpuMs; vs += w.vsyncs;
        ivSum += w.intervalMs; ivMax = std::max<double>(ivMax, w.intervalMs);
        if (w.appMs > 0) { appSum += w.appMs; appN++; appMax = std::max<double>(appMax, w.appMs); }
    }
    return fmt("%s %6zu %6d %7ld %7ld %6d %6d %5d %6d  %6.2f   %6.2f/%-7.2f    %5.2f/%-6.2f  %5.2f", clock.c_str(), k, reused, mis, dropped,
               cpu, gpu, asy, mot, comp / k, ivSum / k, ivMax, appN ? appSum / appN : 0.0, appN ? appMax : 0.0, vs / k);
}

int run(const std::vector<std::string>& args) {
    // The launcher script gives its pid: end with it, however it ends (a leftover keeps the app running in Steam)
    int parent = std::atoi(getEnv("MLXR_VRTIMING_PARENT", "0").c_str());
    if (parent > 0) {
        prctl(PR_SET_PDEATHSIG, SIGTERM);
        if (getppid() != parent) return 0;   // it ended before the line above
    }
    double seconds = args.size() > 0 ? std::atof(args[0].c_str()) : 30;
    if (args.size() > 1) g_out = std::fopen(args[1].c_str(), "w");

    std::string libPath = getEnv("MLXR_OPENVR_LIB", "/opt/steamvr/bin/linuxarm64/libopenvr_api.so");
    void* lib = dlopen(libPath.c_str(), RTLD_NOW);
    if (!lib) { std::fprintf(stderr, "%s\n", dlerror()); return 1; }
    typedef uint32_t (*InitFn)(int*, int, const char*);
    typedef void* (*GetIfFn)(const char*, int*);
    typedef void (*ShutFn)();
    InitFn init = (InitFn)dlsym(lib, "VR_InitInternal2");
    GetIfFn getIf = (GetIfFn)dlsym(lib, "VR_GetGenericInterface");
    ShutFn shut = (ShutFn)dlsym(lib, "VR_ShutdownInternal");
    if (!init || !getIf) { std::fprintf(stderr, "%s lacks the OpenVR entry points\n", libPath.c_str()); return 1; }

    int err = 0;
    double tEnd = now() + seconds;
    // SteamVR may come up after the launcher: try again every 5 s until it does
    while (true) {
        err = 0;
        init(&err, 3, nullptr);   // VRApplication_Background
        if (!err) break;
        if (now() + 5 >= tEnd) { say(fmt("VR init failed %d (is SteamVR running?)", err)); return 1; }
        sleep(5);
    }
    void** table = (void**)getIf("FnTable:IVRCompositor_027", &err);
    if (!table) { say(fmt("no IVRCompositor_027 (%d)", err)); return 1; }
    typedef uint32_t (*GetFrameTimingsFn)(FrameTiming*, uint32_t);
    typedef void (*GetCumulativeStatsFn)(CumulativeStats*, uint32_t);
    GetFrameTimingsFn getFrameTimings = (GetFrameTimingsFn)table[9];
    GetCumulativeStatsFn getCumulative = (GetCumulativeStatsFn)table[11];
    auto cumulative = [&]() { CumulativeStats c; std::memset(&c, 0, sizeof c); getCumulative(&c, sizeof c); return c; };

    const uint32_t N = 128;
    static FrameTiming buf[N];
    CumulativeStats c0 = cumulative();
    say(fmt("# scene app pid %u; per second: compositor frames, app frames reused (presents>1), mispresented, dropped, "
            "reprojected cpu/gpu, async on, motion, compositor gpu ms, app interval ms avg/max, poses->frame ready ms avg/max, "
            "vsyncs to photons", c0.m_nPid));
    say("# " + strftimeNow("%Y-%m-%d %H:%M:%S"));
    say("time      frames reused mispres dropped rp_cpu rp_gpu async motion  compGPU  interval(avg/max)  app(avg/max)  vsyncs");
    std::unordered_set<uint32_t> seen;
    uint32_t maxSeen = 0;
    std::vector<Sample> win;
    double tNext = now() + 1.0;
    uint32_t pid = c0.m_nPid;
    long tFrames = 0, tReused = 0, tMis = 0, tDropped = 0, tCpu = 0, tGpu = 0;
    while (now() < tEnd) {
        struct timespec ts{0, 250 * 1000 * 1000};
        nanosleep(&ts, nullptr);
        buf[0].m_nSize = sizeof(FrameTiming);
        uint32_t n = getFrameTimings(buf, N);
        if (n > N) n = N;
        for (uint32_t i = 0; i < n; i++) {
            const FrameTiming& f = buf[i];
            if (!seen.insert(f.m_nFrameIndex).second) continue;
            maxSeen = std::max(maxSeen, f.m_nFrameIndex);
            win.push_back(Sample{f.m_nFrameIndex, f.m_nNumFramePresents, f.m_nNumMisPresented, f.m_nNumDroppedFrames, f.m_nReprojectionFlags,
                                 f.m_flCompositorRenderGpuMs, f.m_flClientFrameIntervalMs, f.m_flNewFrameReadyMs - f.m_flNewPosesReadyMs,
                                 f.m_nNumVSyncsToFirstView});
        }
        if (now() >= tNext && !win.empty()) {
            tNext = nextRow(tNext, now());
            uint32_t nowPid = cumulative().m_nPid;
            if (nowPid != pid) { pid = nowPid; say("# " + strftimeNow("%H:%M:%S") + " scene app now pid " + std::to_string(pid)); }
            say(rowText(strftimeNow("%H:%M:%S"), win));
            for (const Sample& w : win) {
                tFrames++;
                if (w.presents > 1) tReused++;
                tMis += w.mispresented; tDropped += w.dropped;
                if (w.reprojFlags & 1) tCpu++;
                if (w.reprojFlags & 2) tGpu++;
            }
            win.clear();
        }
        if (seen.size() > 100000) {
            for (auto it = seen.begin(); it != seen.end();) it = (*it + 1000 < maxSeen) ? seen.erase(it) : std::next(it);
        }
    }
    CumulativeStats c1 = cumulative();
    say(fmt("# window totals: {'frames': %ld, 'reused': %ld, 'mis': %ld, 'dropped': %ld, 'cpu': %ld, 'gpu': %ld}", tFrames, tReused, tMis, tDropped, tCpu, tGpu));
    bool same = c0.m_nPid == c1.m_nPid;
    auto d = [&](uint32_t a, uint32_t b) { return (long long)a - (same ? (long long)b : 0LL); };
    say(fmt("# SteamVR cumulative for pid %u over the run: presents %lld, dropped %lld, reprojected %lld, app submits %lld, frames with depth %lld",
            c1.m_nPid, d(c1.m_nNumFramePresents, c0.m_nNumFramePresents), d(c1.m_nNumDroppedFrames, c0.m_nNumDroppedFrames),
            d(c1.m_nNumReprojectedFrames, c0.m_nNumReprojectedFrames), d(c1.m_nNumFrameSubmits, c0.m_nNumFrameSubmits),
            d(c1.m_nNumFramesWithDepth, c0.m_nNumFramesWithDepth)));
    if (shut) shut();
    return 0;
}

}  // namespace vrtiming
}  // namespace mlxr
