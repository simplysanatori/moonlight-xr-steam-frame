#include "xr_settle.h"

#include <string.h>

// An overlay just made has had no texture yet: SettlePlace's quads for one have no rect
static int textured(const XrCompositionLayerQuad* q) {
    return q->subImage.imageRect.extent.width > 0;
}

static float rectShape(const XrCompositionLayerQuad* q) {
    const XrExtent2Di* e = &q->subImage.imageRect.extent;
    return e->width > 0 && e->height > 0 ? (float)e->height / (float)e->width : 1.0f;
}

float settleMix(const XrCompositionLayerQuad* width, const XrCompositionLayerQuad* texture,
                const XrCompositionLayerQuad* aspect, float* w, float* h) {
    *w = *h = 0.0f;
    if (!textured(texture) || aspect->size.height <= 0.0f || aspect->size.width <= 0.0f) {
        return 0.0f;
    }
    float texel = aspect->size.width / aspect->size.height * rectShape(aspect);
    *w = width->size.width;
    *h = width->size.width * rectShape(texture) / texel;
    return *w > *h ? *w : *h;
}

float settleStray(XrPosef pose, XrSpace space, float w, float h, const XrCompositionLayerQuad* in) {
    if (space != in->space) {
        return 1e6f;
    }
    float worst = 0.0f;
    XrQuaternionf back = quatConj(in->pose.orientation);
    for (int c = 0; c < 4; c++) {
        Vec3 corner = { (c & 1 ? 0.5f : -0.5f) * w, (c & 2 ? 0.5f : -0.5f) * h, 0.0f };
        Vec3 at = quatRotate(pose.orientation, corner);
        at.x += pose.position.x - in->pose.position.x;
        at.y += pose.position.y - in->pose.position.y;
        at.z += pose.position.z - in->pose.position.z;
        at = quatRotate(back, at);
        float x = fabsf(at.x) - in->size.width * 0.5f, y = fabsf(at.y) - in->size.height * 0.5f;
        if (x < 0.0f) x = 0.0f;
        if (y < 0.0f) y = 0.0f;
        float d = sqrtf(x * x + y * y + at.z * at.z);
        if (d > worst) worst = d;
    }
    return worst;
}

// Whether every mix of put with what the place held stays within a quad that
// was asked for or that the place held
static int mixesClear(const SettlePlace* p, const XrCompositionLayerQuad* put, const XrCompositionLayerQuad* ask,
                      float limit) {
    const XrCompositionLayerQuad* from[SETTLE_LATE + 1] = { put, &p->was[0].quad, &p->was[1].quad };
    enum { N = SETTLE_LATE + 1 };
    // Nearly every frame: the same size and shape throughout, so every mix is one of them
    int same = 1;
    for (int o = 1; o < N && same; o++) {
        same = textured(from[o]) && from[o]->size.width == put->size.width
                && from[o]->size.height == put->size.height && rectShape(from[o]) == rectShape(put)
                && put->size.width == ask->size.width;
    }
    if (same) {
        return 1;
    }
    for (int m = 0; m < N * N * N * N; m++) {
        int t = m % N, x = m / N % N, w = m / (N * N) % N, a = m / (N * N * N);
        if (t > 0 && x > 0 && w > 0 && a > 0) {
            continue; // nothing of this frame's in it: no choice here changes it
        }
        float mw, mh;
        if (settleMix(from[w], from[x], from[a], &mw, &mh) <= SETTLE_STRAY_M) {
            continue;
        }
        XrPosef pose = from[t]->pose;
        XrSpace space = from[t]->space;
        int clear = settleStray(pose, space, mw, mh, ask) <= limit;
        // Only what is as new as the oldest value in the mix: the mix may still be drawn once anything
        // older is long gone
        int oldest = t > x ? t : x;
        oldest = w > oldest ? w : oldest;
        oldest = a > oldest ? a : oldest;
        for (int o = 1; o <= oldest && !clear; o++) {
            clear = textured(from[o]) && settleStray(pose, space, mw, mh, from[o]) <= limit;
        }
        if (!clear) {
            return 0;
        }
    }
    return 1;
}

static void makeSmall(XrCompositionLayerQuad* q) {
    if (q->size.width > SETTLE_SMALL_W) {
        q->size.height *= SETTLE_SMALL_W / q->size.width;
        q->size.width = SETTLE_SMALL_W;
    }
}

