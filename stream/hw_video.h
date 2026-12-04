// Moonlight XR Native: hardware video path (M2). moonlight-common-c's decode
// units go to the Iris V4L2 decoder; a decode thread receives frames into a
// small queue the XR frame loop takes from (paced or newest, see below). Frames the loop never
// took go straight back to the decoder; frames it took go back through the
// Vulkan importer once the GPU has finished with them. GPLv3.
#pragma once
#include <stdbool.h>
#include <stdint.h>

#include "../video/v4l2_decoder.h"

typedef struct HwVideo HwVideo;

typedef struct HwVideoStats {
    uint64_t submitted, frames, taken, skipped, errors, idrRequests;
    double lastDecodeMs; // submit -> dequeue of the newest frame
    double avgDecodeMs;
    // Native (lane av-latency), from hw_video_take_refresh: refreshes seen,
    // refreshes that showed a new frame, single-refresh holes (a repeat between
    // two new frames: judder), pacer catch-up drops, frames waiting summed
    uint64_t refreshes, shown, holes, catchUpDrops, queuedSum;
    uint64_t corrupt;    // pictures the decoder flagged V4L2_BUF_FLAG_ERROR
    // Native (lane perf): per-stage latency of the frames the loop took, summed
    // (the log takes deltas): decode = AU queued to picture out, wait = picture
    // out to taken by the loop (the pacer queue); frames of a burst skipped
    // for the newest after a stall; AUs in the decoder (queued, picture not
    // out yet) at each submit, summed and the most
    uint64_t staleDrops;
    uint64_t takenTimed;
    uint64_t decodeNsSum, decodeNsMax, waitNsSum, waitNsMax;
    uint64_t inFlightSum, inFlightSamples, inFlightMax;
    // Native (lane perf): the latch: times the loop waited for a picture in
    // the decoder, how many got one, how long in all
    uint64_t latchWaits, latchHits, latchNsSum;
    // Native (lane au-scatter): the largest AU handed to the decoder (bytes,
    // and the parts common-c gave it in), and AUs the session refused because
    // their parts did not add up to the decode unit's length
    uint64_t largestAuBytes, largestAuParts, refusedAus;
} HwVideoStats;

// requestIdr is called (from the decode thread) on decoder errors.
// Native (lane au-scatter): the decoder error paths (receive errors here,
// submit errors through the session's DR_NEED_IDR) share one limit: at most
// one IDR request per MLXR_VIDEO_IDR_MIN_MS (100 ms by default, 0: no limit).
// Each request makes the host send a frame at once, so an unlimited request
// per error fed a storm of frames that all failed again.
// Native (lane wave1-burst): the session passes a requestIdr that holds asks to one per [stream]
// rfi_idr_ms (stream/rfi_watch.h, MlxrIdrCap); DR_NEED_IDR goes through common-c and is not held.
HwVideo* hw_video_open(mlxr_codec codec, uint32_t width, uint32_t height, void (*requestIdr)(void));
// Native (lane hdr10): the same for a stream that may be 10-bit (Main10): the decoder's CAPTURE is then Q10C or
// P010 (v4l2_decoder.h ten_bit). A decoder that fails such a stream turns 10-bit off for the rest of the run.
HwVideo* hw_video_open_ten_bit(mlxr_codec codec, uint32_t width, uint32_t height, bool tenBit, void (*requestIdr)(void));
// Stream receive thread: one access unit in pieces. Returns 0, or -1 when the
// session should answer DR_NEED_IDR (a decoder error and an IDR request is
// due under the limit above).
int hw_video_submit(HwVideo* v, const void* const* parts, const uint32_t* sizes, uint32_t n, int64_t pts);
// Native (lane au-scatter): the session did not submit an AU (its parts did
// not add up to its length). Counted in refusedAus; returns -1 when an IDR
// request is due under the same limit, else 0.
int hw_video_refuse_au(HwVideo* v);
// Native (lane av-latency): ask for an IDR frame when the decoder flags a
// damaged picture (used while reference frame invalidation is advertised).
void hw_video_set_idr_on_corrupt(HwVideo* v, bool on);
// Native (lane decoder-recovery): called once, from the decode thread, when the decoder becomes unusable
// (E_FATAL, or I/O errors that do not clear). Set before frames flow.
void hw_video_set_on_fatal(HwVideo* v, void (*onFatal)(void));
bool hw_video_failed(HwVideo* v);
// Native (lane hdr10): the renderer could not show this decoder's pictures (a 10-bit import that failed): marks it
// failed and calls onFatal once, as a decoder error does, so the session retries the stream (then in 8-bit)
void hw_video_fail(HwVideo* v, const char* why);
// Frame loop: newest decoded frame, if one arrived since the last take
// (older queued ones go back to the decoder, counted as skipped).
bool hw_video_take(HwVideo* v, mlxr_vframe* out);
// Native (lane av-latency): the frame loop, once per display refresh. mode
// (MlxrPaceMode, pacer.h) smooth or low latency: the pacer's pick (oldest
// queued, catch-up drops only when the queue stays long); newest: the newest,
// as hw_video_take. All keep the refresh statistics in HwVideoStats; nowNs
// (CLOCK_MONOTONIC, 0: not timed) times the taken frame's wait in the queue.
bool hw_video_take_refresh(HwVideo* v, int mode, int displayHz, uint64_t nowNs, mlxr_vframe* out);
// Native (lane perf): raise the decode thread's priority (MlxrPrioMode of
// audio/thread_prio.h) when it starts; set before frames flow
void hw_video_set_thread_priority(HwVideo* v, int mode);
// Frame loop: a frame that will not be handed to the GPU after all.
void hw_video_release(HwVideo* v, const mlxr_vframe* f);
mlxr_vdec* hw_video_decoder(HwVideo* v);
// Frame loop: true while a resolution change waits for the renderer to drop
// its imports; call hw_video_format_change_done() after vkimp drain+reset.
bool hw_video_format_change_pending(HwVideo* v);
void hw_video_format_change_done(HwVideo* v);
void hw_video_stats(HwVideo* v, HwVideoStats* s);
// Native (lane perf): start the next window's maxima (decode, wait, AUs in the decoder)
void hw_video_reset_max(HwVideo* v);
// Stops the decode thread but keeps the decoder open: the renderer may still
// hold imports whose frames go back to it. Called when the stream ends.
void hw_video_stop(HwVideo* v);
// Full close: only after the renderer destroyed its imports (xr_app_run returned).
void hw_video_close(HwVideo* v);

// The one stream's hardware decoder, published by the session for the frame
// loop (NULL when software decode is in use).
HwVideo* hw_video_current(void);
void hw_video_set_current(HwVideo* v);
