// A stand-in libopenvr_api.so for the vrtiming test: VR_InitInternal2, VR_GetGenericInterface with the
// IVRCompositor_027 function table (GetFrameTimings at 9, GetCumulativeStats at 11), VR_ShutdownInternal.
// The struct sizes are the compositor's (184 and 112 bytes); a frame is made up from a counter.
#include <cstdint>
#include <cstring>

namespace {
struct FrameTiming { uint32_t m_nSize, m_nFrameIndex, m_nNumFramePresents, m_nNumMisPresented, m_nNumDroppedFrames, m_nReprojectionFlags; double t; float f[16]; unsigned char pose[80]; uint32_t ready, toFirst; };
struct Cumulative { uint32_t pid, presents, dropped, reprojected, rest1[12]; double sums[5]; uint32_t depth; };
static_assert(sizeof(FrameTiming) == 184, "layout");
static_assert(sizeof(Cumulative) == 112, "layout");
uint32_t g_frame = 0;

uint32_t GetFrameTimings(FrameTiming* out, uint32_t n) {
    if (out[0].m_nSize != sizeof(FrameTiming)) return 0;   // the caller must set nSize, as the real one needs
    uint32_t count = n < 8 ? n : 8;
    for (uint32_t i = 0; i < count; i++) {
        std::memset(&out[i], 0, sizeof out[i]);
        out[i].m_nSize = sizeof(FrameTiming);
        out[i].m_nFrameIndex = g_frame - i;
        out[i].m_nNumFramePresents = (g_frame - i) % 4 == 0 ? 2 : 1;
        out[i].m_nNumMisPresented = (g_frame - i) % 7 == 0;
        out[i].m_nReprojectionFlags = (g_frame - i) % 3 ? 0 : 1 | 4;
        out[i].f[3] = 2.5f;     // m_flCompositorRenderGpuMs
        out[i].f[6] = 11.1f;    // m_flClientFrameIntervalMs
        out[i].f[11] = 1.0f;    // m_flNewPosesReadyMs
        out[i].f[12] = 3.0f;    // m_flNewFrameReadyMs
        out[i].ready = 1;
        out[i].toFirst = 2;
    }
    g_frame += 3;
    return count;
}
void GetCumulativeStats(Cumulative* out, uint32_t size) {
    if (size != sizeof(Cumulative)) return;
    std::memset(out, 0, sizeof *out);
    out->pid = 4242;
    out->presents = g_frame;
    out->depth = 1;
}
void* g_table[12] = {nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, (void*)GetFrameTimings, nullptr, (void*)GetCumulativeStats};
}  // namespace

extern "C" {
uint32_t VR_InitInternal2(int* err, int type, const char*) { *err = type == 3 ? 0 : 109; return 1; }
void* VR_GetGenericInterface(const char* name, int* err) {
    if (std::strcmp(name, "FnTable:IVRCompositor_027") != 0) { *err = 105; return nullptr; }
    *err = 0;
    return g_table;
}
void VR_ShutdownInternal() {}
}