// The beam part way through a jump of its length, always on its ray and never
// past its end. Longer: the new pose first at the old length, then the length.
// Shorter: the old middle first, with what of the beam fits round it, then as
// for longer. 0 when nothing of it fits.
static int easedBeam(const SettlePlace* p, const XrCompositionLayerQuad* ask, XrCompositionLayerQuad* put) {
    const XrCompositionLayerQuad* last = &p->was[0].quad;
    *put = *ask;
    if (last->size.height < ask->size.height) {
        put->size.height = last->size.height;
        if (put->size.height > SETTLE_STRAY_M && mixesClear(p, put, ask, SETTLE_BEAM_STRAY_M)) {
            return 1;
        }
    }
    Vec3 up = { 0.0f, 1.0f, 0.0f };
    Vec3 along = quatRotate(ask->pose.orientation, up);
    Vec3 mid = { last->pose.position.x - ask->pose.position.x, last->pose.position.y - ask->pose.position.y,
                 last->pose.position.z - ask->pose.position.z };
    float off = vecDot(mid, along);
    float half = ask->size.height * 0.5f - fabsf(off);
    if (half * 2.0f <= SETTLE_STRAY_M) {
        return 0;
    }
    put->pose.position.x = ask->pose.position.x + along.x * off;
    put->pose.position.y = ask->pose.position.y + along.y * off;
    put->pose.position.z = ask->pose.position.z + along.z * off;
    put->size.height = half * 2.0f;
    return mixesClear(p, put, ask, SETTLE_BEAM_STRAY_M);
}

static void remember(SettlePlace* p, const XrCompositionLayerQuad* put, int kind) {
    p->was[1] = p->was[0];
    p->was[0].quad = *put;
    p->was[0].kind = kind;
}

int settleStep(SettlePlace* p, const XrCompositionLayerQuad* ask, int kind, int lastAlive, int easeBeam,
               XrCompositionLayerQuad* put) {
    if (!p->used) {
        // An overlay just made: SteamVR's own defaults, a metre wide with
        // square texels, and no texture
        p->used = 1;
        memset(p->was, 0, sizeof(p->was));
        for (int i = 0; i < SETTLE_LATE; i++) {
            p->was[i].quad.pose.orientation.w = 1.0f;
            p->was[i].quad.size.width = p->was[i].quad.size.height = 1.0f;
            p->was[i].kind = SETTLE_QUAD;
        }
    }
    *put = *ask;
    int did = SETTLE_AS_ASKED;
    int beamStays = kind == SETTLE_BEAM && p->was[0].kind == SETTLE_BEAM && p->was[1].kind == SETTLE_BEAM;
    if (kind == SETTLE_BASE || (beamStays && !easeBeam)
            || mixesClear(p, put, ask, kind == SETTLE_BEAM ? SETTLE_BEAM_STRAY_M : SETTLE_STRAY_M)) {
        remember(p, put, kind);
        return did;
    }
    if (beamStays && easedBeam(p, ask, put)) {
        remember(p, put, kind);
        return SETTLE_EASED;
    }
    *put = *ask;
    makeSmall(put);
    did = SETTLE_SMALL;
    if (lastAlive && textured(&p->was[0].quad) && !mixesClear(p, put, ask, SETTLE_STRAY_M)) {
        *put = p->was[0].quad;
        makeSmall(put);
        kind = p->was[0].kind;
        did = SETTLE_LAST_SMALL;
    }
    remember(p, put, kind);
    return did;
}

void settleNote(SettlePlace* p, const XrCompositionLayerQuad* put, int kind) {
    if (!p->used) {
        memset(p, 0, sizeof(*p));
        p->used = 1;
        remember(p, put, kind);
    }
    remember(p, put, kind);
}

int settleHolds(const SettlePlace* p) {
    return p->used && textured(&p->was[0].quad) && p->was[0].quad.size.width > SETTLE_SMALL_W;
}

void settleRest(SettlePlace* p, int leave, XrCompositionLayerQuad* put) {
    if (leave) {
        p->was[1] = p->was[0]; // hidden: the overlay keeps what it was last given
        return;
    }
    *put = p->was[0].quad;
    makeSmall(put);
    remember(p, put, p->was[0].kind);
}
