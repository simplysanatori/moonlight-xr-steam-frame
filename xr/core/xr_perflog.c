// See xr_perflog.h. Native (lane wave3-hud). GPLv3.
#include "xr_perflog.h"

#include <stdio.h>
#include <string.h>

static const char* const CODEC_WORDS[] = { "auto", "av1", "hevc", "h264" };

static const char HEADER[] =
    "t_s,width,height,stream_fps,bitrate_kbps,codec,display_hz,stereo,environment,sharpen,supersample,"
    "slow,mbps,latency_ms,host_ms,recv_ms,queue_ms,decode_ms,rtt_ms,loss_pct,video_fps,fec_recovered,"
    "fec_failed,udp_drops,comp_cpu_ms,comp_gpu_ms,comp_dropped,app_cpu_ms,app_gpu_ms"
    // Native (lane heat-guard): new columns go on the end, after every older one
    ",cpu_c,gpu_c"
    // 1.3.4
    ",cpu_slowed,gpu_slowed,gpu_mhz"
    // the load, the frames and the picture's set-up
    ",cpu_pct,cpu_top_pct,cpu_app_pct,gpu_pct,gpu_app_pct,gpu_mem_mb,gpu_mem_app_mb,ram_used_mb,watts"
    ",frame_avg_ms,frame_p95_ms,frame_p99_ms,frame_max_ms,low1_fps,missed,curve,glow,source_3d"
    ",stream_codec,ten_bit,hdr";

static const char* const SOURCE_WORDS[] = { "off", "depth", "sbs", "top-bottom" };

// ",12.3" onto the row's last part, "," for a figure not read
static void cell(char* buf, size_t cap, int have, float v, int decimals) {
    size_t n = strlen(buf);
    if (have && v != SYS_NONE) {
        snprintf(buf + n, cap - n, ",%.*f", decimals, (double)v);
    }
    else {
        snprintf(buf + n, cap - n, ",");
    }
}

size_t mlxr_perf_header(char* buf, size_t cap) {
    int n = snprintf(buf, cap, "%s\n", HEADER);
    return n > 0 && (size_t)n < cap ? (size_t)n : 0;
}

size_t mlxr_perf_row(const MlxrPerfRow* r, char* buf, size_t cap) {
    const MlxrHudFigures* f = &r->fig;
    const MlxrCompositorMetrics* m = &r->comp;
    int codec = r->codec >= 0 && r->codec < 4 ? r->codec : 0;
    // A figure the runtime did not give is an empty cell, not a zero
    char cpu[24] = "", gpu[24] = "", dropped[24] = "", appCpu[24] = "", appGpu[24] = "";
    if (m->valid && m->haveCpu) {
        snprintf(cpu, sizeof(cpu), "%.2f", (double)m->cpuMs);
    }
    if (m->valid && m->haveGpu) {
        snprintf(gpu, sizeof(gpu), "%.2f", (double)m->gpuMs);
    }
    if (m->valid && m->haveDropped) {
        snprintf(dropped, sizeof(dropped), "%u", m->dropped);
    }
    if (m->valid && m->haveApp) {
        snprintf(appCpu, sizeof(appCpu), "%.2f", (double)m->appCpuMs);
        snprintf(appGpu, sizeof(appGpu), "%.2f", (double)m->appGpuMs);
    }
    char cpuC[24] = "", gpuC[24] = "";
    if (r->haveCpuC) {
        snprintf(cpuC, sizeof(cpuC), "%.1f", (double)r->cpuC);
    }
    if (r->haveGpuC) {
        snprintf(gpuC, sizeof(gpuC), "%.1f", (double)r->gpuC);
    }
    char cpuSlow[24] = "", gpuSlow[24] = "", gpuMhz[24] = "";
    if (r->haveCpuSlow) {
        snprintf(cpuSlow, sizeof(cpuSlow), "%d", r->cpuSlow);
    }
    if (r->haveGpuSlow) {
        snprintf(gpuSlow, sizeof(gpuSlow), "%d", r->gpuSlow);
    }
    if (r->haveGpuMhz) {
        snprintf(gpuMhz, sizeof(gpuMhz), "%d", r->gpuMhz);
    }
    char tail[320] = "";
    const SysSample* s = &r->load;
    const FrameFigures* fr = &r->frames;
    int load = r->haveLoad, frames = fr->frames > 0;
    cell(tail, sizeof(tail), load, s->cpuPct, 1);
    cell(tail, sizeof(tail), load, s->cpuTopPct, 1);
    cell(tail, sizeof(tail), load, s->cpuAppPct, 1);
    cell(tail, sizeof(tail), load, s->gpuPct, 1);
    cell(tail, sizeof(tail), load, s->gpuAppPct, 1);
    cell(tail, sizeof(tail), load, s->gpuMemMb, 0);
    cell(tail, sizeof(tail), load, s->gpuMemAppMb, 0);
    cell(tail, sizeof(tail), load, s->ramUsedMb, 0);
    cell(tail, sizeof(tail), load, s->watts, 2);
    cell(tail, sizeof(tail), frames, fr->avgMs, 2);
    cell(tail, sizeof(tail), frames, fr->p95Ms, 2);
    cell(tail, sizeof(tail), frames, fr->p99Ms, 2);
    cell(tail, sizeof(tail), frames, fr->maxMs, 2);
    cell(tail, sizeof(tail), frames, fr->low1Fps, 1);
    cell(tail, sizeof(tail), frames, (float)fr->missed, 0);
    cell(tail, sizeof(tail), r->haveView, (float)r->curve, 0);
    cell(tail, sizeof(tail), r->haveView, (float)r->glow, 0);
    size_t used = strlen(tail);
    snprintf(tail + used, sizeof(tail) - used, ",%s",
             r->haveView && r->source3d >= 0 && r->source3d < 4 ? SOURCE_WORDS[r->source3d] : "");
    static const char* const STREAM_WORDS[] = { "", "h264", "hevc", "av1" };
    used = strlen(tail);
    if (r->streamCodec > 0 && r->streamCodec < 4)
        snprintf(tail + used, sizeof(tail) - used, ",%s,%d,%d", STREAM_WORDS[r->streamCodec], r->tenBit != 0, r->hdr != 0);
    else snprintf(tail + used, sizeof(tail) - used, ",,,");
    int n = snprintf(buf, cap, "%.0f,%d,%d,%d,%d,%s,%.0f,%d,%d,%d,%d,%d,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.0f,%.2f,"
                     "%.1f,%u,%u,%llu,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s%s\n",
                     r->tSec, r->width, r->height, r->streamFps, r->bitrateKbps, CODEC_WORDS[codec], r->displayHz,
                     r->stereo != 0, r->environment, r->sharpen, r->supersample, r->slow != 0, f->mbps,
                     f->latencyMs, f->hostMs, f->recvMs, f->queueMs, f->decodeMs, f->rttMs, f->lossPct, f->fps,
                     f->fecRecovered, f->fecFailed, (unsigned long long)f->udpDrops, cpu, gpu, dropped, appCpu,
                     appGpu, cpuC, gpuC, cpuSlow, gpuSlow, gpuMhz, tail);
    return n > 0 && (size_t)n < cap ? (size_t)n : 0;
}

int mlxr_perf_path(const char* dir, int year, int mon, int day, int hour, int min, int sec,
                   char* out, size_t cap) {
    int n = snprintf(out, cap, "%s/perf-%04d%02d%02d-%02d%02d%02d.csv", dir, year, mon, day, hour, min, sec);
    return n > 0 && (size_t)n < cap;
}
