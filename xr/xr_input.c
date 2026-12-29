// Controllers, hands and gaze: the actions they are read through, the ray
// they aim, and the per frame pass that turns it into hover, grab, panel
// presses and host mouse events.
//
// Moonlight XR Native: ported from the Steam Frame fork of Moonlight XR's
// xr-renderer/xr_input.c (Gilleece, GPLv3; the fork's Frame controller
// bindings kept), logic unchanged. Native changes, each marked "native": the
// JNI entry points are plain C functions (xrUpdateInput and friends) that
// fill the same IN_ slots for the session host to dispatch; the launcher's
// list takes presses where the picture would (updateLauncher).
#include "../input/rumble.h"
#include "xr_pad_bridge.h"
#include "xr_renderer.h"
#include "xr_keyboard.h"
#include "xr_native.h"
#include "xr_host.h"
#include "opentrack.h"
#include "../input/gamepads.h"

// Native (lane ray-glitch): the ray recorder, switched on by MLXR_RAY_DEBUG=1
// in the environment (docs/dev/ray-debug.md). A CSV row per input frame of
// what the runtime gave for the head and both hands and what the frame made of
// it, into <log dir>/reports/ray-<date>-<time>.csv, and a log line, at most
// RAY_LOG_PER_SEC a second, whenever a hand's flags or ray source change, its
// ray goes steep or the pointing source changes. Off, it costs a few stores a
// frame.
#define RAY_LOG_PER_SEC 20
#define RAY_FLUSH_NS 1000000000LL
#define RAY_FILE_MAX_BYTES (96L * 1024L * 1024L)

static void rayDebugStart(XrCtx* ctx) {
    const char* env = getenv("MLXR_RAY_DEBUG");
    ctx->rayDebug = env != NULL && env[0] != '\0' && strcmp(env, "0") != 0;
    ctx->raySaidHand = -2;
    if (!ctx->rayDebug || ctx->rayFile != NULL) {
        return;
    }
    const char* dir = getenv("MLXR_LOG_DIR");
    const char* home = getenv("HOME");
    char base[400];
    if (dir != NULL && dir[0] != '\0') {
        snprintf(base, sizeof(base), "%s/reports", dir);
    }
    else {
        snprintf(base, sizeof(base), "%s/Games/MoonlightXRNative/reports",
                 home != NULL ? home : ".");
    }
    mkdir(base, 0755);
    time_t now = time(NULL);
    struct tm local;
    localtime_r(&now, &local);
    char stamp[32];
    strftime(stamp, sizeof(stamp), "%Y%m%d-%H%M%S", &local);
    char path[480];
    snprintf(path, sizeof(path), "%s/ray-%s.csv", base, stamp);
    ctx->rayFile = fopen(path, "w");
    if (ctx->rayFile == NULL) {
        LOGW("ray debug: on, but %s cannot be written, so the log lines only", path);
        return;
    }
    char header[1024];
    if (rayLogHeader(header, sizeof(header)) > 0) {
        fprintf(ctx->rayFile, "%s\n", header);
    }
    ctx->rayBytes = 0;
    ctx->rayFlushNs = 0;
    LOGI("ray debug: on, a row a frame into %s", path);
}

static void rayDebugFlush(XrCtx* ctx, const char* why) {
    if (ctx->rayFile == NULL) {
        return;
    }
    fflush(ctx->rayFile);
    if (why != NULL) {
        LOGI("ray debug: %s at t_ns %lld, the CSV is %.1f MB so far", why,
             (long long)ctx->rayRow.t, ctx->rayBytes / 1048576.0);
    }
}

static void rayDebugStop(XrCtx* ctx) {
    if (ctx->rayFile == NULL) {
        return;
    }
    rayDebugFlush(ctx, "input closing");
    fclose(ctx->rayFile);
    ctx->rayFile = NULL;
}

// A pinch is how these headsets click. The runtime's own pinch is used
// wherever it gives one, and where it does not the joints always are there,
// so it is measured instead: thumb tip to index tip, see xr_pinch.h.

static void initJointTracking(XrCtx* ctx) {
    if (!ctx->handTracking) {
        return;
    }
    if (XR_FAILED(xrGetInstanceProcAddr(ctx->instance, "xrCreateHandTrackerEXT",
                                        (PFN_xrVoidFunction*)&ctx->pfnCreateHandTracker))
            || XR_FAILED(xrGetInstanceProcAddr(ctx->instance, "xrDestroyHandTrackerEXT",
                                               (PFN_xrVoidFunction*)&ctx->pfnDestroyHandTracker))
            || XR_FAILED(xrGetInstanceProcAddr(ctx->instance, "xrLocateHandJointsEXT",
                                               (PFN_xrVoidFunction*)&ctx->pfnLocateHandJoints))
            || ctx->pfnCreateHandTracker == NULL || ctx->pfnLocateHandJoints == NULL) {
        LOGW("hand joint entry points missing");
        ctx->jointTracking = 0;
        return;
    }

    for (int h = 0; h < HAND_COUNT; h++) {
        XrHandTrackerCreateInfoEXT info = { XR_TYPE_HAND_TRACKER_CREATE_INFO_EXT };
        info.hand = h == HAND_LEFT ? XR_HAND_LEFT_EXT : XR_HAND_RIGHT_EXT;
        info.handJointSet = XR_HAND_JOINT_SET_DEFAULT_EXT;
        if (!checkXr(ctx->pfnCreateHandTracker(ctx->session, &info, &ctx->handTrackers[h]),
                     "create hand tracker")) {
            ctx->handTrackers[h] = XR_NULL_HANDLE;
            return;
        }
    }
    ctx->jointTracking = 1;
    ctx->handAim = ctx->handAimOffered;
    LOGI("reading hand joints for pinch%s",
         ctx->handAim ? ", with the runtime's pinch flags beside them" : "");
}

// Which kind of thing is driving each hand. Hands are never still enough for
// the movement gate to mean anything, so they wake the pointer a different way
// and need to be told apart from controllers.
void refreshInputSource(XrCtx* ctx) {
    if (ctx->session == XR_NULL_HANDLE || !ctx->inputReady) {
        return;
    }
    for (int h = 0; h < HAND_COUNT; h++) {
        XrInteractionProfileState state = { XR_TYPE_INTERACTION_PROFILE_STATE };
        if (XR_FAILED(xrGetCurrentInteractionProfile(ctx->session, ctx->handPaths[h], &state))) {
            continue;
        }
        XrPath profile = state.interactionProfile;
        if (profile != ctx->activeProfile[h]) {
            // Which profile the runtime settled on is the one thing the
            // bindings on two paths cannot say, so it is named in the log
            char name[XR_MAX_PATH_LENGTH] = "none";
            uint32_t len = 0;
            if (profile != XR_NULL_PATH
                    && XR_FAILED(xrPathToString(ctx->instance, profile, sizeof(name), &len, name))) {
                snprintf(name, sizeof(name), "unreadable");
            }
            ctx->activeProfile[h] = profile;
            LOGI("hand %d active interaction profile: %s", h, name);
        }
        int kind = profileKind(profile != XR_NULL_PATH,
                               profile == ctx->handProfile || profile == ctx->msftHandProfile);
        // Native (lane steam-controller): the Steam Controller has the hand; what the runtime has there is
        // kept for when it lets go
        if (ctx->steam.hand[h].on) {
            ScRuntimeHand has = { kind, ctx->handClickOk && kind == PROFILE_HANDS,
                                  kind == PROFILE_HANDS && profile == ctx->handProfile,
                                  kind == PROFILE_HANDS && profile == ctx->msftHandProfile, 0 };
            for (int i = 0; i < FRAME_PROFILE_COUNT; i++) {
                has.frame |= ctx->frameBound && profile != XR_NULL_PATH && profile == ctx->frameProfile[i];
            }
            xrSteamKeepsHand(ctx, h, &has);
            continue;
        }
        // Without a pinch bound there is nothing to wake the pointer with, so
        // those hands stay on the movement gate rather than becoming unusable
        ctx->usingHands[h] = ctx->handClickOk && kind == PROFILE_HANDS;
        ctx->onExtHands[h] = kind == PROFILE_HANDS && profile == ctx->handProfile;
        ctx->onMsftHands[h] = kind == PROFILE_HANDS && profile == ctx->msftHandProfile;
        int frame = 0;
        for (int i = 0; i < FRAME_PROFILE_COUNT; i++) {
            frame |= ctx->frameBound && profile != XR_NULL_PATH && profile == ctx->frameProfile[i];
        }
        if (frame != ctx->onFrame[h]) {
            ctx->onFrame[h] = frame;
            LOGI("hand %d %s the Steam Frame controller profile", h, frame ? "on" : "off");
        }
        if (kind != ctx->profileKind[h]) {
            ctx->profileKind[h] = kind;
            // The rest clock belongs to whatever was on that hand, so a
            // controller's last movement must not go on counting for a hand
            controllerClockReset(&ctx->aimClock[h]);
            LOGI("hand %d profile: %s", h, kind == PROFILE_CONTROLLER ? "controller"
                                           : (kind == PROFILE_HANDS ? "hands" : "none"));
        }
    }
}

static XrPath toPath(XrCtx* ctx, const char* str) {
    XrPath path = XR_NULL_PATH;
    xrStringToPath(ctx->instance, str, &path);
    return path;
}

static XrAction makeAction(XrCtx* ctx, XrActionType type, const char* name, const char* label) {
    XrActionCreateInfo info = { XR_TYPE_ACTION_CREATE_INFO };
    info.actionType = type;
    strncpy(info.actionName, name, XR_MAX_ACTION_NAME_SIZE - 1);
    strncpy(info.localizedActionName, label, XR_MAX_LOCALIZED_ACTION_NAME_SIZE - 1);
    info.countSubactionPaths = HAND_COUNT;
    info.subactionPaths = ctx->handPaths;

    XrAction action = XR_NULL_HANDLE;
    if (!checkXr(xrCreateAction(ctx->actionSet, &info, &action), name)) {
        return XR_NULL_HANDLE;
    }
    return action;
}

// How much of a controller profile is offered: aim and trigger, which every
// profile has, then everything the pointer uses, then that and the left menu
// button gamepad mode reads
#define BIND_REDUCED 0
#define BIND_FULL 1
#define BIND_MENU 2

// One unsupported path rejects a whole profile, so the full set is offered
// first and a runtime that does not recognise this controller falls back to
// aim and trigger, which every profile has. The vibration goes first of all,
// then the menu button, so a runtime that refused either would cost gamepad
// mode its rumble, or its Start and switch, rather than the pointer anything.
static void suggestBindings(XrCtx* ctx, const char* profile, int level, int haptic) {
    XrActionSuggestedBinding b[24];
    uint32_t n = 0;
    int full = level >= BIND_FULL;
    int menu = 0;
    static const char* hands[HAND_COUNT] = { "/user/hand/left", "/user/hand/right" };
    // x and y on the left controller, a and b on the right
    static const char* rightClick[HAND_COUNT] = { "input/x/click", "input/a/click" };
    static const char* middleClick[HAND_COUNT] = { "input/y/click", "input/b/click" };
    int simple = strstr(profile, "/khr/") != NULL;

    for (int h = 0; h < HAND_COUNT; h++) {
        char path[XR_MAX_PATH_LENGTH];

        snprintf(path, sizeof(path), "%s/input/aim/pose", hands[h]);
        b[n].action = ctx->aimAction;
        b[n++].binding = toPath(ctx, path);

        snprintf(path, sizeof(path), "%s/%s", hands[h],
                 simple ? "input/select/click" : "input/trigger/value");
        b[n].action = ctx->triggerAction;
        b[n++].binding = toPath(ctx, path);

        // Where the controller model is drawn. Every controller profile has
        // a grip, but it is left out of the fallback all the same, so a
        // runtime that refused it would still point.
        if (full && ctx->gripAction != XR_NULL_HANDLE) {
            snprintf(path, sizeof(path), "%s/input/grip/pose", hands[h]);
            b[n].action = ctx->gripAction;
            b[n++].binding = toPath(ctx, path);
        }

        // Every controller profile has an output for it
        if (haptic && ctx->hapticAction != XR_NULL_HANDLE) {
            snprintf(path, sizeof(path), "%s/output/haptic", hands[h]);
            b[n].action = ctx->hapticAction;
            b[n++].binding = toPath(ctx, path);
        }

        if (!full || simple) {
            continue;
        }

        snprintf(path, sizeof(path), "%s/%s", hands[h], rightClick[h]);
        b[n].action = ctx->rightClickAction;
        b[n++].binding = toPath(ctx, path);

        snprintf(path, sizeof(path), "%s/%s", hands[h], middleClick[h]);
        b[n].action = ctx->middleClickAction;
        b[n++].binding = toPath(ctx, path);

        snprintf(path, sizeof(path), "%s/input/thumbstick", hands[h]);
        b[n].action = ctx->scrollAction;
        b[n++].binding = toPath(ctx, path);

        snprintf(path, sizeof(path), "%s/input/thumbstick/click", hands[h]);
        b[n].action = ctx->toggleAction;
        b[n++].binding = toPath(ctx, path);

        snprintf(path, sizeof(path), "%s/input/squeeze/value", hands[h]);
        b[n].action = ctx->grabAction;
        b[n++].binding = toPath(ctx, path);

        // Only the left: the right controller's is the system's
        if (level >= BIND_MENU && h == HAND_LEFT && ctx->menuAction != XR_NULL_HANDLE) {
            snprintf(path, sizeof(path), "%s/input/menu/click", hands[h]);
            b[n].action = ctx->menuAction;
            b[n++].binding = toPath(ctx, path);
            menu = 1;
        }
    }

    // native (lane a11y-2): assist_click_path's button, on the first rung only
    if (haptic && level >= BIND_FULL) {
        n = xrAssistClickBind(ctx, profile, b, n, 24);
    }
    XrInteractionProfileSuggestedBinding suggest = { XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING };
    suggest.interactionProfile = toPath(ctx, profile);
    suggest.countSuggestedBindings = n;
    suggest.suggestedBindings = b;

    int vibration = haptic && ctx->hapticAction != XR_NULL_HANDLE;
    XrResult res = xrSuggestInteractionProfileBindings(ctx->instance, &suggest);
    if (XR_SUCCEEDED(res)) {
        LOGI("bindings accepted for %s (%s%s)", profile,
             menu ? "full, with the menu button" : (full ? "full" : "reduced"),
             vibration ? ", with the vibration" : "");
        ctx->menuBound |= menu;
        ctx->hapticBound |= vibration;
    }
    else if (vibration) {
        LOGW("bindings with the vibration rejected for %s (%d), trying without it", profile, res);
        suggestBindings(ctx, profile, level, 0);
    }
    else if (menu) {
        LOGW("full bindings with the menu button rejected for %s (%d), trying without it",
             profile, res);
        suggestBindings(ctx, profile, BIND_FULL, 0);
    }
    else if (full) {
        LOGW("full bindings rejected for %s (%d), trying aim and trigger only", profile, res);
        suggestBindings(ctx, profile, BIND_REDUCED, 0);
    }
    else {
        LOGW("bindings rejected for %s (%d)", profile, res);
    }
}

// The Steam Frame's controllers, bound as what they are rather than as Touch
// controllers SteamVR would otherwise translate them into. The right one has
// A, B, X, Y and a menu button the app gets, the left one a d-pad and a view
// button, and both a bumper beside the grip. The pointer keeps its clicks on
// A and B, and on the left on the d-pad's down and right, which SteamVR pairs
// with A and B. squeeze is OpenXR's usual name for the grip; the alternative
// is tried if a runtime wants that instead.
//
// Native (lane wave2-lightgun-gyro): touch adds the right thumbstick's touch sensor for the gyro
// ratchet. It is only on the first rung, so a runtime that will not take it together with the rest
// costs the ratchet (stick_touch then reads as always) and nothing the pointer or the pad uses.
static int suggestFrameBindings(XrCtx* ctx, int which, const char* squeeze, int haptic, int touch) {
    XrActionSuggestedBinding b[40];
    uint32_t n = 0;
    static const char* hands[HAND_COUNT] = { "/user/hand/left", "/user/hand/right" };
#define BIND(act, h, sub) do { \
        if ((act) != XR_NULL_HANDLE) { \
            char path_[XR_MAX_PATH_LENGTH]; \
            snprintf(path_, sizeof(path_), "%s/%s", hands[h], sub); \
            b[n].action = (act); \
            b[n++].binding = toPath(ctx, path_); \
        } \
    } while (0)
    for (int h = 0; h < HAND_COUNT; h++) {
        BIND(ctx->aimAction, h, "input/aim/pose");
        BIND(ctx->gripAction, h, "input/grip/pose");
        BIND(ctx->triggerAction, h, "input/trigger/value");
        BIND(ctx->grabAction, h, squeeze);
        BIND(ctx->scrollAction, h, "input/thumbstick");
        BIND(ctx->toggleAction, h, "input/thumbstick/click");
        BIND(ctx->padBumperAction, h, "input/bumper/click");
        if (haptic) {
            BIND(ctx->hapticAction, h, "output/haptic");
        }
    }
    BIND(ctx->rightClickAction, HAND_LEFT, "input/dpad_down/click");
    BIND(ctx->middleClickAction, HAND_LEFT, "input/dpad_right/click");
    BIND(ctx->padUpAction, HAND_LEFT, "input/dpad_up/click");
    BIND(ctx->padLeftAction, HAND_LEFT, "input/dpad_left/click");
    BIND(ctx->menuAction, HAND_LEFT, "input/view/click");
    BIND(ctx->rightClickAction, HAND_RIGHT, "input/a/click");
    BIND(ctx->middleClickAction, HAND_RIGHT, "input/b/click");
    BIND(ctx->padXAction, HAND_RIGHT, "input/x/click");
    BIND(ctx->padYAction, HAND_RIGHT, "input/y/click");
    BIND(ctx->padStartAction, HAND_RIGHT, "input/menu/click");
    int withTouch = touch && ctx->stickTouchAction != XR_NULL_HANDLE;
    if (withTouch) {
        BIND(ctx->stickTouchAction, HAND_RIGHT, "input/thumbstick/touch");
    }
#undef BIND
    // native (lane a11y-2): assist_click_path's button, on the first rung only, so a runtime that
    // refuses it costs the next rung nothing
    if (haptic && touch) {
        n = xrAssistClickBind(ctx, FRAME_PROFILE_PATHS[which], b, n, 40);
    }

    XrInteractionProfileSuggestedBinding suggest = { XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING };
    suggest.interactionProfile = ctx->frameProfile[which];
    suggest.countSuggestedBindings = n;
    suggest.suggestedBindings = b;
    XrResult res = xrSuggestInteractionProfileBindings(ctx->instance, &suggest);
    if (XR_SUCCEEDED(res)) {
        LOGI("bindings accepted for the Steam Frame controllers on %s (%u, grip on %s%s%s)",
             FRAME_PROFILE_PATHS[which], n, squeeze, haptic ? ", with the vibration" : "",
             withTouch ? ", with the right stick's touch" : "");
        ctx->frameBound = 1;
        ctx->menuBound = 1;
        ctx->hapticBound |= haptic;
        ctx->stickTouchBound |= withTouch;
        return 1;
    }
    // A runtime that does not know a path says so with PATH_UNSUPPORTED, the
    // same as for an input it does not have, so both are tried down the list
    LOGW("Steam Frame bindings rejected on %s (%d) with the grip on %s%s%s",
         FRAME_PROFILE_PATHS[which], res, squeeze, haptic ? " and the vibration" : "",
         withTouch ? " and the right stick's touch" : "");
    return 0;
}

// Hands have actions of their own, since some runtimes cannot serve one action
// from both a controller profile and a hand profile: bind the hands to the
// controllers' actions and a held controller reads as nothing. Each hand is
// read through the set its current profile calls for, so everything
// downstream still treats them identically: same ray, same handles, same
// picker.
static XrResult trySuggestHands(XrCtx* ctx, const char* profile, const char* aim,
                                const char* click, const char* grasp) {
    XrActionSuggestedBinding b[6];
    uint32_t n = 0;
    static const char* hands[HAND_COUNT] = { "/user/hand/left", "/user/hand/right" };

    // An action that was never made refuses the set like a wrong path would
    if (ctx->handAimAction == XR_NULL_HANDLE
            || (click != NULL && ctx->handPinchAction == XR_NULL_HANDLE)
            || (grasp != NULL && ctx->handGraspAction == XR_NULL_HANDLE)) {
        return XR_ERROR_HANDLE_INVALID;
    }

    for (int h = 0; h < HAND_COUNT; h++) {
        char path[XR_MAX_PATH_LENGTH];

        snprintf(path, sizeof(path), "%s/%s", hands[h], aim);
        b[n].action = ctx->handAimAction;
        b[n++].binding = toPath(ctx, path);

        if (click != NULL) {
            snprintf(path, sizeof(path), "%s/%s", hands[h], click);
            b[n].action = ctx->handPinchAction;
            b[n++].binding = toPath(ctx, path);
        }

        if (grasp != NULL) {
            snprintf(path, sizeof(path), "%s/%s", hands[h], grasp);
            b[n].action = ctx->handGraspAction;
            b[n++].binding = toPath(ctx, path);
        }
    }

    XrInteractionProfileSuggestedBinding suggest = { XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING };
    suggest.interactionProfile = toPath(ctx, profile);
    suggest.countSuggestedBindings = n;
    suggest.suggestedBindings = b;

    return xrSuggestInteractionProfileBindings(ctx->instance, &suggest);
}

// Runtimes that offer the hand profile do not all implement every input in it,
// and one unsupported path throws out the whole suggestion. So the inputs are
// offered up in falling order of usefulness until a set is accepted. Returns
// whether a pinch ended up bound, since without one the hands cannot wake the
// pointer and are better left to the movement gate.
static int suggestHandBindings(XrCtx* ctx, const char* profile, const char* aim,
                               const char* const* clicks, int clickCount,
                               const char* grasp) {
    XrResult res = XR_SUCCESS;
    for (int c = 0; c < clickCount; c++) {
        if (grasp != NULL) {
            res = trySuggestHands(ctx, profile, aim, clicks[c], grasp);
            if (XR_SUCCEEDED(res)) {
                LOGEV("hand bindings accepted for %s (%s and grasp)", profile, clicks[c]);
                return 1;
            }
        }
        res = trySuggestHands(ctx, profile, aim, clicks[c], NULL);
        if (XR_SUCCEEDED(res)) {
            LOGEV("hand bindings accepted for %s (%s)", profile, clicks[c]);
            return 1;
        }
    }
    res = trySuggestHands(ctx, profile, aim, NULL, NULL);
    if (XR_SUCCEEDED(res)) {
        LOGW("only the aim pose bound for %s, so hands cannot click", profile);
        return 0;
    }
    LOGW("hand bindings rejected for %s, even the aim pose alone (%d)", profile, res);
    return 0;
}

int initXrInput(XrCtx* ctx) {
    XrActionSetCreateInfo setInfo = { XR_TYPE_ACTION_SET_CREATE_INFO };
    strncpy(setInfo.actionSetName, "moonlight", XR_MAX_ACTION_SET_NAME_SIZE - 1);
    strncpy(setInfo.localizedActionSetName, "Moonlight", XR_MAX_LOCALIZED_ACTION_SET_NAME_SIZE - 1);
    if (!checkXr(xrCreateActionSet(ctx->instance, &setInfo, &ctx->actionSet), "create action set")) {
        return 0;
    }

    ctx->handPaths[HAND_LEFT] = toPath(ctx, "/user/hand/left");
    ctx->handPaths[HAND_RIGHT] = toPath(ctx, "/user/hand/right");

    ctx->aimAction = makeAction(ctx, XR_ACTION_TYPE_POSE_INPUT, "aim", "Pointer");
    ctx->triggerAction = makeAction(ctx, XR_ACTION_TYPE_FLOAT_INPUT, "trigger", "Left click");
    ctx->rightClickAction = makeAction(ctx, XR_ACTION_TYPE_BOOLEAN_INPUT, "rightclick", "Right click");
    ctx->middleClickAction = makeAction(ctx, XR_ACTION_TYPE_BOOLEAN_INPUT, "middleclick", "Middle click");
    ctx->scrollAction = makeAction(ctx, XR_ACTION_TYPE_VECTOR2F_INPUT, "scroll", "Scroll");
    ctx->grabAction = makeAction(ctx, XR_ACTION_TYPE_FLOAT_INPUT, "grab", "Move the screen");
    ctx->toggleAction = makeAction(ctx, XR_ACTION_TYPE_BOOLEAN_INPUT, "pointertoggle", "Pointer on or off");
    // The hands' own, see trySuggestHands
    ctx->handAimAction = makeAction(ctx, XR_ACTION_TYPE_POSE_INPUT, "handaim", "Hand pointer");
    ctx->handPinchAction = makeAction(ctx, XR_ACTION_TYPE_FLOAT_INPUT, "handpinch", "Pinch to click");
    ctx->handGraspAction = makeAction(ctx, XR_ACTION_TYPE_FLOAT_INPUT, "handgrasp",
                                      "Grasp to move the screen");
    // Only for drawing the controller model, which the hands never bind
    ctx->gripAction = makeAction(ctx, XR_ACTION_TYPE_POSE_INPUT, "grip", "Controller");
    ctx->menuAction = makeAction(ctx, XR_ACTION_TYPE_BOOLEAN_INPUT, "menu",
                                 "Start, or with the grip the gamepad switch");
    // Only the host's rumble in gamepad mode drives it
    ctx->hapticAction = makeAction(ctx, XR_ACTION_TYPE_VIBRATION_OUTPUT, "rumble",
                                   "Rumble from the game");

    if (ctx->aimAction == XR_NULL_HANDLE || ctx->triggerAction == XR_NULL_HANDLE) {
        return 0;
    }

    xrAssistClickCreate(ctx);   // native (lane a11y-2): assist_click_path's action, before any bindings
    if (ctx->frameInteraction) {
        ctx->padXAction = makeAction(ctx, XR_ACTION_TYPE_BOOLEAN_INPUT, "padx", "Gamepad X");
        ctx->padYAction = makeAction(ctx, XR_ACTION_TYPE_BOOLEAN_INPUT, "pady", "Gamepad Y");
        ctx->padUpAction = makeAction(ctx, XR_ACTION_TYPE_BOOLEAN_INPUT, "padup", "Gamepad d-pad up");
        ctx->padLeftAction = makeAction(ctx, XR_ACTION_TYPE_BOOLEAN_INPUT, "padleft",
                                        "Gamepad d-pad left");
        ctx->padBumperAction = makeAction(ctx, XR_ACTION_TYPE_BOOLEAN_INPUT, "padbumper",
                                          "Gamepad bumper");
        ctx->padStartAction = makeAction(ctx, XR_ACTION_TYPE_BOOLEAN_INPUT, "padstart", "Gamepad Start");
        // Native (lane wave2-lightgun-gyro, PLAN 2.9): the gyro ratchet's thumb on the right stick
        ctx->stickTouchAction = makeAction(ctx, XR_ACTION_TYPE_BOOLEAN_INPUT, "sticktouch",
                                           "Gamepad gyro (thumb on the right stick)");
        // Each name the profile has gone by gets the whole set, tried down the
        // same list of fallbacks. A path the runtime takes none of is dropped.
        for (int i = 0; i < FRAME_PROFILE_COUNT; i++) {
            ctx->frameProfile[i] = toPath(ctx, FRAME_PROFILE_PATHS[i]);
            if (!suggestFrameBindings(ctx, i, "input/squeeze/value", 1, 1)
                    && !suggestFrameBindings(ctx, i, "input/squeeze/value", 1, 0)
                    && !suggestFrameBindings(ctx, i, "input/grip/value", 1, 0)
                    && !suggestFrameBindings(ctx, i, "input/squeeze/value", 0, 0)
                    && !suggestFrameBindings(ctx, i, "input/grip/value", 0, 0)) {
                LOGI("Steam Frame profile %s not accepted by this runtime", FRAME_PROFILE_PATHS[i]);
                ctx->frameProfile[i] = XR_NULL_PATH;
            }
            else {
                LOGI("Steam Frame profile %s accepted", FRAME_PROFILE_PATHS[i]);
            }
        }
    }

    // The simple controller has no thumbstick or face buttons for the
    // pointer or the pad, so it is offered aim, trigger, grip and the
    // vibration alone
    suggestBindings(ctx, "/interaction_profiles/khr/simple_controller", BIND_FULL, 1);
    suggestBindings(ctx, "/interaction_profiles/oculus/touch_controller", BIND_MENU, 1);
    if (ctx->picoInteraction) {
        // The one extension covers both. Without its own suggestion a Pico Neo 3
        // drops to the simple controller and loses the stick and buttons.
        suggestBindings(ctx, "/interaction_profiles/bytedance/pico4_controller", BIND_MENU, 1);
        suggestBindings(ctx, "/interaction_profiles/bytedance/pico_neo3_controller", BIND_MENU, 1);
    }

    // Hands. aim_activate is the spec's own name for pointing at something out
    // of reach and pinching to act on it, which is exactly what the ray does.
    // Gaze is its own top level path rather than a hand, so it needs an action
    // of its own. There is no click on it: whatever the runtime reports as a
    // trigger, usually a pinch, does the clicking.
    if (ctx->eyeGaze) {
        XrActionCreateInfo info = { XR_TYPE_ACTION_CREATE_INFO };
        info.actionType = XR_ACTION_TYPE_POSE_INPUT;
        strncpy(info.actionName, "gaze", XR_MAX_ACTION_NAME_SIZE - 1);
        strncpy(info.localizedActionName, "Gaze pointer",
                XR_MAX_LOCALIZED_ACTION_NAME_SIZE - 1);
        if (checkXr(xrCreateAction(ctx->actionSet, &info, &ctx->gazeAction), "gaze action")) {
            XrActionSuggestedBinding b;
            b.action = ctx->gazeAction;
            b.binding = toPath(ctx, "/user/eyes_ext/input/gaze_ext/pose");

            XrInteractionProfileSuggestedBinding suggest = {
                XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING
            };
            suggest.interactionProfile = toPath(ctx,
                    "/interaction_profiles/ext/eye_gaze_interaction");
            suggest.countSuggestedBindings = 1;
            suggest.suggestedBindings = &b;
            if (XR_FAILED(xrSuggestInteractionProfileBindings(ctx->instance, &suggest))) {
                LOGW("gaze bindings rejected");
                ctx->gazeAction = XR_NULL_HANDLE;
                ctx->eyeGaze = 0;
            }
            else {
                ctx->gazeBound = 1;   // native (lane a11y-tab): for the Accessibility tab's eye line
            }
        }
        else {
            ctx->gazeAction = XR_NULL_HANDLE;
            ctx->eyeGaze = 0;
        }
    }

    // native (lane a11y-2): assist_click_path's button on a profile the app does not suggest itself
    xrAssistClickSuggestAlone(ctx);

    // The EXT profile only where the Microsoft one is not offered. The Quest
    // offers both and its pinch was tuned on the Microsoft one, which a
    // runtime is free to drop for the EXT one once both are suggested. The
    // Pico 4 Ultra offers only the EXT one.
    if (ctx->handInteraction && !ctx->msftHandInteraction) {
        // The plain pinch first, the one proven on the Pico 4 Ultra, then
        // aim_activate, the spec's own name for the far pointer pinch.
        // Runtimes vary in which they implement. The aim pose is the one
        // input here without the _ext, and one wrong path refuses the lot.
        static const char* const clicks[] = {
            "input/pinch_ext/value", "input/aim_activate_ext/value"
        };
        const char* profile = "/interaction_profiles/ext/hand_interaction_ext";
        ctx->extHandClick = suggestHandBindings(ctx, profile, "input/aim/pose",
                                                clicks, 2, "input/grasp_ext/value");
        ctx->handClickOk |= ctx->extHandClick;
        ctx->handProfile = toPath(ctx, profile);
        LOGEV("hands on the EXT hand interaction profile, the Microsoft one not offered");
    }
    else if (ctx->handInteraction) {
        LOGEV("hands on the Microsoft hand interaction profile, the EXT one offered too "
              "and left unsuggested");
    }
    else if (ctx->msftHandInteraction) {
        LOGEV("hands on the Microsoft hand interaction profile, the only one offered");
    }
    else if (ctx->handsEnabled) {
        LOGEV("no hand interaction profile offered, hands pinch off the joints if at all");
    }
    // Older runtimes that predate the EXT profile. Same idea, fewer inputs.
    if (ctx->msftHandInteraction) {
        static const char* const clicks[] = { "input/select/value" };
        const char* profile = "/interaction_profiles/microsoft/hand_interaction";
        ctx->msftHandClick = suggestHandBindings(ctx, profile, "input/aim/pose",
                                                 clicks, 1, "input/squeeze/value");
        ctx->handClickOk |= ctx->msftHandClick;
        ctx->msftHandProfile = toPath(ctx, profile);
    }

    XrSessionActionSetsAttachInfo attach = { XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO };
    attach.countActionSets = 1;
    attach.actionSets = &ctx->actionSet;
    if (!checkXr(xrAttachSessionActionSets(ctx->session, &attach), "attach action sets")) {
        return 0;
    }

    for (int h = 0; h < HAND_COUNT; h++) {
        XrActionSpaceCreateInfo spaceInfo = { XR_TYPE_ACTION_SPACE_CREATE_INFO };
        spaceInfo.action = ctx->aimAction;
        spaceInfo.subactionPath = ctx->handPaths[h];
        spaceInfo.poseInActionSpace.orientation.w = 1.0f;
        if (!checkXr(xrCreateActionSpace(ctx->session, &spaceInfo, &ctx->aimSpaces[h]),
                     "create aim space")) {
            return 0;
        }
    }

    // A hand aim that will not make a space only loses the hand profile's ray,
    // and the joints' stands in
    for (int h = 0; h < HAND_COUNT && ctx->handAimAction != XR_NULL_HANDLE; h++) {
        XrActionSpaceCreateInfo spaceInfo = { XR_TYPE_ACTION_SPACE_CREATE_INFO };
        spaceInfo.action = ctx->handAimAction;
        spaceInfo.subactionPath = ctx->handPaths[h];
        spaceInfo.poseInActionSpace.orientation.w = 1.0f;
        if (!checkXr(xrCreateActionSpace(ctx->session, &spaceInfo, &ctx->handAimSpaces[h]),
                     "create hand aim space")) {
            ctx->handAimSpaces[h] = XR_NULL_HANDLE;
        }
    }

    // A grip that will not make a space only loses its model
    for (int h = 0; h < HAND_COUNT && ctx->gripAction != XR_NULL_HANDLE; h++) {
        XrActionSpaceCreateInfo spaceInfo = { XR_TYPE_ACTION_SPACE_CREATE_INFO };
        spaceInfo.action = ctx->gripAction;
        spaceInfo.subactionPath = ctx->handPaths[h];
        spaceInfo.poseInActionSpace.orientation.w = 1.0f;
        if (!checkXr(xrCreateActionSpace(ctx->session, &spaceInfo, &ctx->gripSpaces[h]),
                     "create grip space")) {
            ctx->gripSpaces[h] = XR_NULL_HANDLE;
        }
    }

    if (ctx->gazeAction != XR_NULL_HANDLE) {
        XrActionSpaceCreateInfo spaceInfo = { XR_TYPE_ACTION_SPACE_CREATE_INFO };
        spaceInfo.action = ctx->gazeAction;
        spaceInfo.subactionPath = XR_NULL_PATH;
        spaceInfo.poseInActionSpace.orientation.w = 1.0f;
        if (!checkXr(xrCreateActionSpace(ctx->session, &spaceInfo, &ctx->aimSpaces[SRC_GAZE]),
                     "create gaze space")) {
            ctx->aimSpaces[SRC_GAZE] = XR_NULL_HANDLE;
        }
    }

    ctx->inputReady = 1;
    ctx->pointerOn = 1;
    initJointTracking(ctx);
    refreshInputSource(ctx);
    padRumbleReset(&ctx->rumble);
    LOGI("controller input ready (pico bindings %s, hand pinch %s, menu button %s, "
         "vibration %s)",
         ctx->picoInteraction ? "offered" : "not offered by this runtime",
         ctx->handClickOk ? "bound" : (ctx->jointTracking ? "from joints" : "unavailable"),
         ctx->menuBound ? "bound" : "not bound, so gamepad mode has no Start or switch",
         ctx->hapticBound ? "bound" : "not bound, so gamepad mode has no rumble");
    LOGEV("hand lock: three pinches on one hand, the third within %ld ms of the first, the "
          "third held back from the host", TRIPLE_PINCH_WINDOW_NS / 1000000L);
    // Native (lane double-click): the click switches as this run has them
    LOGI("pointer clicks: MLXR_DOUBLE_CLICK_PX=%.0f MLXR_DOUBLE_CLICK_DEG=%.1f "
         "MLXR_DOUBLE_CLICK_MS=%lld MLXR_PRESS_STABILISE=%d MLXR_CLICK_HOLD_PX=%.0f",
         ctx->pressCfg.doublePx, ctx->doubleClickDeg,
         (long long)(ctx->pressCfg.doubleNs / 1000000LL),
         ctx->pressCfg.stabilise, ctx->clickHoldPx);
    rayDebugStart(ctx);
    return 1;
}

// Native (lane steam-controller): the hand the Steam Controller stands in for (xr_steam.h), NULL when
// it is the runtime's
static const ScHand* steamHand(const XrCtx* ctx, int hand) {
    return hand >= 0 && hand < HAND_COUNT && ctx->steam.hand[hand].on ? &ctx->steam.hand[hand] : NULL;
}

static int steamBool(const XrCtx* ctx, const ScHand* s, XrAction action) {
    return action == ctx->rightClickAction ? s->a : action == ctx->middleClickAction ? s->b
            : action == ctx->toggleAction ? s->stickClick : 0;
}

static float actionFloat(XrCtx* ctx, XrAction action, int hand) {
    if (action == XR_NULL_HANDLE) {
        return 0.0f;
    }
    const ScHand* steam = steamHand(ctx, hand);
    if (steam != NULL) {
        return action == ctx->triggerAction ? steam->trigger : action == ctx->grabAction ? steam->grip : 0.0f;
    }
    if (ctx->readFloat != NULL) {
        return ctx->readFloat(ctx, action, hand);
    }
    XrActionStateGetInfo get = { XR_TYPE_ACTION_STATE_GET_INFO };
    get.action = action;
    get.subactionPath = hand < 0 ? XR_NULL_PATH : ctx->handPaths[hand];

    XrActionStateFloat state = { XR_TYPE_ACTION_STATE_FLOAT };
    if (XR_FAILED(xrGetActionStateFloat(ctx->session, &get, &state)) || !state.isActive) {
        return 0.0f;
    }
    return state.currentState;
}

static int actionBool(XrCtx* ctx, XrAction action, int hand) {
    if (action == XR_NULL_HANDLE) {
        return 0;
    }
    const ScHand* steam = steamHand(ctx, hand);
    if (steam != NULL) {
        return steamBool(ctx, steam, action);
    }
    if (hand < 0 && (ctx->steam.hand[HAND_LEFT].on || ctx->steam.hand[HAND_RIGHT].on)) {
        // Either hand: each on its own, so what the runtime has on the Steam Controller's hand stays out
        return actionBool(ctx, action, HAND_LEFT) || actionBool(ctx, action, HAND_RIGHT);
    }
    if (ctx->readBool != NULL) {
        return ctx->readBool(ctx, action, hand);
    }
    XrActionStateGetInfo get = { XR_TYPE_ACTION_STATE_GET_INFO };
    get.action = action;
    get.subactionPath = hand < 0 ? XR_NULL_PATH : ctx->handPaths[hand];

    XrActionStateBoolean state = { XR_TYPE_ACTION_STATE_BOOLEAN };
    if (XR_FAILED(xrGetActionStateBoolean(ctx->session, &get, &state)) || !state.isActive) {
        return 0;
    }
    return state.currentState != 0;
}

static XrVector2f actionVec2(XrCtx* ctx, XrAction action, int hand) {
    XrVector2f zero = { 0.0f, 0.0f };
    if (action == XR_NULL_HANDLE) {
        return zero;
    }
    const ScHand* steam = steamHand(ctx, hand);
    if (steam != NULL) {
        return action == ctx->scrollAction ? steam->stick : zero;
    }
    if (ctx->readVec2 != NULL) {
        return ctx->readVec2(ctx, action, hand);
    }
    XrActionStateGetInfo get = { XR_TYPE_ACTION_STATE_GET_INFO };
    get.action = action;
    get.subactionPath = hand < 0 ? XR_NULL_PATH : ctx->handPaths[hand];

    XrActionStateVector2f state = { XR_TYPE_ACTION_STATE_VECTOR2F };
    if (XR_FAILED(xrGetActionStateVector2f(ctx->session, &get, &state)) || !state.isActive) {
        return zero;
    }
    return state.currentState;
}

// Whether the runtime is actually driving a pose action on this hand. A
// controller that is off, asleep or gone leaves it inactive.
static int actionPoseActive(XrCtx* ctx, XrAction action, int hand) {
    if (action == XR_NULL_HANDLE) {
        return 0;
    }
    if (steamHand(ctx, hand) != NULL) {
        return 1;
    }
    if (ctx->poseActive != NULL) {
        return ctx->poseActive(ctx, action, hand) != 0;
    }
    XrActionStateGetInfo get = { XR_TYPE_ACTION_STATE_GET_INFO };
    get.action = action;
    get.subactionPath = ctx->handPaths[hand];

    XrActionStatePose state = { XR_TYPE_ACTION_STATE_POSE };
    return XR_SUCCEEDED(xrGetActionStatePose(ctx->session, &get, &state)) && state.isActive;
}

// Native (lane ray-glitch): a space located for the pointer, through the seam
// a replay test feeds recorded poses in by
static XrResult locateSpace(XrCtx* ctx, XrSpace space, XrSpace base, XrTime time,
                            XrSpaceLocation* out) {
    for (int h = 0; h < HAND_COUNT; h++) {
        const ScHand* steam = steamHand(ctx, h);
        if (steam != NULL && space == ctx->aimSpaces[h] && base == ctx->localSpace) {
            out->locationFlags = XR_SPACE_LOCATION_ORIENTATION_VALID_BIT | XR_SPACE_LOCATION_POSITION_VALID_BIT
                    | XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT | XR_SPACE_LOCATION_POSITION_TRACKED_BIT;
            out->pose = steam->aim;
            return XR_SUCCESS;
        }
    }
    if (ctx->locateSpace != NULL) {
        return ctx->locateSpace(ctx, space, base, time, out);
    }
    return xrLocateSpace(space, base, time, out);
}

static int stickPushed(XrVector2f stick) {
    return fabsf(stick.x) > SCROLL_DEADZONE || fabsf(stick.y) > SCROLL_DEADZONE;
}

// Native (lane wave2-lightgun-gyro, PLAN 2.3): the pointer sleep setting as the pointer sees it. The
// lightgun policy holds it off without touching the setting, which the cog still shows and saves.
static int sleepOn(const XrCtx* ctx) {
    return lightgunSleepOn(&ctx->lightgun, ctx->pointerSleepOn);
}

// The policy from the settings and the model that is drawn, once per input frame (the model can be
// changed from the cog at any time). Turning it on or off drops what the press fix and the click hold
// were holding, so nothing from the other way of pointing is left over.
static void refreshLightgun(XrCtx* ctx) {
    LightgunPolicy now;
    lightgunPolicy(ctx->lightgunSetting, controllerModelKind(ctx->modelOn, ctx->modelKind),
                   ctx->lightgunReloadSetting, ctx->lightgunRecoilSetting, &now);
    if (now.active != ctx->lightgun.active) {
        clickHoldReset(&ctx->clickHold);
        pressFixReset(&ctx->pressFix);
        lightgunReloadReset(&ctx->lightgunReload);
        LOGEV("lightgun pointer %s (lightgun %s, controller model %s)%s",
              now.active ? "on: pointer sleep, the double-click wait and press stabilising are off, "
                           "the trigger grabs the bars alone, the grip the handles"
                         : "off",
              ctx->lightgunSetting == LIGHTGUN_ON ? "on" : ctx->lightgunSetting == LIGHTGUN_OFF ? "off" : "auto",
              controllerModelKindName(controllerModelKind(ctx->modelOn, ctx->modelKind)),
              now.active && now.reload ? ", off-picture trigger is a right click" : "");
    }
    ctx->lightgun = now;
}

// Whether a hand is read through the hands' own actions rather than the
// controllers', see trySuggestHands. A hand with nothing on it reads the
// controllers', as it always did.
static int onHandActions(XrCtx* ctx, int h) {
    return h < HAND_COUNT && ctx->profileKind[h] == PROFILE_HANDS;
}

// A controller's trigger, grip, stick click and stick as the pointer reads
// them: as they are, unless the gamepad shortcut chosen is a chord and is
// holding one back or replaying it as a tap. A stick reads centred while its
// click is held back, so pressing it in for the chord cannot scroll. A hand
// gives its pinch and grasp in place of the trigger and grip.
static float seenTrigger(XrCtx* ctx, int h) {
    XrAction action = onHandActions(ctx, h) ? ctx->handPinchAction : ctx->triggerAction;
    return padChordSeen(&ctx->padChord, h == HAND_LEFT ? PAD_PART_LT : PAD_PART_RT,
                        actionFloat(ctx, action, h));
}

static float seenGrip(XrCtx* ctx, int h) {
    XrAction action = onHandActions(ctx, h) ? ctx->handGraspAction : ctx->grabAction;
    return padChordSeen(&ctx->padChord, h == HAND_LEFT ? PAD_PART_LG : PAD_PART_RG,
                        actionFloat(ctx, action, h));
}

static int seenStickClick(XrCtx* ctx, int h) {
    int raw = actionBool(ctx, ctx->toggleAction, h);
    return padChordSeen(&ctx->padChord, h == HAND_LEFT ? PAD_PART_LS : PAD_PART_RS,
                        raw ? 1.0f : 0.0f) > 0.5f;
}

static XrVector2f seenStick(XrCtx* ctx, int h) {
    XrVector2f stick = actionVec2(ctx, ctx->scrollAction, h);
    if (ctx->padChord.held & (h == HAND_LEFT ? PAD_PART_LS : PAD_PART_RS)) {
        stick.x = 0.0f;
        stick.y = 0.0f;
    }
    return stick;
}

// Whether the chord has a stick click of either hand, held back or replayed
static int chordHasStickClick(XrCtx* ctx) {
    return ((ctx->padChord.held | ctx->padChord.replay) & (PAD_PART_LS | PAD_PART_RS)) != 0;
}

// A pointer ray from the joints, for runtimes that track hands but never offer
// a pointer pose. Cast from a shoulder rather than from the hand itself: a ray
// along the finger swings wildly with small movements of the wrist, while one
// through the hand from the shoulder is what the arm is actually aiming and is
// steady enough to hold on a target.
static void buildHandRay(XrCtx* ctx, int hand, const XrPosef* head,
                         const XrHandJointLocationEXT* joints) {
    const XrHandJointLocationEXT* knuckle = &joints[XR_HAND_JOINT_INDEX_PROXIMAL_EXT];
    if (!(knuckle->locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT)) {
        ctx->handRayValid[hand] = 0;
        return;
    }

    Vec3 offset = { hand == HAND_RIGHT ? 0.17f : -0.17f, -0.20f, 0.05f };
    Vec3 shoulder = quatRotate(head->orientation, offset);
    shoulder.x += head->position.x;
    shoulder.y += head->position.y;
    shoulder.z += head->position.z;

    Vec3 origin = { knuckle->pose.position.x, knuckle->pose.position.y,
                    knuckle->pose.position.z };
    Vec3 dir = vecSub(origin, shoulder);
    float len = sqrtf(dir.x * dir.x + dir.y * dir.y + dir.z * dir.z);
    if (len < 0.05f) {
        ctx->handRayValid[hand] = 0;
        return;
    }
    dir = vecNorm(dir);

    // A pose points down its own -Z, so the basis is built around that
    Vec3 worldUp = { 0.0f, 1.0f, 0.0f };
    Vec3 rayZ = { -dir.x, -dir.y, -dir.z };
    Vec3 rayX = vecCross(worldUp, rayZ);
    float side = sqrtf(rayX.x * rayX.x + rayX.y * rayX.y + rayX.z * rayX.z);
    if (side < 0.01f) {
        Vec3 fallback = { 1.0f, 0.0f, 0.0f };
        rayX = vecCross(fallback, rayZ);
    }
    rayX = vecNorm(rayX);
    Vec3 rayY = vecCross(rayZ, rayX);

    ctx->handRay[hand].orientation = quatFromBasis(rayX, rayY, rayZ);
    ctx->handRay[hand].position = knuckle->pose.position;
    ctx->handRayValid[hand] = 1;
}

// How a pose located in the local space is moved into the frame the screen is
// in. Head locked, the screen hangs in the head's frame. Every locate is still
// made against the local space, as it is with the screen in the room, and the
// pose is moved into the head's frame here by undoing the head's own pose,
// rather than asking the runtime for poses relative to the view space: the two
// paths then make exactly the same runtime calls. The pointer went missing
// head locked on the Pico 4 Ultra (#20), and locates relative to the view
// space were the only calls that path made differently. With the head not
// located nothing can be moved into its frame.
typedef struct {
    int toHead;
    int ok;
    XrPosef head;
} FrameXform;

static int intoFrame(const FrameXform* x, XrPosef* p) {
    if (!x->toHead) {
        return 1;
    }
    if (!x->ok) {
        return 0;
    }
    *p = poseInFrame(x->head, *p);
    return 1;
}

// One hand's joints: the ray built out of them, the gap between the thumb and
// index tips and where the pinch is, and the runtime's pinch flag where it
// gives one beside them
static void readJoints(XrCtx* ctx, int hand, const FrameXform* xform, const XrPosef* head,
                       int headValid) {
    ctx->tipsValid[hand] = 0;
    ctx->aimPinch[hand] = 0;
    if (!ctx->jointTracking || ctx->handTrackers[hand] == XR_NULL_HANDLE) {
        ctx->pinchPointValid[hand] = 0;
        ctx->handRayValid[hand] = 0;
        return;
    }

    XrHandJointLocationEXT joints[XR_HAND_JOINT_COUNT_EXT];
    XrHandJointLocationsEXT locations = { XR_TYPE_HAND_JOINT_LOCATIONS_EXT };
    locations.jointCount = XR_HAND_JOINT_COUNT_EXT;
    locations.jointLocations = joints;
    XrHandTrackingAimStateFB aim = { XR_TYPE_HAND_TRACKING_AIM_STATE_FB };
    if (ctx->handAim) {
        locations.next = &aim;
    }

    XrHandJointsLocateInfoEXT locate = { XR_TYPE_HAND_JOINTS_LOCATE_INFO_EXT };
    locate.baseSpace = ctx->localSpace;
    locate.time = ctx->predictedDisplayTime;
    int located = XR_SUCCEEDED(ctx->pfnLocateHandJoints(ctx->handTrackers[hand], &locate,
                                                         &locations))
            && locations.isActive;
    if (located && ctx->handAim) {
        ctx->aimPinch[hand] = (aim.status & XR_HAND_TRACKING_AIM_VALID_BIT_FB)
                && (aim.status & XR_HAND_TRACKING_AIM_INDEX_PINCHING_BIT_FB);
    }
    // Native (lane ray-glitch): the knuckle the joint ray is cast through, as
    // the runtime gave it, for the recorder
    if (located) {
        const XrHandJointLocationEXT* knuckle = &joints[XR_HAND_JOINT_INDEX_PROXIMAL_EXT];
        ctx->rayRow.hand[hand].joints
                = (knuckle->locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT) != 0;
        ctx->rayRow.hand[hand].knuckle = knuckle->pose.position;
    }
    // Into the screen's frame, all of them, so the ray and the pinch point
    // come out where the aim poses are
    for (int j = 0; located && j < XR_HAND_JOINT_COUNT_EXT; j++) {
        located = intoFrame(xform, &joints[j].pose);
    }
    if (!located) {
        ctx->pinchPointValid[hand] = 0;
        ctx->handRayValid[hand] = 0;
        return;
    }

    if (headValid) {
        buildHandRay(ctx, hand, head, joints);
    }
    else {
        // No shoulder to cast from, and last frame's ray is stale
        ctx->handRayValid[hand] = 0;
    }

    const XrHandJointLocationEXT* thumb = &joints[XR_HAND_JOINT_THUMB_TIP_EXT];
    const XrHandJointLocationEXT* index = &joints[XR_HAND_JOINT_INDEX_TIP_EXT];
    if (!(thumb->locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT)
            || !(index->locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT)) {
        ctx->pinchPointValid[hand] = 0;
        return;
    }

    float dx = thumb->pose.position.x - index->pose.position.x;
    float dy = thumb->pose.position.y - index->pose.position.y;
    float dz = thumb->pose.position.z - index->pose.position.z;
    ctx->tipGap[hand] = sqrtf(dx * dx + dy * dy + dz * dz);
    ctx->tipsValid[hand] = 1;

    // Where the pinch happened, which is what a drag follows
    ctx->pinchPoint[hand].x = (thumb->pose.position.x + index->pose.position.x) * 0.5f;
    ctx->pinchPoint[hand].y = (thumb->pose.position.y + index->pose.position.y) * 0.5f;
    ctx->pinchPoint[hand].z = (thumb->pose.position.z + index->pose.position.z) * 0.5f;
    ctx->pinchPointValid[hand] = 1;
}

// The sliders place the screen, the grab moves it from there. Moving either
// slider is taken as the user asking for the placement back. Says whether it
// reseeded, since a room holding the screen has to know the placement waiting
// behind it has changed.
// Native (owner's request): a keyboard the move bar has moved goes back to
// hanging under the screen when the screen's placement is reset, and a
// keyboard that is up is put there at once. The room's hold calls it too, as
// the screen goes to a room's wall or comes back from one (applyRoomPlacement).
void resetKeyboardPlacement(XrCtx* ctx) {
    if (ctx->statsMoved) {
        // Native (owner's request): and the stats window to the picture's corner
        ctx->statsMoved = 0;
        LOGI("stats window back in the picture's corner");
    }
    if (ctx->keysMoved) {
        // Native (lane pckeys-160): and the PC Keys sheet left open, beside the picture
        ctx->keysMoved = 0;
        LOGI("PC Keys sheet back beside the picture");
    }
    if (!ctx->kbMoved) {
        return;
    }
    ctx->kbMoved = 0;
    if (ctx->kbOpen) {
        kbPlace(ctx);
    }
    LOGI("keyboard back under the screen");
}

int updatePlacement(XrCtx* ctx, float distance, float quadWidth, float curvature) {
    if (ctx->split.live) {
        return 0;   // native (lane screens-160): the split's screens stand where they are
    }
    int sliderMoved = ctx->sliderSeen
            && (fabsf(distance - ctx->lastDistance) > 1e-4f
                || fabsf(quadWidth - ctx->lastQuadWidth) > 1e-4f);
    int reseeded = !ctx->placementValid || sliderMoved;

    if (reseeded) {
        memset(&ctx->screenPose, 0, sizeof(ctx->screenPose));
        ctx->screenPose.orientation.w = 1.0f;
        ctx->screenPose.position.z = -distance;
        // Native (lane aspect-ratio): quadWidth is a size, a 16:9 picture's width; another shape keeps its height
        ctx->screenWidth = xrScreenWidthFor(ctx, SCREEN_SLOT_SHOWN, quadWidth);
        // Radius runs from 4x distance (slightly curved) down to the distance
        // itself (wrapped around the viewer) as curvature rises
        ctx->screenRadius = distance * (1.0f + 3.0f * (1.0f - curvature));
        ctx->placementValid = 1;
        ctx->grabMode = GRAB_NONE;
        ctx->poseDirty = 1;
        // Native: the screen put back under the sliders takes the keyboard
        // back under it
        resetKeyboardPlacement(ctx);
    }

    ctx->lastDistance = distance;
    ctx->lastQuadWidth = quadWidth;
    ctx->sliderSeen = 1;
    return reseeded;
}

// Native, after Moonlight XR's: what is up stands where it opened, off a screen that has just come round, so it
// comes round too
static void replacePanels(XrCtx* ctx) {
    if (ctx->cogOpen) {
        ctx->cogPose = cogPanelPose(ctx, &ctx->cogW, &ctx->cogH);
    }
    if (ctx->kbOpen) {
        kbPlace(ctx);
    }
    if (ctx->exitConfirmOpen) {
        ctx->exitPose = ctx->lowerKbps != 0 ? lowerOfferPose(ctx, &ctx->exitW, &ctx->exitH)
                                            : exitPromptPose(ctx, &ctx->exitW, &ctx->exitH);
    }
    if (ctx->reportOpen) {
        ctx->reportPose = reportSheetPose(ctx, &ctx->reportW, &ctx->reportH);
    }
    if (ctx->hintOpen) {
        ctx->hintPose = handHintPose(ctx, &ctx->hintW, &ctx->hintH);
    }
    if (ctx->kofiOpen) {
        ctx->kofiPose = kofiSheetPose(ctx, &ctx->kofiW, &ctx->kofiH);
    }
    if (ctx->hostOpen) {
        ctx->hostPose = hostSheetPose(ctx, &ctx->hostW, &ctx->hostH);
    }
    if (ctx->stereoPickOpen) {
        ctx->stereoPickPose = stereoPickPose(ctx, &ctx->stereoPickW, &ctx->stereoPickH);
    }
}

// A split waiting for the 3D, a room, the zoom or the head lock to end comes round with the screen that is up
// for it, or it would come back where forward was
static void recentreHeldSplit(XrCtx* ctx, float yaw) {
    XrSplit* p = &ctx->split;
    int mode = p->want;
    if (mode == SPLIT_OFF || p->live || !ctx->placementValid) {
        return;
    }
    if (p->own & (1 << mode)) {
        splitRecentre(&p->layout[mode], mode, yaw);
    }
    else {
        p->heading[mode] = yaw;
    }
    p->dirty |= 1 << mode;
}

// Recentring is the user saying where forward is. The screen comes round to
// straight ahead of the new forward, and how far away, how big and how curved
// it is stay as they were set. A room hangs its own picture on its wall, so
// there it is the placement waiting behind the room that comes round.
static void screenAhead(XrCtx* ctx) {
    ctx->grabMode = GRAB_NONE;
    ctx->cogMoved = 0;   // native (lane ft-aim): the settings go back over their button
    if (!ctx->placementValid) {
        // Nothing placed yet, and the first frame places it ahead anyway
        LOGI("recentred before the screen was placed");
        resetKeyboardPlacement(ctx);
        return;
    }
    if (ctx->split.live) {
        // Native (lane screens-160): the arrangement comes round as one
        xrSplitRecentre(ctx, 0.0f);
        resetKeyboardPlacement(ctx);
        replacePanels(ctx);
        LOGEV("recentred: the split's screens turned to straight ahead");
        return;
    }
    int inRoom = ctx->roomHoldingScreen;
    XrPosef* pose = inRoom ? &ctx->savedScreenPose : &ctx->screenPose;
    XrPosef was = *pose;
    *pose = poseRecentred(was);
    if (inRoom) {
        // Written when the room hands it back, since what is saved from a
        // room's frames is the wall's placement rather than the user's
        ctx->recentredInRoom = 1;
    }
    else {
        ctx->poseDirty = 1;
    }
    // Native (owner's request): the keyboard goes back under the screen too
    resetKeyboardPlacement(ctx);
    replacePanels(ctx);
    Vec3 back = { 0.0f, 0.0f, 1.0f };
    Vec3 fwd = quatRotate(was.orientation, back);
    XrVector3f p = pose->position;
    LOGEV("recentred%s: screen from %.2f %.2f %.2f, turned %.1f deg, to %.2f %.2f %.2f;"
          " kept distance %.2f m, width %.2f m, radius %.2f m, curve %.2f, head lock %d",
          inRoom ? " behind the room" : "", was.position.x, was.position.y, was.position.z,
          atan2f(fwd.x, fwd.z) * 180.0f / (float)M_PI, p.x, p.y, p.z,
          sqrtf(p.x * p.x + p.y * p.y + p.z * p.z),
          inRoom ? ctx->savedScreenWidth : ctx->screenWidth,
          inRoom ? ctx->savedScreenRadius : ctx->screenRadius, effectiveCurvature(ctx),
          ctx->headLockedPref);
}

// SteamVR's recentre: the space itself turned
void recentreScreen(XrCtx* ctx) {
    recentreHeldSplit(ctx, 0.0f);
    xrPassWinRecentre(ctx, 0.0f);   // native (lane pass-160)
    screenAhead(ctx);
}

// Handed back only when a grab ends, so preferences are written once per move
// rather than every frame of it
static void writeInputPose(XrCtx* ctx, float* out) {
    // Native (lane screens-160): a split's screen goes to the split's own keys (xrSplitSave), and what the single
    // screen behind it still had to write goes out as ever
    if (xrSplitMoved(ctx)) {
        if (!ctx->split.singleDirty) {
            return;
        }
        ctx->split.singleDirty = 0;
    }
    else if (!ctx->poseDirty) {
        return;
    }
    ctx->poseDirty = 0;
    out[IN_POSE_DIRTY] = 1.0f;
    xrScreenPoseOut(ctx, &out[IN_POSE]);
}

void xrScreenPoseOut(const XrCtx* ctx, float* pose) {
    // Native (lane aspect-ratio): while a room hangs the picture on its wall, the placement is the one waiting
    // behind the room (applyRoomPlacement), never the wall's fit. A corner let go in a room sets the room's share
    // of its screen, which goes to its own preference; before this the wall's place and width went into
    // config.ini as the user's own and came back after the room (1.3.2 did the same).
    int room = ctx->roomHoldingScreen, split = ctx->split.live;   // native (lane screens-160): the one behind it
    const XrPosef* at = room ? &ctx->savedScreenPose : split ? &ctx->split.pose : &ctx->screenPose;
    pose[0] = at->position.x;
    pose[1] = at->position.y;
    pose[2] = at->position.z;
    pose[3] = at->orientation.x;
    pose[4] = at->orientation.y;
    pose[5] = at->orientation.z;
    pose[6] = at->orientation.w;
    // native (lane aspect-ratio): the Size, as config.ini keeps it
    pose[7] = split ? ctx->split.size : xrScreenSize(ctx, room ? SCREEN_SLOT_SAVED : SCREEN_SLOT_SHOWN);
    pose[8] = room ? ctx->savedScreenRadius : split ? ctx->split.radius : ctx->screenRadius;
    pose[9] = ctx->panelCurve;
}

// How far along the half diagonal to the held corner a point on the picture
// is, as it stood when the grab began: 0 at the centre, 1 on the corner.
// Measured from the centre, since that is what holds. The half diagonal is the
// held corner's own position, so projecting onto it keeps that corner under
// the ray. Measuring from the far corner along the whole diagonal, as this did
// when that corner was the anchor, would leave the bracket creeping out at half
// the speed of the hand.
static float diagonalReachAt(XrCtx* ctx, float px, float py) {
    float halfX = -ctx->grabOppX;
    float halfY = -ctx->grabOppY;
    float halfLen = halfX * halfX + halfY * halfY;
    return halfLen > 0.0f ? (px * halfX + py * halfY) / halfLen : 1.0f;
}

static float diagonalReach(XrCtx* ctx, float u, float v) {
    return diagonalReachAt(ctx, (u - 0.5f) * ctx->grabWidth, (0.5f - v) * ctx->grabHeight);
}

// Gaze clicks with a pinch, so the source that pointed says nothing about
// which hand pressed. This is that hand: the one pinching now, right first.
static int pinchingHand(XrCtx* ctx) {
    if (ctx->triggerEdge[HAND_RIGHT]) {
        return HAND_RIGHT;
    }
    if (ctx->triggerEdge[HAND_LEFT]) {
        return HAND_LEFT;
    }
    if (ctx->triggerDown[HAND_RIGHT]) {
        return HAND_RIGHT;
    }
    if (ctx->triggerDown[HAND_LEFT]) {
        return HAND_LEFT;
    }
    return -1;
}

// Whether the joints are still giving a pinch to follow. Where the runtime
// says what a pinch is, the pinch is whatever it says, and the joints only
// give the point.
static int pinchTracked(XrCtx* ctx, int hand) {
    if (hand < 0 || hand >= HAND_COUNT || !ctx->pinchPointValid[hand]) {
        return 0;
    }
    if (ctx->pinchSrc[hand] != PINCH_SRC_JOINTS) {
        return ctx->triggerDown[hand];
    }
    return ctx->pinchDown[hand];
}

// Where the hand carrying a drag is: the pinch itself, since that is the part
// the user feels moving, and the aim only where the joints give no pinch
static Vec3 gazeHandPos(XrCtx* ctx, const XrPosef* aims, int hand) {
    if (pinchTracked(ctx, hand)) {
        return ctx->pinchPoint[hand];
    }
    Vec3 p = { aims[hand].position.x, aims[hand].position.y, aims[hand].position.z };
    return p;
}

// The eyes chose the target, the hand that pinched moves it. Hands back that
// hand, with where it started and how much the target is geared up by, or -1
// if nothing is pinching.
static int gazeDragHand(XrCtx* ctx, const XrPosef* aims, const int* valid, Vec3 target,
                        Vec3* outStart, float* outScale) {
    int hand = pinchingHand(ctx);
    if (hand < 0 || (!valid[hand] && !pinchTracked(ctx, hand))) {
        return -1;
    }
    Vec3 handPos = gazeHandPos(ctx, aims, hand);
    Vec3 head = { ctx->headPos.x, ctx->headPos.y, ctx->headPos.z };
    *outStart = handPos;
    *outScale = dragScale(head, target, handPos);
    return hand;
}

// How far the hand carrying a drag the eyes started has taken it, eased in
// from the pinch and held while the head turns
static Vec3 gazeDragCarry(XrCtx* ctx, DragRamp* ramp, Vec3 travel, int64_t nowNs) {
    int held = 0;
    Vec3 carry = dragRampStep(ramp, travel, ctx->headTurnRate, nowNs, &held);
    if (held && !ctx->dragHeldByHead) {
        LOGI("drag held, head turning %.0f deg/s", ctx->headTurnRate);
    }
    ctx->dragHeldByHead = held;
    return carry;
}

// Move and resize both work off the handle the ray was over when the grip
// closed. Gripping the picture itself does nothing, which keeps the panel from
// being dragged by accident while pointing at something.
// Native (owner's request): the held screen pushed away or brought closer by
// the holding hand's thumbstick, north away, south nearer, along the line from
// the head (and the keyboard held by its own bar, which takes the same push).
// The other hand's stick turns it (grabTurnStep).

// Native (lane grab-pull): how hard one stick asks to push (up to 1) or pull
// (down to -1). The whole tilt counts, as long as it leans north or south: a
// thumb drawn back toward the palm goes south on a slant, and the y part alone
// of that slant, squared, pulled at a fraction of the speed north pushed at.
static float stickPushAmount(XrVector2f stick) {
    float r = sqrtf(stick.x * stick.x + stick.y * stick.y);
    if (r <= GRAB_PUSH_DEADZONE || fabsf(stick.y) < r * GRAB_PUSH_SECTOR_COS) {
        return 0.0f;
    }
    float t = (r - GRAB_PUSH_DEADZONE) / (GRAB_PUSH_FULL - GRAB_PUSH_DEADZONE);
    if (t > 1.0f) t = 1.0f;
    return copysignf(t * t, stick.y);
}

// Native (owner's request): how hard one stick asks to turn (alongY 0: east
// positive) or to tip (alongY 1: north positive), up to 1 either way, past the
// push's dead zone and squared as it is. Only the way the stick leans most
// counts, so a turn does not tip the held thing as well.
static float stickAxisAmount(XrVector2f stick, int alongY) {
    float r = sqrtf(stick.x * stick.x + stick.y * stick.y);
    float a = alongY ? stick.y : stick.x;
    float b = alongY ? stick.x : stick.y;
    // A tilt exactly on the diagonal tips rather than turns
    int leans = alongY ? fabsf(a) >= fabsf(b) : fabsf(a) > fabsf(b);
    if (r <= GRAB_PUSH_DEADZONE || !leans) {
        return 0.0f;
    }
    float t = (r - GRAB_PUSH_DEADZONE) / (GRAB_PUSH_FULL - GRAB_PUSH_DEADZONE);
    if (t > 1.0f) t = 1.0f;
    return copysignf(t * t, a);
}

// Native (owner's report): how far a pose is from the head
static float awayFromHead(const XrCtx* ctx, const XrPosef* p) {
    Vec3 d = { p->position.x - ctx->headPos.x, p->position.y - ctx->headPos.y,
               p->position.z - ctx->headPos.z };
    return sqrtf(vecDot(d, d));
}

// Native (owner's report): how far off the panel a hold moves hangs when nothing has moved it
static float panelHomeAway(XrCtx* ctx, int stats) {
    if (!stats) {
        float w, h;
        XrPosef home = kbPanelPose(ctx, &w, &h);
        return awayFromHead(ctx, &home);
    }
    int moved = ctx->statsMoved;
    XrPosef pose = ctx->statsPose;
    ctx->statsMoved = 0;
    statsPlace(ctx);
    float away = awayFromHead(ctx, &ctx->statsPose);
    ctx->statsMoved = moved;
    ctx->statsPose = pose;
    statsSize(ctx);
    return away;
}

// A hold starts with nothing pushed or turned and no stick seen. home: how far
// off a panel's own place is, 0 for the picture
static void grabPushStart(XrCtx* ctx, const XrPosef* held, float home) {
    ctx->grabPush = 0.0f;
    ctx->grabAway = awayFromHead(ctx, held);
    ctx->grabHome = home;
    ctx->grabFar = fmaxf(GRAB_PUSH_FAR_M, fmaxf(ctx->grabAway, home));
    ctx->grabPushNs = 0;
    ctx->grabTurn = 0.0f;
    ctx->grabTilt = 0.0f;
    ctx->grabGrow = 1.0f;
    for (int h = 0; h < HAND_COUNT; h++) {
        ctx->grabStickLo[h] = 0.0f;
        ctx->grabStickHi[h] = 0.0f;
    }
}

// Native (owner's request): the seconds since the hold's last frame, the one
// clock the push and the turn both run on, at most a tenth; and each stick's
// most south and north, for the line said at letting go
static float grabStepDt(XrCtx* ctx, const XrVector2f* sticks) {
    for (int k = 0; k < HAND_COUNT; k++) {
        if (sticks[k].y < ctx->grabStickLo[k]) ctx->grabStickLo[k] = sticks[k].y;
        if (sticks[k].y > ctx->grabStickHi[k]) ctx->grabStickHi[k] = sticks[k].y;
    }
    int64_t now = ctx->lastInputNs;
    float dt = ctx->grabPushNs > 0 ? (float)(now - ctx->grabPushNs) * 1e-9f : 0.0f;
    ctx->grabPushNs = now;
    if (dt > 0.1f) dt = 0.1f;
    return dt;
}

// Native (owner's request): the hand that is not carrying the hold, -1 where
// the carrier is not a hand. A hand with no stick (tracked, or a controller
// that is off) reads at rest, which turns nothing.
static int grabOtherHand(const XrCtx* ctx) {
    if (ctx->grabHand == HAND_LEFT) return HAND_RIGHT;
    if (ctx->grabHand == HAND_RIGHT) return HAND_LEFT;
    return -1;
}

// Native (owner's request): this frame's turn and tip from the other hand's
// stick, radians, east turning the face to the right and north tipping the
// top edge back
static void grabTurnStep(XrCtx* ctx, const XrVector2f* sticks, float dt, float* turn, float* tilt) {
    int other = grabOtherHand(ctx);
    *turn = 0.0f;
    *tilt = 0.0f;
    if (other < 0) {
        return;
    }
    *turn = stickAxisAmount(sticks[other], 0) * GRAB_TURN_SPEED * dt;
    *tilt = stickAxisAmount(sticks[other], 1) * GRAB_TURN_SPEED * dt;
}

// Native (owner's request): an orientation turned about the upright by turn,
// and then tipped by tilt about its own right axis laid level (or, stood on
// its side, the level axis across its face), both about its own middle. The
// sense is screenOrient's: a turn of +a faces it a to the right, a tip of +a
// sends its top edge back, as the Tilt row's top end does.
static XrQuaternionf turnHeld(XrQuaternionf q, float turn, float tilt) {
    Vec3 up = { 0.0f, 1.0f, 0.0f };
    XrQuaternionf out = quatMul(axisAngleQuat(up, turn), q);
    if (tilt != 0.0f) {
        Vec3 xAxis = { 1.0f, 0.0f, 0.0f };
        Vec3 zAxis = { 0.0f, 0.0f, 1.0f };
        Vec3 right = quatRotate(out, xAxis);
        right.y = 0.0f;
        if (vecDot(right, right) < 1e-4f) {
            right = vecCross(up, quatRotate(out, zAxis));
        }
        if (vecDot(right, right) >= 1e-6f) {
            out = quatMul(axisAngleQuat(vecNorm(right), -tilt), out);
        }
    }
    return quatNorm(out);
}

// Native (owner's request): the stick of the hand carrying the hold, at rest
// where that is not a hand
static XrVector2f grabHoldingStick(const XrCtx* ctx, const XrVector2f* sticks) {
    XrVector2f rest = { 0.0f, 0.0f };
    return ctx->grabHand >= 0 && ctx->grabHand < HAND_COUNT ? sticks[ctx->grabHand] : rest;
}

// Native (owner's request): how many times larger the holding hand's stick
// makes what is held this frame: east grows it and west shrinks it, where the
// stick is not pushing or pulling it (the push keeps its 60 degree sector, so
// a thumb drawn back on a slant still pulls)
static float grabGrowStep(XrVector2f stick, float dt) {
    if (stickPushAmount(stick) != 0.0f) {
        return 1.0f;
    }
    return expf(stickAxisAmount(stick, 0) * GRAB_GROW_RATE * dt);
}

// Native (owner's report): past GRAB_PUSH_FAR_M a panel keeps its size in the view
static float panelReach(float away) {
    return fmaxf(away, GRAB_PUSH_FAR_M);
}

// Native (owner's request): a panel's own size multiple times grow, kept to
// GRAB_PANEL_SCALE_MIN..MAX (of the size it has in the view, past
// GRAB_PUSH_FAR_M) and in a room down to GRAB_PANEL_MIN_ANGLE. wide: how wide
// it is at the multiple it has. Hands back what it grew by
static float growPanel(const XrCtx* ctx, int room, float wide, float* scale, float grow) {
    float was = *scale > 0.0f ? *scale : 1.0f;
    float want = was * grow;
    float k = panelReach(ctx->grabAway) / panelReach(ctx->grabHome);
    float lo = GRAB_PANEL_SCALE_MIN * k, hi = GRAB_PANEL_SCALE_MAX * k;
    if (room && wide > 0.0f) {
        lo = fminf(lo, was * 2.0f * ctx->grabAway * tanf(GRAB_PANEL_MIN_ANGLE * 0.5f) / wide);
    }
    // (one past either end already can still go back)
    if (grow < 1.0f && want < lo) want = fminf(was, lo);
    if (grow > 1.0f && want > hi) want = fmaxf(was, hi);
    *scale = want;
    return want / was;
}

static void pushHeldScreen(XrCtx* ctx, XrVector2f stick, float dt, XrPosef* held) {
    float push = stickPushAmount(stick);
    Vec3 d = { held->position.x - ctx->headPos.x, held->position.y - ctx->headPos.y,
               held->position.z - ctx->headPos.z };
    float len = sqrtf(vecDot(d, d));
    float speed = GRAB_PUSH_SPEED;
    if (ctx->grabMode != GRAB_MOVE) {
        speed *= 1.0f + GRAB_PUSH_FAR_GAIN * (panelReach(len + ctx->grabPush) - GRAB_PUSH_FAR_M);
    }
    ctx->grabPush += push * speed * dt;
    if (ctx->grabPush == 0.0f || len < 0.01f) {
        return;
    }
    float want = len + ctx->grabPush;
    if (want < GRAB_PUSH_NEAR_M) want = GRAB_PUSH_NEAR_M;
    // (what the hand itself carried further is not pulled back)
    if (ctx->grabPush > 0.0f && want > fmaxf(ctx->grabFar, len)) want = fmaxf(ctx->grabFar, len);
    // What the clamp kept back is not stored up for later
    ctx->grabPush = want - len;
    float k = want / len;
    held->position.x = ctx->headPos.x + d.x * k;
    held->position.y = ctx->headPos.y + d.y * k;
    held->position.z = ctx->headPos.z + d.z * k;
}

// Native (lane grab-pull): what the sticks did over a hold, said once when it
// is let go, so a headset test shows whether a pull reached us at all
// Native (owner's request): with the other stick's turn and tip over the hold
static void sayGrabPush(XrCtx* ctx, const XrPosef* held) {
    Vec3 d = { held->position.x - ctx->headPos.x, held->position.y - ctx->headPos.y,
               held->position.z - ctx->headPos.z };
    const float deg = 180.0f / (float)M_PI;
    LOGEV("move bar let go: %.2f m from the head, sticks pushed it %+.2f m, grew it %.2fx, turned it "
          "%+.1f deg and tipped it %+.1f deg; stick y seen left %.2f to %.2f, right %.2f to %.2f",
          sqrtf(vecDot(d, d)), ctx->grabPush, ctx->grabGrow > 0.0f ? ctx->grabGrow : 1.0f,
          ctx->grabTurn * deg, ctx->grabTilt * deg,
          ctx->grabStickLo[HAND_LEFT], ctx->grabStickHi[HAND_LEFT],
          ctx->grabStickLo[HAND_RIGHT], ctx->grabStickHi[HAND_RIGHT]);
}

// Native (owner's request): which way a pose faces about the upright
static float poseYaw(XrQuaternionf q) {
    Vec3 back = { 0.0f, 0.0f, 1.0f };
    Vec3 fwd = quatRotate(q, back);
    return atan2f(fwd.x, fwd.z);
}

static float wrapAngle(float a) {
    while (a > (float)M_PI) a -= 2.0f * (float)M_PI;
    while (a <= -(float)M_PI) a += 2.0f * (float)M_PI;
    return a;
}

// The press was meant for the thing that is open, not for the host behind it.
// Gaze has no button of its own, so swallowing a gaze press means swallowing
// the pinch that stood in for it.
static void swallowTrigger(XrCtx* ctx, int src) {
    if (src < 0 || src >= SRC_COUNT) {
        return;
    }
    ctx->triggerSwallowed[src] = 1;
    if (src == SRC_GAZE) {
        for (int h = 0; h < HAND_COUNT; h++) {
            if (ctx->triggerDown[h]) {
                ctx->triggerSwallowed[h] = 1;
            }
        }
    }
}

// Native (lane ft-aim): the mode shortcut has the left grip, with View
static int shortcutHasGrip(const XrCtx* ctx, int h) {
    return h == HAND_LEFT && !ctx->padStartOk;
}

// Native (lane ft-aim): whether the settings have been carried anywhere. A squeeze that turns the hand a degree or
// two is no carry, and leaves them over their button
#define COG_CARRY_FRAC 0.05f    // of the panel's width
#define COG_CARRY_COS 0.99905f  // half of 5 degrees
static int cogCarried(const XrCtx* ctx) {
    const XrQuaternionf* a = &ctx->cogPose.orientation;
    const XrQuaternionf* b = &ctx->grabScreen.orientation;
    Vec3 d = { ctx->cogPose.position.x - ctx->grabScreen.position.x, ctx->cogPose.position.y - ctx->grabScreen.position.y,
               ctx->cogPose.position.z - ctx->grabScreen.position.z };
    return sqrtf(vecDot(d, d)) > COG_CARRY_FRAC * ctx->grabWidth || ctx->grabGrow != 1.0f
            || fabsf(a->x * b->x + a->y * b->y + a->z * b->z + a->w * b->w) < COG_CARRY_COS;
}

static void applyGrab(XrCtx* ctx, XrPosef* aims, const int* valid, const float* grab, int hand,
                      int hover, int corner, int offPicture, float height, int curved,
                      const XrVector2f* sticks) {
    for (int h = 0; h < HAND_COUNT; h++) {
        int wasDown = ctx->grabDown[h];
        ctx->grabDown[h] = grab[h] > (wasDown ? PRESS_OFF : PRESS_ON);
        ctx->gripEdge[h] = ctx->grabDown[h] && !wasDown;
    }

    // Native (lane ft-aim): the settings closed in the hand (a binding, an offer) are not held any more
    if (ctx->grabMode == GRAB_COGMOVE && !ctx->cogOpen) {
        ctx->grabMode = GRAB_NONE;
        return;
    }
    if (ctx->grabMode != GRAB_NONE) {
        int stillHeld = ctx->grabByTrigger ? ctx->triggerDown[ctx->grabHand]
                                           : ctx->grabDown[ctx->grabHand];
        // A grab the eyes started is carried by the pinch, which the joints
        // keep reporting where the hand's own ray has dropped out
        int stillThere = valid[ctx->grabHand]
                || (ctx->grabByGaze && pinchTracked(ctx, ctx->grabHand));
        // Native (lane pass-160): switched off, or into passthrough, in the hand
        stillThere &= ctx->grabMode != GRAB_PASSMOVE || xrPassWinShows(ctx);
        // Native (lane ft-aim): View joining the grip makes it the mode shortcut's, which carries nothing
        int shortcut = (ctx->grabMode == GRAB_COGMOVE || ctx->grabMode == GRAB_PASSMOVE) && shortcutHasGrip(ctx, ctx->grabHand);
        if (!stillHeld || !stillThere || shortcut) {
            // Persist where it ended up, not every frame of the drag. The
            // keyboard's place is the session's, not a preference.
            if (ctx->grabMode != GRAB_KBMOVE && ctx->grabMode != GRAB_STATSMOVE
                    && ctx->grabMode != GRAB_KEYSMOVE && ctx->grabMode != GRAB_PASSMOVE && ctx->grabMode != GRAB_COGMOVE) {
                ctx->poseDirty = 1;
            }
            if (ctx->grabMode == GRAB_MOVE) {
                sayGrabPush(ctx, &ctx->screenPose);
                // Native (owner's request): the turn is kept for the next hold
                // while nothing else turns the screen; the tilt is in the pose
                // and goes to config.ini with it
                ctx->screenTurn = wrapAngle(ctx->screenTurn + ctx->grabTurn);
                ctx->screenTurnYaw = poseYaw(ctx->screenPose.orientation);
                ctx->screenTurnSet = 1;
            }
            else if (ctx->grabMode == GRAB_KBMOVE) {
                sayGrabPush(ctx, &ctx->kbPose);
            }
            else if (ctx->grabMode == GRAB_STATSMOVE) {
                sayGrabPush(ctx, &ctx->statsPose);
            }
            else if (ctx->grabMode == GRAB_KEYSMOVE) {
                sayGrabPush(ctx, &ctx->keysPose);
            }
            else if (ctx->grabMode == GRAB_PASSMOVE) {
                sayGrabPush(ctx, &ctx->passWinSeen);   // (kept by xrPassWinSave)
                if (shortcut) {
                    ctx->passWin = ctx->passWinWas;
                    ctx->passWinDirty = ctx->passWinWasDirty;
                }
            }
            else if (ctx->grabMode == GRAB_COGMOVE) {
                sayGrabPush(ctx, &ctx->cogPose);
                if (shortcut || !ctx->cogMoved) {
                    ctx->cogMoved = ctx->cogWasMoved;
                    ctx->cogScale = ctx->cogWasScale;
                    ctx->cogPose = ctx->cogMovedPose = ctx->grabScreen;
                    ctx->cogW = ctx->grabWidth;
                    ctx->cogH = ctx->grabHeight;
                }
            }
            ctx->grabMode = GRAB_NONE;
            ctx->grabByGaze = 0;
            return;
        }
    }

    if (ctx->grabMode == GRAB_NONE) {
        // A 3d room holds the picture on its wall and forces the pose every
        // frame, so a move could only fight it and the bar is not drawn there.
        // A room that lets its picture be resized has corners, and those set
        // how much of the room's screen the picture fills; in any other room
        // the corners are not even hovered.
        // The keyboard's bar is its own, and a room has no say in where the
        // keyboard stands.
        int roomStyle = roomEffective(ctx);
        int kbBar = hover == HOVER_KBBAR && ctx->kbOpen;
        // Native (owner's request): the stats window, anywhere on its body, by
        // a grip. No bar and no trigger: the trigger is still the click it
        // was. It stands where the picture does in a room too.
        int statsGrab = !kbBar && hand >= 0 && hand < HAND_COUNT && ctx->statsOver
                && ctx->gripEdge[hand] && statsShown(ctx) && hover != HOVER_KBPANEL
                && !ctx->pickerOpen && !ctx->cogOpen && !ctx->exitConfirmOpen && !ctx->reportOpen
                && !ctx->hintOpen && !ctx->kofiOpen && !ctx->hostOpen && !ctx->stereoPickOpen;
        // Native (lane pckeys-160): the PC Keys sheet left open, the same way (its trigger is its cells')
        int keysGrab = hover == HOVER_WRISTKEYS && hand >= 0 && hand < HAND_COUNT && ctx->gripEdge[hand]
                && keysFloatUp(ctx);
        // Native (lane pass-160): the passthrough window, the same way, and nothing by the trigger
        int passGrab = !statsGrab && hover == HOVER_PASSWIN && hand >= 0 && hand < HAND_COUNT && ctx->gripEdge[hand]
                && !shortcutHasGrip(ctx, hand);
        // Native (lane ft-aim): the settings, as Moonlight XR's: by a grip, with no trigger held, since that is a
        // row's or a slider's. A trigger never takes hold of it
        int cogGrab = hover == HOVER_COGPANEL && hand >= 0 && hand < HAND_COUNT && ctx->gripEdge[hand] && ctx->cogOpen
                && !xrEyeCalUp(ctx) && !shortcutHasGrip(ctx, hand) && ctx->cogDragSlider < 0 && !ctx->triggerDown[HAND_LEFT]
                && !ctx->triggerDown[HAND_RIGHT];
        int winGrab = kbBar || statsGrab || keysGrab || passGrab || cogGrab;
        if (!winGrab && roomStyle > 0 && (hover != HOVER_CORNER || !roomResizable(roomStyle))) {
            return;
        }
        if (hand < 0 || (hover != HOVER_BAR && hover != HOVER_CORNER && !winGrab)) {
            return;
        }

        // Apps disagree about which button grabs, so both do. The trigger
        // counts where the handle hangs outside the picture, where there is no
        // click for it to have meant.
        int byGrip = ctx->gripEdge[hand];
        // (The keyboard's bar hangs clear of its keys, so there is no click
        // for the trigger to have meant.)
        // Native (lane wave2-lightgun-gyro): with the lightgun policy the two bars alone
        // (owner's request, as SteamVR's own windows): a shot at a corner is a shot
        // Native (lane beam-streak, owner's request): and on the bar and the corners wherever they
        // are hovered, the part of a corner's zone over the picture too, as the Steam Frame's own
        // dashboard windows take either button: in pointer mode a controller's or a hand's trigger
        // pressed on a handle takes hold of it and sends the PC nothing (cornerTakesTrigger). The
        // corner's zone reaches under 2 cm into the picture now (CORNER_INSIDE, xr_layout.h), so
        // the desktop's corners are still clicked. A press that started on the picture has no
        // edge here and stays the PC's drag. Gamepad mode, the eyes and the stats window as before.
        // Native (lane laser-mouse): and the free mouse's left button, in every mode
        int mouse = hand == SRC_MOUSE;
        int onHandle = !statsGrab && !keysGrab && !passGrab && (mouse || (hand < HAND_COUNT && !ctx->padMode))
                && (hover == HOVER_BAR || hover == HOVER_CORNER);
        int byTrigger = ctx->triggerEdge[hand] && (offPicture || kbBar || onHandle)
                && (mouse || lightgunTriggerMayGrab(&ctx->lightgun, hover == HOVER_BAR || kbBar));
        if (!byGrip && !byTrigger) {
            return;
        }
        ctx->grabByTrigger = !byGrip;
        // Native (owner's request): the press is the grab's until it is let go. A grab that ends
        // with the trigger still held (tracking lost, the dashboard) leaves no click or shot.
        if (byTrigger) {
            swallowTrigger(ctx, hand);
        }

        // Eyes pick the handle up, a hand carries it. Run off the eye ray the
        // picture would follow wherever the user looked next.
        int mover = hand;
        ctx->grabByGaze = hand == SRC_GAZE;
        // What is held: the picture, or the keyboard when its bar is
        XrPosef heldPose = kbBar ? ctx->kbPose : statsGrab ? ctx->statsPose : keysGrab ? ctx->keysPose
                : passGrab ? ctx->passWinSeen : cogGrab ? ctx->cogPose : ctx->screenPose;
        float heldW = kbBar ? ctx->kbW : statsGrab ? ctx->statsW : keysGrab ? ctx->keysW
                : passGrab ? ctx->passWin.width : cogGrab ? ctx->cogW : ctx->screenWidth;
        float heldH = kbBar ? ctx->kbH : statsGrab ? ctx->statsH : keysGrab ? ctx->keysH
                : passGrab ? passwinHeight(&ctx->passWin) : cogGrab ? ctx->cogH : height;
        float heldR = winGrab ? 0.0f : ctx->screenRadius;
        int heldCurved = winGrab ? 0 : curved;
        if (ctx->grabByGaze) {
            float gu, gv;
            if (!screenProjectTwoSided(aims[hand], heldPose, heldW, heldH, heldR, heldCurved,
                                       &gu, &gv, NULL)) {
                ctx->grabByGaze = 0;
                return;
            }
            Vec3 target = screenPoint(gu, gv, heldPose, heldW, heldH, heldR, heldCurved);
            mover = gazeDragHand(ctx, aims, valid, target, &ctx->grabHandStart,
                                 &ctx->grabScale);
            if (mover < 0) {
                ctx->grabByGaze = 0;
                return;
            }
            dragRampStart(&ctx->grabRamp, ctx->lastInputNs);
            LOGI("gaze grab: %s by hand %d, scale %.2f", hover == HOVER_BAR ? "move" : "resize",
                 mover, ctx->grabScale);
        }

        ctx->grabHand = mover;
        ctx->grabAim = aims[mover];
        ctx->grabScreen = heldPose;
        ctx->grabWidth = heldW;
        ctx->grabHeight = heldH;
        ctx->grabRadius = heldR;

        if (cogGrab) {
            ctx->grabMode = GRAB_COGMOVE;
            int moved = ctx->cogMoved;
            float homeW, homeH;
            ctx->cogMoved = 0;
            XrPosef home = cogPanelPose(ctx, &homeW, &homeH);
            grabPushStart(ctx, &heldPose, awayFromHead(ctx, &home));
            if (!moved) {
                ctx->cogScale = 1.0f;
                ctx->cogHomeW = ctx->cogW;
            }
            ctx->cogMoved = ctx->cogWasMoved = moved;
            ctx->cogWasScale = ctx->cogScale;
            ctx->cogHead = headAimCanAct(ctx);
            return;
        }
        if (keysGrab) {
            ctx->grabMode = GRAB_KEYSMOVE;
            grabPushStart(ctx, &heldPose, awayFromHead(ctx, &heldPose));
            if (!ctx->keysMoved) {
                ctx->keysScale = 1.0f;
            }
            ctx->keysMoved = 1;
            ctx->keysMovedPose = ctx->keysPose;
            return;
        }
        if (passGrab) {
            ctx->grabMode = GRAB_PASSMOVE;
            ctx->passWinWas = ctx->passWin;
            ctx->passWinWasDirty = ctx->passWinDirty;
            grabPushStart(ctx, &heldPose, awayFromHead(ctx, &heldPose));
            return;
        }
        if (statsGrab) {
            ctx->grabMode = GRAB_STATSMOVE;
            grabPushStart(ctx, &heldPose, panelHomeAway(ctx, 1));
            // Native (owner's request): a window taken from its corner is its
            // own size until the stick resizes it
            if (!ctx->statsMoved) {
                ctx->statsScale = 1.0f;
            }
            ctx->statsMoved = 1;
            ctx->statsMovedPose = ctx->statsPose;
            ctx->statsMovedH = ctx->statsH;
            return;
        }
        if (kbBar) {
            ctx->grabMode = GRAB_KBMOVE;
            grabPushStart(ctx, &heldPose, panelHomeAway(ctx, 0));
            // Once taken it stays where it is put, however the screen moves
            if (!ctx->kbMoved) {
                ctx->kbScale = 1.0f;   // native (owner's request), as the stats window's
            }
            ctx->kbMoved = 1;
            ctx->kbMovedPose = ctx->kbPose;
            return;
        }
        if (hover == HOVER_BAR) {
            ctx->grabMode = GRAB_MOVE;
            grabPushStart(ctx, &heldPose, 0.0f);
            // Read once here rather than every frame of the drag. grabScreen
            // is the pose these come off, and it was just set from screenPose.
            // Re-extracting each frame would let the rounding walk the tilt
            // away over a long move.
            ctx->grabPitch = screenPitch(ctx);
            ctx->grabRoll = screenRoll(ctx);
            // Native (owner's request): a turn the sticks left it with stays,
            // unless something has turned it since (a recentre, a reset, a
            // room, the head lock): then it faces the viewer as ever
            if (!ctx->screenTurnSet
                    || fabsf(wrapAngle(poseYaw(ctx->screenPose.orientation) - ctx->screenTurnYaw)) > 0.01f) {
                ctx->screenTurn = 0.0f;
            }
            return;
        }

        // Outside a room the hit itself is not needed any more, but a ray that
        // misses the plane has nothing to measure the drag against
        float u, v;
        if (!screenProject(aims[hand], ctx->grabScreen, ctx->screenWidth, height,
                           ctx->screenRadius, curved, &u, &v)) {
            return;
        }

        // The centre is the anchor, and the drag runs along the half diagonal
        // out to the corner being held
        int right = (corner == 1 || corner == 3);
        int bottom = (corner >= 2);
        ctx->grabOppX = (right ? -0.5f : 0.5f) * ctx->grabWidth;
        ctx->grabOppY = (bottom ? 0.5f : -0.5f) * ctx->grabHeight;
        // A room's drag is measured from where the ray met that diagonal now.
        // A hand carrying it starts from the corner itself.
        ctx->grabRoomPercent = roomStyle > 0 ? roomScreenPercent(ctx, roomStyle) : 0;
        ctx->grabRoomReach = ctx->grabByGaze ? 1.0f : diagonalReach(ctx, u, v);
        ctx->grabMode = GRAB_RESIZE;
        return;
    }

    int h = ctx->grabHand;
    if (ctx->grabMode == GRAB_KBMOVE || ctx->grabMode == GRAB_STATSMOVE || ctx->grabMode == GRAB_KEYSMOVE
            || ctx->grabMode == GRAB_PASSMOVE || ctx->grabMode == GRAB_COGMOVE) {
        int keys = ctx->grabMode == GRAB_KEYSMOVE;   // native (lane pckeys-160)
        int cog = ctx->grabMode == GRAB_COGMOVE;     // native (lane ft-aim)
        // (The stats window is carried the same way, by a grip anywhere on it.)
        // The keyboard goes where the hand takes it, turn and all: the rigid
        // attach the picture's bar uses for where it goes, but with the
        // hand's turn carried to which way it faces too, so it can be laid
        // at an angle. The eyes can only slide it.
        XrPosef* kb = cog ? &ctx->cogPose : keys ? &ctx->keysPose : ctx->grabMode == GRAB_STATSMOVE ? &ctx->statsPose
                : ctx->grabMode == GRAB_PASSMOVE ? &ctx->passWinSeen : &ctx->kbPose;
        if (ctx->grabByGaze) {
            Vec3 travel = vecSub(gazeHandPos(ctx, aims, h), ctx->grabHandStart);
            Vec3 carry = gazeDragCarry(ctx, &ctx->grabRamp, travel, ctx->lastInputNs);
            kb->position.x = ctx->grabScreen.position.x + carry.x * ctx->grabScale;
            kb->position.y = ctx->grabScreen.position.y + carry.y * ctx->grabScale;
            kb->position.z = ctx->grabScreen.position.z + carry.z * ctx->grabScale;
            kb->orientation = ctx->grabScreen.orientation;
        }
        else {
            XrQuaternionf turn = quatMul(aims[h].orientation,
                                         quatConj(ctx->grabAim.orientation));
            Vec3 offset = { ctx->grabScreen.position.x - ctx->grabAim.position.x,
                            ctx->grabScreen.position.y - ctx->grabAim.position.y,
                            ctx->grabScreen.position.z - ctx->grabAim.position.z };
            Vec3 moved = quatRotate(turn, offset);
            kb->position.x = aims[h].position.x + moved.x;
            kb->position.y = aims[h].position.y + moved.y;
            kb->position.z = aims[h].position.z + moved.z;
            kb->orientation = quatNorm(quatMul(turn, ctx->grabScreen.orientation));
        }
        float dt = grabStepDt(ctx, sticks);
        pushHeldScreen(ctx, grabHoldingStick(ctx, sticks), dt, kb);
        // Native (owner's request): the other stick's turn and tip over the
        // hold, on top of the wrist's
        float turnBy, tiltBy;
        grabTurnStep(ctx, sticks, dt, &turnBy, &tiltBy);
        ctx->grabTurn = wrapAngle(ctx->grabTurn + turnBy);
        ctx->grabTilt = wrapAngle(ctx->grabTilt + tiltBy);
        kb->orientation = turnHeld(kb->orientation, ctx->grabTurn, ctx->grabTilt);
        if (ctx->grabMode == GRAB_PASSMOVE) {
            // Native (lane pass-160): an opening is as large as it is, however far off
            float width = ctx->passWin.width * grabGrowStep(grabHoldingStick(ctx, sticks), dt);
            width = fminf(PASSWIN_WIDTH_MAX_M, fmaxf(PASSWIN_WIDTH_MIN_M, width));
            ctx->grabGrow *= width / ctx->passWin.width;
            ctx->passWin.width = width;
            return;
        }
        // Native (owner's request): the holding stick east and west resizes
        // it about its middle, for the session
        int stats = ctx->grabMode == GRAB_STATSMOVE;
        float* scale = cog ? &ctx->cogScale : keys ? &ctx->keysScale : stats ? &ctx->statsScale : &ctx->kbScale;
        float away = awayFromHead(ctx, kb);
        float k = panelReach(away) / panelReach(ctx->grabAway);
        ctx->grabAway = away;
        if (k != 1.0f) {
            *scale = (*scale > 0.0f ? *scale : 1.0f) * k;
        }
        float grow = grabGrowStep(grabHoldingStick(ctx, sticks), dt);
        if (grow != 1.0f) {
            float wide = cog ? ctx->cogW : keys ? ctx->keysW : stats ? ctx->statsW : ctx->kbW;
            ctx->grabGrow *= growPanel(ctx, roomEffective(ctx) > 0, wide * k, scale, grow);
        }
        if (cog) {
            ctx->cogMovedPose = *kb;
            ctx->cogMoved |= cogCarried(ctx);
            ctx->cogW = ctx->cogHomeW * ctx->cogScale;
            ctx->cogH = ctx->cogW * (float)COG_TEX_H / (float)COG_TEX_W;
            return;
        }
        if (keys) {
            ctx->keysMovedPose = *kb;
            keysFloatPlace(ctx);
            return;
        }
        if (ctx->grabMode == GRAB_STATSMOVE) {
            ctx->statsMovedPose = *kb;
            statsSize(ctx);
            ctx->statsMovedH = ctx->statsH;
        }
        else {
            ctx->kbMovedPose = *kb;
            // Its size is read once when placed, so placed again at the new one
            if (grow != 1.0f || k != 1.0f) {
                kbPlace(ctx);
            }
        }
        return;
    }
    if (ctx->grabMode == GRAB_MOVE) {
        if (ctx->grabByGaze) {
            // Nothing to attach to, since the eyes did the pointing. The
            // picture slides by however far the hand has carried it.
            Vec3 travel = vecSub(gazeHandPos(ctx, aims, h), ctx->grabHandStart);
            Vec3 carry = gazeDragCarry(ctx, &ctx->grabRamp, travel, ctx->lastInputNs);
            ctx->screenPose.position.x = ctx->grabScreen.position.x + carry.x * ctx->grabScale;
            ctx->screenPose.position.y = ctx->grabScreen.position.y + carry.y * ctx->grabScale;
            ctx->screenPose.position.z = ctx->grabScreen.position.z + carry.z * ctx->grabScale;
        }
        else {
            // Where it goes is still the rigid attach: the offset from the
            // hand is carried round by the full hand turn, so the screen swings
            // with the same leverage it always did rather than sliding flat.
            XrQuaternionf turn = quatMul(aims[h].orientation,
                                         quatConj(ctx->grabAim.orientation));
            Vec3 offset = { ctx->grabScreen.position.x - ctx->grabAim.position.x,
                            ctx->grabScreen.position.y - ctx->grabAim.position.y,
                            ctx->grabScreen.position.z - ctx->grabAim.position.z };
            Vec3 moved = quatRotate(turn, offset);

            ctx->screenPose.position.x = aims[h].position.x + moved.x;
            ctx->screenPose.position.y = aims[h].position.y + moved.y;
            ctx->screenPose.position.z = aims[h].position.z + moved.z;
        }
        float dt = grabStepDt(ctx, sticks);
        pushHeldScreen(ctx, grabHoldingStick(ctx, sticks), dt, &ctx->screenPose);
        // Native (owner's request): the other stick turns it off facing the
        // viewer and tips it, the tip held to the Tilt row's range (one past
        // it already is not pulled back, only kept from going further)
        float turnBy, tiltBy;
        grabTurnStep(ctx, sticks, dt, &turnBy, &tiltBy);
        ctx->grabTurn = wrapAngle(ctx->grabTurn + turnBy);
        float pitch = ctx->grabPitch + tiltBy;
        float top = ctx->grabPitch > COG_TILT_MAX ? ctx->grabPitch : COG_TILT_MAX;
        float bottom = ctx->grabPitch < -COG_TILT_MAX ? ctx->grabPitch : -COG_TILT_MAX;
        if (pitch > top) pitch = top;
        if (pitch < bottom) pitch = bottom;
        ctx->grabTilt += pitch - ctx->grabPitch;
        ctx->grabPitch = pitch;
        // Native (owner's request): the holding stick east and west resizes it
        // about its centre, within the corner resize's limits and with the arc
        // keeping its shape; saved with the rest when it is let go. The angular
        // lock's base grows with it, or it would put back the old width.
        float grow = grabGrowStep(grabHoldingStick(ctx, sticks), dt);
        if (grow != 1.0f && ctx->screenWidth > 0.0f) {
            float w = xrScreenWidthHeld(ctx, ctx->screenWidth * grow);
            float by = w / ctx->screenWidth;
            ctx->screenRadius *= by;
            ctx->screenWidth = w;
            if (ctx->lockActive) {
                ctx->lockBaseWidth *= by;
                ctx->lockBaseRadius *= by;
            }
            ctx->grabGrow *= by;
        }

        // Which way it faces does not. Inheriting the wrist tumbled the
        // picture on all three axes, so instead it keeps the tilt and roll it
        // was picked up with and turns to face the viewer from wherever it has
        // been dragged to.
        float hx = ctx->headPos.x - ctx->screenPose.position.x;
        float hz = ctx->headPos.z - ctx->screenPose.position.z;
        // Dragged directly over or under the head there is no sensible way to
        // face, and the yaw would spin on noise. Keep last frame's.
        if (hx * hx + hz * hz > 0.0025f) {
            float yaw = atan2f(hx, hz) + ctx->screenTurn + ctx->grabTurn;
            ctx->screenPose.orientation = screenOrient(yaw, ctx->grabPitch, ctx->grabRoll);
        }
        return;
    }

    // Resize. Everything is measured against the pose the grab started from,
    // so growing the screen cannot feed back into where the ray lands on it.
    float reach;
    if (ctx->grabByGaze) {
        // The hand runs the corner out from where it was, along the screen's
        // own axes, rather than a ray landing on the plane
        Vec3 travel = vecSub(gazeHandPos(ctx, aims, h), ctx->grabHandStart);
        Vec3 carry = gazeDragCarry(ctx, &ctx->grabRamp, travel, ctx->lastInputNs);
        Vec3 xAxis = { 1.0f, 0.0f, 0.0f };
        Vec3 yAxis = { 0.0f, 1.0f, 0.0f };
        Vec3 right = quatRotate(ctx->grabScreen.orientation, xAxis);
        Vec3 up = quatRotate(ctx->grabScreen.orientation, yAxis);
        reach = diagonalReachAt(ctx, -ctx->grabOppX + vecDot(carry, right) * ctx->grabScale,
                                -ctx->grabOppY + vecDot(carry, up) * ctx->grabScale);
    }
    else {
        float u, v;
        if (!screenProject(aims[h], ctx->grabScreen, ctx->grabWidth, ctx->grabHeight,
                           ctx->grabRadius, curved, &u, &v)) {
            return;
        }
        reach = diagonalReach(ctx, u, v);
        // Native (lane looks-160): a rounded corner is held further in, so the drag runs from where the ray was, as a
        // room's does, and the grip alone changes no size
        if (ctx->pictureCorner > 0.0f && roomEffective(ctx) <= 0 && ctx->grabRoomReach > 0.05f) {
            reach /= ctx->grabRoomReach;
        }
    }
    float scale = reach < 0.05f ? 0.05f : reach;

    int roomStyle = roomEffective(ctx);
    if (roomStyle > 0) {
        // In a room the drag sets how much of the room's screen the picture
        // fills, a quarter of it to all of it, in the whole percent the size
        // row shows, from where the ray was when the grip closed. The room
        // keeps the centre where it hangs it, and the share goes to the
        // preference once the hand lets go.
        int percent = roomResizePercent(ctx->grabRoomPercent, ctx->grabRoomReach, reach);
        if (percent != ctx->roomScreen[roomStyle]) {
            ctx->roomScreen[roomStyle] = percent;
            ctx->roomScreenUnsaved = roomStyle;
        }
        // Hung now rather than at the end of the frame, so the ray and the
        // bracket it ends on move with the picture
        applyRoomPlacement(ctx, roomStyle, (float)ctx->videoHeight / (float)ctx->videoWidth, 0);
        return;
    }

    // Native (lane aspect-ratio): the size's limits for this picture's shape, and never past 8 m wide
    float width = xrScreenWidthHeld(ctx, ctx->grabWidth * scale);

    // Keeping the arc the same shape rather than flattening as it grows
    ctx->screenRadius = ctx->grabRadius * (width / ctx->grabWidth);
    ctx->screenWidth = width;

    // The centre stays where it was, so the screen grows evenly about the spot
    // it was placed on rather than walking off towards one corner
    ctx->screenPose.position = ctx->grabScreen.position;
    ctx->screenPose.orientation = ctx->grabScreen.orientation;
}

// Whether a hover is one of the pieces hung against the furniture's frame
// rather than the picture itself
static int onFurniture(int hover) {
    return hover == HOVER_BAR || hover == HOVER_ENVBUTTON || hover == HOVER_COGBUTTON
            || hover == HOVER_KBBUTTON || hover == HOVER_EXITBUTTON
            || hover == HOVER_STEREOBUTTON || hover == HOVER_RAYBUTTON
            || hover == HOVER_AIMBUTTON || hover == HOVER_PADBUTTON
            || hover == HOVER_HOSTBUTTON || hover == HOVER_HEREBUTTON;
}

// Where the ray lands on furniture rather than on the picture. The grid and the
// panels have planes of their own, and the bar and its buttons sit on the bar's
// frame under the picture. Everything else sits on the screen.
static Vec3 furniturePoint(XrCtx* ctx, int hover, float u, float v, XrPosef screenPose,
                           float height, float radius, int curved, const BarFrame* bar) {
    if (onFurniture(hover)) {
        return screenPoint(u, v, bar->pose, bar->width, bar->height, bar->radius, bar->curved);
    }
    if (hover == HOVER_PICKER) {
        float pickW, pickH;
        XrPosef pose = pickerPose(ctx, &pickW, &pickH);
        return screenPoint(u, v, pose, pickW, pickH, 0.0f, 0);
    }
    if (hover == HOVER_COGPANEL) {
        return screenPoint(u, v, ctx->cogPose, ctx->cogW, ctx->cogH, 0.0f, 0);
    }
    if (hover == HOVER_PASSWIN) {
        return screenPoint(u, v, ctx->passWinSeen, ctx->passWin.width, passwinHeight(&ctx->passWin), 0.0f, 0);
    }
    if (hover == HOVER_KBPANEL || hover == HOVER_KBBAR) {
        return screenPoint(u, v, ctx->kbPose, ctx->kbW, ctx->kbH, 0.0f, 0);
    }
    if (hover == HOVER_EXITPROMPT) {
        return screenPoint(u, v, ctx->exitPose, ctx->exitW, ctx->exitH, 0.0f, 0);
    }
    if (hover == HOVER_STEREOPICK) {
        return screenPoint(u, v, ctx->stereoPickPose, ctx->stereoPickW, ctx->stereoPickH, 0.0f, 0);
    }
    if (hover == HOVER_REPORT) {
        return screenPoint(u, v, ctx->reportPose, ctx->reportW, ctx->reportH, 0.0f, 0);
    }
    if (hover == HOVER_HINT) {
        return screenPoint(u, v, ctx->hintPose, ctx->hintW, ctx->hintH, 0.0f, 0);
    }
    if (hover == HOVER_KOFI) {
        return screenPoint(u, v, ctx->kofiPose, ctx->kofiW, ctx->kofiH, 0.0f, 0);
    }
    if (hover == HOVER_HOST) {
        return screenPoint(u, v, ctx->hostPose, ctx->hostW, ctx->hostH, 0.0f, 0);
    }
    if (hover == HOVER_WRISTKEYS) {
        return screenPoint(u, v, ctx->keysPose, ctx->keysW, ctx->keysH, 0.0f, 0);
    }
    if (hover == HOVER_STATSKEYS) {
        return screenPoint(u, v, ctx->statsPose, ctx->statsW, ctx->statsH, 0.0f, 0);
    }
    return screenPoint(u, v, screenPose, ctx->screenWidth, height, radius, curved);
}

void destroyXrInput(XrCtx* ctx) {
    rayDebugStop(ctx);
    xrMouseDestroy(ctx);   // native (lane laser-mouse)
    xrSteamDestroy(ctx);   // native (lane steam-controller)
    xrSteamKbDestroy(ctx);   // native (lane steamkb-160)
    for (int h = 0; h < HAND_COUNT; h++) {
        if (ctx->handTrackers[h] != XR_NULL_HANDLE && ctx->pfnDestroyHandTracker != NULL) {
            ctx->pfnDestroyHandTracker(ctx->handTrackers[h]);
            ctx->handTrackers[h] = XR_NULL_HANDLE;
        }
    }
    for (int h = 0; h < SRC_COUNT; h++) {
        if (ctx->aimSpaces[h] != XR_NULL_HANDLE) {
            xrDestroySpace(ctx->aimSpaces[h]);
            ctx->aimSpaces[h] = XR_NULL_HANDLE;
        }
    }
    for (int h = 0; h < HAND_COUNT; h++) {
        if (ctx->handAimSpaces[h] != XR_NULL_HANDLE) {
            xrDestroySpace(ctx->handAimSpaces[h]);
            ctx->handAimSpaces[h] = XR_NULL_HANDLE;
        }
        if (ctx->gripSpaces[h] != XR_NULL_HANDLE) {
            xrDestroySpace(ctx->gripSpaces[h]);
            ctx->gripSpaces[h] = XR_NULL_HANDLE;
        }
    }
    if (ctx->actionSet != XR_NULL_HANDLE) {
        // Takes its actions with it
        xrDestroyActionSet(ctx->actionSet);
        ctx->actionSet = XR_NULL_HANDLE;
    }
    ctx->inputReady = 0;
}

// Everything one pass over the sources works out before deciding what the
// ray is on, shared between the stages below
typedef struct {
    // The IN_ slots handed back to Java
    float* out;
    int64_t now;
    float dt;
    // Into the frame the screen is in, which is the head's while it is head
    // locked and the local space's otherwise
    FrameXform xform;
    int roomOn;
    int curved;
    float height;
    float radius;
    // How big the picture's corner brackets are, 0 where it has none
    float cornerSide;
    XrPosef screenPose;
    // Where the bar's row hangs, under the picture as drawn
    BarFrame bar;
    // The head in that frame, which head locked is where it always is
    XrPosef headPose;
    int headValid;
    XrPosef aimPoses[SRC_COUNT];
    int aimValid[SRC_COUNT];
    float hitU[SRC_COUNT];
    float hitV[SRC_COUNT];
    int hovers[SRC_COUNT];
    int onStats[SRC_COUNT];   // native: the ray is on the stats window
    unsigned keysUp;   // native (lane deck-160): the sources whose ray may land on the PC Keys sheet, a bit each
    int corners[SRC_COUNT];
    int on[SRC_COUNT];        // native (lane screens-160): the split's screen the hit is on, 0 with none up
    int moved;
    // The same per hand, for each controller's own clock
    int handMoved[HAND_COUNT];
    int pinching;
    // A hand that only pinches while the eyes point: aimed, but hovering
    // nothing, so it neither claims a press the eyes aimed nor draws a ray
    int pinchOnly[HAND_COUNT];
    // Each hand's grip and thumbstick this frame
    float grab[HAND_COUNT];
    XrVector2f stick[HAND_COUNT];
    // Whether the gaze was asked for this frame, and came back usable
    int gazeAsked;
    int gazeUsable;
    // The source doing the pointing, or -1, and what it is over
    int hand;
    int hover;
    // The source pickPointingSource chose, or -1: a panel takes the ray of no other (panelTakes)
    int picked;
    // Native (lane ray-glitch): the head's location flags, for the recorder,
    // and what the pick went by, which the free beam goes by too
    unsigned headFlags;
    PickIn pick;
} InputFrame;

// Native (lane motionaim-160): whether the controllers are the game's rather than the pointer's, as the
// gamepad or as motion aim
static int controllersAway(XrCtx* ctx) {
    return ctx->padMode != 0 || ctx->motion.live != 0;
}

// Native (lane wave4-headinput, PLAN 6.5): head Point mode. The gaze source's
// slot carries the view's own ray instead of the eyes', One Euro filtered as a
// controller's is; the controllers only click (either trigger) and never point,
// nothing wakes or sleeps on their clocks, the dot is drawn where the head
// points and the host's cursor follows it. Gamepad mode leaves it alone.
// Native (lane a11y-tab): the Accessibility tab's Eyes pointer is the same mode
// with the gaze's ray in the head's place while the eyes are tracked, and the
// head's while they are lost (readSources, xr_access.h gazeFallStep), so
// everything here holds for it, the dwell click included.
static int headPointing(XrCtx* ctx) {
    return (ctx->pointerSource == POINTER_SOURCE_HEAD || ctx->pointerSource == POINTER_SOURCE_GAZE)
            && ctx->viewSpace != XR_NULL_HANDLE && !controllersAway(ctx);
}

// Native (lane a11y-tab): whether the gaze action is driven, for the eye gaze log line
static int gazeActionActive(XrCtx* ctx) {
    if (ctx->gazeAction == XR_NULL_HANDLE) {
        return 0;
    }
    if (ctx->poseActive != NULL) {
        return ctx->poseActive(ctx, ctx->gazeAction, SRC_GAZE) != 0;
    }
    if (ctx->session == XR_NULL_HANDLE) {
        return 0;
    }
    XrActionStateGetInfo get = { XR_TYPE_ACTION_STATE_GET_INFO };
    get.action = ctx->gazeAction;
    XrActionStatePose state = { XR_TYPE_ACTION_STATE_POSE };
    return XR_SUCCEEDED(xrGetActionStatePose(ctx->session, &get, &state)) && state.isActive;
}

// Native (lane pckeys-160): the controller that presses the PC Keys sheet on the other's wrist, or -1 with none there
static int keysPresser(const XrCtx* ctx) {
    return ctx->pcKeysPosition != PC_KEYS_WRIST ? -1 : ctx->pcKeysWrist == PC_KEYS_WRIST_RIGHT ? HAND_LEFT : HAND_RIGHT;
}

// Whether a hand is the pad's rather than the pointer's: gamepad mode, with a
// controller in it. Hands that are tracked instead point as they always do.
static int padHand(XrCtx* ctx, int h) {
    // Native (lane deck-160): but for one whose ray is on the PC Keys sheet, on the wrist or left open
    return controllersAway(ctx) && ctx->profileKind[h] == PROFILE_CONTROLLER && !(ctx->keysWoken & (1 << h));
}

// Native (owner's report): the eyes with nothing to press with. In gamepad mode the
// controllers press nothing on our side, so without a tracked hand to pinch the eyes
// would only light up the bar.
static int gazePadOnly(XrCtx* ctx) {
    return (padHand(ctx, HAND_LEFT) || padHand(ctx, HAND_RIGHT))
            && ctx->profileKind[HAND_LEFT] != PROFILE_HANDS
            && ctx->profileKind[HAND_RIGHT] != PROFILE_HANDS;
}

// Whether the eyes would be pointing but for the bridge, which is when the
// gaze is still asked for: the bridge has to see them come back. Native (lane
// wave4-headinput): or the head, which nothing takes it from.
static int gazeWanted(XrCtx* ctx) {
    return headPointing(ctx) || (ctx->eyeGaze && ctx->gazeEnabled && !ctx->controllerAwake
                                 && !gazePadOnly(ctx));
}

// Whether the eyes are what is doing the pointing. A controller in use takes
// it, and so do the hands while the eyes are missing.
static int gazePointing(XrCtx* ctx) {
    return headPointing(ctx) || (gazeWanted(ctx) && !ctx->gazeBridge.bridged);
}

static int handInUse(XrCtx* ctx, int h) {
    return controllerInUse(ctx->profileKind[h], ctx->aimTracked[h], ctx->aimClock[h].awake);
}

// The pad's controller is off the pointer whole: no ray, nothing pressed and
// nothing to point with, and its filters forget it, so when it comes back to
// the pointer its ray does not sweep in from where it last was
static void padHandAway(XrCtx* ctx, int h) {
    ctx->triggerDown[h] = 0;
    ctx->triggerEdge[h] = 0;
    ctx->triggerValue[h] = 0.0f;
    ctx->pinchDown[h] = 0;
    ctx->aimTracked[h] = 0;
    ctx->aimFilterPos[h][0].valid = 0;
    ctx->aimFilterPos[h][1].valid = 0;
    ctx->aimFilterPos[h][2].valid = 0;
    ctx->aimFilterRot[h].valid = 0;
    ctx->poseSeen[h] = 0;
}

// A drag the eyes started, which finishes as theirs
static int gazeHoldingPress(XrCtx* ctx) {
    return (ctx->grabMode != GRAB_NONE && (ctx->grabByGaze || ctx->grabHand == SRC_GAZE))
            || (ctx->cogDragSlider >= 0
                && (ctx->cogDragByGaze || ctx->cogDragHand == SRC_GAZE));
}

// Who points, settled once at the top of the frame off the last frame's
// clocks, so nothing in a frame disagrees about it
static void updateControllerAwake(XrCtx* ctx) {
    int awake = handInUse(ctx, HAND_LEFT) || handInUse(ctx, HAND_RIGHT);
    // A controller picked up in the middle of a drag the eyes are holding
    // would take the pointer away and leave the drag half done
    if (awake && !ctx->controllerAwake && gazeHoldingPress(ctx)) {
        awake = 0;
    }
    if (awake == ctx->controllerAwake) {
        return;
    }
    ctx->controllerAwake = awake;
    // Only worth saying where there are eyes to hand it back to
    if (ctx->eyeGaze && ctx->gazeEnabled) {
        LOGEV("pointer: %s", awake ? "controller" : ctx->gazeBridge.bridged ? "hands" : "eyes");
    }
}

// Anything the last frame left held. The bridge only switches with none, so a
// press always ends with the source that started it.
static int pressHeld(XrCtx* ctx) {
    return ctx->triggerDown[HAND_LEFT] || ctx->triggerDown[HAND_RIGHT]
            || ctx->grabMode != GRAB_NONE || ctx->cogDragSlider >= 0;
}

// The hands pointing for eyes gone GAZE_BRIDGE_SEC, and giving it back the
// moment usable eyes return. Settled at the top of the frame after the
// controllers, off the last frame's gaze, for the same reason.
static void updateGazeBridge(XrCtx* ctx) {
    float sec = 0.0f;
    int event = gazeBridgeUpdate(&ctx->gazeBridge, ctx->eyeGaze && ctx->gazeEnabled,
                                 ctx->controllerAwake,
                                 ctx->sessionState == XR_SESSION_STATE_FOCUSED,
                                 pressHeld(ctx), nowNs(), GAZE_BRIDGE_SEC, &sec);
    if (event == BRIDGE_ON) {
        LOGEV("gaze bridge on after %.1f s, the hands point until the eyes are back", sec);
    }
    else if (event == BRIDGE_OFF) {
        LOGEV("gaze bridge off after %.1f s", sec);
    }
}

// Whether a source may point at a panel or the grid: the ones the pointing
// source is picked from, so not a hand that only pinches, not a sleeping
// pointer, and not a controller lying down while the eyes point
static int canPoint(XrCtx* ctx, const InputFrame* f, int h) {
    if (!f->aimValid[h] || !ctx->pointerAwake) {
        return 0;
    }
    // Native (lane laser-mouse): while the free mouse has the pointer nothing else points
    if (ctx->mouse.points) {
        return h == SRC_MOUSE;
    }
    if (h >= HAND_COUNT) {
        return 1;
    }
    // Native (lane onehand-160): point_hand's other controller has no ray, but on the PC Keys sheet
    if (ctx->oneHandOff == h + 1 && f->hovers[h] != HOVER_WRISTKEYS) {
        return 0;
    }
    return !f->pinchOnly[h] && !(gazePointing(ctx) && (headPointing(ctx) || !handInUse(ctx, h)));
}

// Whether a panel that is up takes this source's ray: only the one picked to point
static int panelTakes(XrCtx* ctx, const InputFrame* f, int h) {
    return h == f->picked && canPoint(ctx, f, h);
}

// Gaze has no button of its own, so a pinch from either hand clicks wherever
// the eyes have landed
static void gazeTrigger(XrCtx* ctx, const InputFrame* f) {
    if (f->aimValid[SRC_GAZE]) {
        ctx->triggerDown[SRC_GAZE] = ctx->triggerDown[HAND_LEFT] || ctx->triggerDown[HAND_RIGHT];
        ctx->triggerEdge[SRC_GAZE] = ctx->triggerEdge[HAND_LEFT] || ctx->triggerEdge[HAND_RIGHT];
        // Native (lane wave4-headinput, PLAN 6.5): a dwell click on our UI is the head's press
        if (headPointing(ctx) && f->now < ctx->dwellUiUntil) {
            ctx->triggerDown[SRC_GAZE] = 1;
            ctx->triggerEdge[SRC_GAZE] |= ctx->dwellUiEdge;
        }
        // native (lane a11y-2): the headset button's (or the radial menu's) press on our UI
        if (headPointing(ctx) && ctx->assistUi && ctx->assistButtons != 0) {
            ctx->triggerDown[SRC_GAZE] = 1;
            ctx->triggerEdge[SRC_GAZE] |= ctx->assistPress;
        }
        ctx->usingHands[SRC_GAZE] = 1;
    }
    else {
        ctx->triggerDown[SRC_GAZE] = 0;
        ctx->triggerEdge[SRC_GAZE] = 0;
        ctx->usingHands[SRC_GAZE] = 0;
    }
}

// Drops whatever the pointer was holding once it stops being watched
static void releaseInput(XrCtx* ctx, float* out) {
    ctx->buttonsDown = 0;
    ctx->kbMods = 0;   // native, after Moonlight XR's: the PC is not left holding a lit Ctrl, Alt or Win
    ctx->beamVisible = 0;
    xrMouseOff(ctx);   // native (lane laser-mouse)
    xrEyeCalCancel(ctx, "the pointer is not read");   // native (lane eye-calibration)
    // Native (lane wave4-headinput, PLAN 6.5): no dwell survives the pointer going unwatched
    dwellReset(&ctx->dwell);
    ctx->dwellFraction = -1.0f;
    ctx->dwellHostUntil = 0;
    ctx->dwellUiUntil = 0;
    xrDwellMenuReset(ctx);   // native (lane radial-dwell): nor its menu, nor a drag it holds
    ctx->stereoHold.on = 0;   // native: a press of the 3D button nobody saw the end of
    // Nothing is being read, so last frame's answer must not stand
    ctx->aimTracked[HAND_LEFT] = 0;
    ctx->aimTracked[HAND_RIGHT] = 0;
    // And the eyes are not being asked for, which is not their going missing
    gazeBridgeTrack(&ctx->gazeBridge, 0, 0, 0);
    if (ctx->grabMode != 0) {
        // Dropping focus mid grab has to count as letting go, or the
        // anchor is stale when focus comes back and the screen jumps
        ctx->grabMode = 0;
        ctx->grabByGaze = 0;
        ctx->poseDirty = 1;
    }
    if (ctx->cogDragSlider >= 0) {
        // Same for a slider: a drag must not survive the trigger it
        // was being held with going unwatched. Ending it here still
        // writes the value, since out is flushed on the way out.
        cogDragEnded(ctx, out);
    }
}

// The buttons along the bar, claimed off what the hover test said about the
// same point. u and v are on the bar's frame, which is the picture outside a
// room and a frame under the room's picture inside one.
static int furnitureHover(XrCtx* ctx, int hover, float u, float v, const BarFrame* bar) {
    // The row is not drawn under the keyboard or a panel: its ground is the picture's margin then,
    // so neither the move bar nor a button nobody can see takes the ray
    if (hover == HOVER_BAR && !barRowCanShow(ctx)) {
        hover = HOVER_HALO;
    }
    // The button reaches past the left end of the bar's zone, so it is tested
    // here rather than after a hand has been picked. Otherwise the part of it
    // outside that zone belongs to no hand at all.
    if ((hover == HOVER_NONE || hover == HOVER_BAR || hover == HOVER_HALO)
            && barButtonHit(ctx, BAR_SLOT_ENV, u, v, bar)) {
        hover = HOVER_ENVBUTTON;
    }
    // The cog is the same button on the other side of the bar, so it is
    // claimed the same way
    if ((hover == HOVER_NONE || hover == HOVER_BAR || hover == HOVER_HALO)
            && barButtonHit(ctx, BAR_SLOT_COG, u, v, bar)) {
        hover = HOVER_COGBUTTON;
    }
    // The rest sit further out, past the ends of the bar's zone entirely.
    // That is halo ground, so each has to claim the halo back or the ray
    // never reaches it: the keyboard and the exit button one place out, then
    // gamepad mode and the ray's switch, then head aim and the 3D switch, and
    // last the Host sheet's (native, lane wave2-bind-wire) and Bring here
    // (native, lane bar-glare).
    static const int OUTER[8] = {
        BAR_SLOT_KB, BAR_SLOT_EXIT, BAR_SLOT_PAD, BAR_SLOT_AIM, BAR_SLOT_RAY, BAR_SLOT_STEREO,
        BAR_SLOT_HOST, BAR_SLOT_HERE
    };
    static const int HOVERS[8] = {
        HOVER_KBBUTTON, HOVER_EXITBUTTON, HOVER_PADBUTTON, HOVER_AIMBUTTON, HOVER_RAYBUTTON,
        HOVER_STEREOBUTTON, HOVER_HOSTBUTTON, HOVER_HEREBUTTON
    };
    for (int i = 0; i < 8; i++) {
        if ((hover == HOVER_NONE || hover == HOVER_BAR || hover == HOVER_HALO)
                && barButtonHit(ctx, OUTER[i], u, v, bar)) {
            hover = HOVERS[i];
        }
    }
    return hover;
}

// Native (lane looks-160): what of a picture the point is on. Where a rounded corner has cut the picture away it is the
// corner's zone, which sends the PC its pointer as at a square corner.
static int pictureHover(const XrCtx* ctx, float u, float v, float width, float height, float side, int* corner) {
    int hover = hoverTest(u, v, width, height, side, corner);
    if (hover == HOVER_SCREEN && side > 0.0f && ctx->launcher == LAUNCHER_NONE
            && cornerCutOff(u, v, width, height, ctx->pictureCorner * fminf(width, height), corner)) {
        return HOVER_CORNER;
    }
    return hover;
}

// In a room the picture is on the room's wall and the bar hangs under it in
// the same plane, larger than the picture's own share would make it. The
// picture keeps what lands on it, then the buttons take theirs, then the
// corner brackets, then the bar's zone, and anything else is the picture's
// margin or nothing. The buttons go before the brackets because on a small
// picture the row is wider than the picture and its outer buttons sit under
// the bottom corners: a button is a small target, and a bracket still has the
// rest of its zone and the top corners do the same. The hit is left in the
// coordinates of whichever of the two claimed it.
static void roomHover(XrCtx* ctx, InputFrame* f, int h) {
    float pu = 0.0f, pv = 0.0f;
    int picture = HOVER_NONE;
    if (screenProject(f->aimPoses[h], f->screenPose, ctx->screenWidth, f->height,
                      f->radius, f->curved, &pu, &pv)) {
        picture = pictureHover(ctx, pu, pv, ctx->screenWidth, f->height, f->cornerSide,
                               &f->corners[h]);
    }
    if (picture == HOVER_SCREEN) {
        f->hovers[h] = picture;
        f->hitU[h] = pu;
        f->hitV[h] = pv;
        return;
    }

    float su, sv;
    const BarFrame* bar = &f->bar;
    int row = HOVER_NONE;
    if (screenProject(f->aimPoses[h], bar->pose, bar->width, bar->height, bar->radius,
                      bar->curved, &su, &sv)) {
        int unused;
        row = furnitureHover(ctx, hoverTest(su, sv, bar->width, bar->height, 0.0f, &unused),
                             su, sv, bar);
    }
    if (onFurniture(row) && row != HOVER_BAR) {
        f->hovers[h] = row;
        f->hitU[h] = su;
        f->hitV[h] = sv;
        return;
    }
    if (picture == HOVER_CORNER) {
        f->hovers[h] = picture;
        f->hitU[h] = pu;
        f->hitV[h] = pv;
        return;
    }
    if (row == HOVER_BAR) {
        f->hovers[h] = row;
        f->hitU[h] = su;
        f->hitV[h] = sv;
        return;
    }

    // The picture's own bar zone means nothing here, the frame's does
    f->hovers[h] = picture == HOVER_BAR ? HOVER_HALO : picture;
    f->hitU[h] = pu;
    f->hitV[h] = pv;
}

// Native (owner's request): whether a point on the keyboard's plane (u, v as
// on the panel, v running past 1 under its bottom edge) is in the zone around
// the keyboard's move bar. The picture's zone (hoverTest) laid on the panel.
static int kbBarHit(XrCtx* ctx, float u, float v) {
    float pillW, pillH, drop;
    kbBarGeometry(ctx, &pillW, &pillH, &drop);
    float frame = pillW / BAR_WIDTH_FRAC;
    float reach = (BAR_GAP_FRAC + BAR_HEIGHT_FRAC * 3.0f) * frame;
    float barU = pillW * BAR_HOVER * 0.5f / ctx->kbW;
    return v > 1.0f && v < 1.0f + reach / ctx->kbH && fabsf(u - 0.5f) < barU;
}

// Native (lane screens-160): what of a split screen's bar the point is on, u and v on the bar's own frame
static int splitRow(XrCtx* ctx, const BarFrame* bar, float u, float v) {
    int unused;
    int hover = hoverTest(u, v, bar->width, bar->height, 0.0f, &unused);
    return furnitureHover(ctx, hover == HOVER_SCREEN ? HOVER_HALO : hover, u, v, bar);   // beside a narrow screen
}

// Native (lane screens-160): the same over a split's screens. A picture takes the ray first, the front one where
// two overlap. Off all of them each screen has its own bar and corners, the screen the pointer came from first, so
// a neighbour's zone never takes the row from under the ray, and then that screen's margin. u and v are on the
// screen the hit is on (f->on), and the bar's on its own frame.
static void splitHover(XrCtx* ctx, InputFrame* f, int h) {
    int count = splitCount(ctx->split.live), last = ctx->split.pointed;
    float side = f->cornerSide / xrScreenFrameWidth(ctx);
    float u, v;
    // The row that is up is drawn over the pictures and its ends can lie on the next screen: it keeps its ground
    if (onFurniture(ctx->hoverKind) && barRowCanShow(ctx)
            && screenProject(f->aimPoses[h], f->bar.pose, f->bar.width, f->bar.height, f->bar.radius, f->bar.curved, &u, &v)) {
        int hover = splitRow(ctx, &f->bar, u, v);
        if (onFurniture(hover)) {
            f->hovers[h] = hover;
            f->on[h] = xrSplitSelected(ctx);
            f->hitU[h] = u;
            f->hitV[h] = v;
            return;
        }
    }
    int hit = xrSplitHit(ctx, f->aimPoses[h], &u, &v);
    for (int k = -1; k < count; k++) {
        int i = hit >= 0 ? hit : k < 0 ? last : ctx->split.order[count - 1 - k];
        if (hit < 0 && k >= 0 && i == last) {
            continue;
        }
        SplitPlace at;
        int back = 0, corner = 0;
        xrSplitPlace(ctx, i, &at);
        if (!screenProjectTwoSided(f->aimPoses[h], at.pose, at.width, at.height, at.radius, at.radius > 0.0f, &u, &v, &back)) {
            continue;
        }
        BarFrame bar;
        xrSplitBar(&at, &bar);
        int hover = pictureHover(ctx, u, v, at.width, at.height, side * fmaxf(at.width, at.height * 16.0f / 9.0f), &corner);
        // Along the bend for a curved one, whose bar is on the screen as drawn (cylinderFit)
        float drawn = at.radius > 0.0f ? at.width * cylinderFit(at.width, at.radius) : at.width;
        float bu = 0.5f + (u - 0.5f) * drawn / bar.width;
        if (hover != HOVER_SCREEN && hover != HOVER_CORNER) {
            // The row is as wide as a 16:9 screen's, which a narrow one is not
            hover = splitRow(ctx, &bar, bu, v);
            hover = back && hover != HOVER_BAR ? HOVER_NONE : hover;
        }
        else if (back) {
            hover = HOVER_NONE;
        }
        if (hover == HOVER_NONE || (hover == HOVER_HALO && f->hovers[h] == HOVER_HALO)) {
            continue;
        }
        f->hovers[h] = hover;
        f->corners[h] = corner;
        f->on[h] = i;
        f->hitU[h] = onFurniture(hover) ? bu : u;
        f->hitV[h] = v;
        if (hover != HOVER_HALO) {
            return;
        }
    }
}

// Native (lane screens-160): the screen the pointer is on, once a source has it. Its bar and its corners make it the
// selected one, which is the one they are drawn on and the one they move.
static void splitPoint(XrCtx* ctx, InputFrame* f, int h, int hover) {
    if (!ctx->split.live || h < 0 || ctx->grabMode != GRAB_NONE || ctx->cogDragSlider >= 0) {
        return;
    }
    int handle = hover == HOVER_CORNER || onFurniture(hover);
    if (hover != HOVER_SCREEN && !handle) {
        return;
    }
    ctx->split.pointed = f->on[h];
    if (!handle || panelUp(ctx) || f->on[h] == xrSplitSelected(ctx)) {
        return;
    }
    xrSplitSelect(ctx, f->on[h]);
    f->screenPose = ctx->screenPose;
    f->height = xrScreenHeight(ctx);
    f->cornerSide = cornerSide(ctx);
    f->curved = xrPictureCurved(ctx);   // native (lane splitcurve-160): each screen its own
    f->radius = ctx->screenRadius;
    f->bar = barFrame(ctx);
}

// The screen a source's hit is on, as drawn, and the hit as a point of the whole picture: the picture itself with
// no split up
static SplitPlace hitPlace(XrCtx* ctx, const InputFrame* f, int h) {
    SplitPlace at = { f->screenPose, ctx->screenWidth, f->height, f->curved ? f->radius : 0.0f };
    if (ctx->split.live) {
        xrSplitPlace(ctx, f->on[h], &at);
    }
    return at;
}

static float wholeU(XrCtx* ctx, const InputFrame* f, int h) {
    if (!ctx->split.live) {
        return f->hitU[h];
    }
    // A corner's zone runs past the screen's edge, and the next screen's pixels are not this one's
    float u = f->hitU[h] < 0.0f ? 0.0f : f->hitU[h] > 1.0f ? 1.0f : f->hitU[h];
    return splitU(ctx->split.live, f->on[h], ctx->videoWidth, u);
}

static Vec3 wholePoint(XrCtx* ctx, const InputFrame* f, int h, float u, float v) {
    SplitPlace at = hitPlace(ctx, f, h);
    if (ctx->split.live) {
        u = splitLocalU(ctx->split.live, f->on[h], ctx->videoWidth, u);
    }
    return screenPoint(u, v, at.pose, at.width, at.height, at.radius, at.radius > 0.0f);
}

// Native (lane diag-160): the key at a point of the stats window, of those its drawing has and that do something now
static int statsKeyAt(XrCtx* ctx, float u, float v) {
    int keys = ctx->statsKeys & xrStatsKeys(ctx);
    float rowY = (float)(ctx->overlayH - DIAG_KEY_H - UI_STATS_KEYS_PAD);
    return keys ? diagKeyAt(u * (float)ctx->overlayW, v * (float)ctx->overlayH, rowY, keys) : DIAG_KEY_NONE;
}

// Native (lane deck-160): the PC Keys sheet on the wrist or left open (lane pckeys-160), if the ray lands on it
static int keysHover(XrCtx* ctx, InputFrame* f, int h) {
    float u, v;
    if (!(f->keysUp & (1u << h)) || !screenProject(f->aimPoses[h], ctx->keysPose, ctx->keysW, ctx->keysH, 0.0f, 0, &u, &v)
            || u < 0.0f || u > 1.0f || v < 0.0f || v > 1.0f) {
        return 0;
    }
    f->hovers[h] = HOVER_WRISTKEYS;
    f->hitU[h] = u;
    f->hitV[h] = v;
    f->onStats[h] = 0;
    return 1;
}

// Native (lane pass-160): the passthrough window, behind everything of ours. It stands in the local space, and the
// rays are in the screen's frame.
static void passWinHover(XrCtx* ctx, InputFrame* f, int h) {
    if (h >= HAND_COUNT || (f->hovers[h] != HOVER_NONE && f->hovers[h] != HOVER_HALO) || f->onStats[h]
            || !xrPassWinShows(ctx) || panelUp(ctx)) {
        return;
    }
    XrPosef at = ctx->passWin.pose;
    float u, v;
    int back = 0;
    if (!intoFrame(&f->xform, &at)
            || !screenProjectTwoSided(f->aimPoses[h], at, ctx->passWin.width, passwinHeight(&ctx->passWin), 0.0f, 0, &u,
                                      &v, &back)
            || u < 0.0f || u > 1.0f || v < 0.0f || v > 1.0f) {
        return;
    }
    ctx->passWinSeen = at;
    f->hovers[h] = HOVER_PASSWIN;
    f->hitU[h] = u;
    f->hitV[h] = v;
}

// While it is held, where the hand has it, back in the local space
static void passWinCarry(XrCtx* ctx, const InputFrame* f) {
    if (ctx->grabMode != GRAB_PASSMOVE || (f->xform.toHead && !f->xform.ok)) {
        return;
    }
    ctx->passWin.pose = f->xform.toHead ? poseFromFrame(f->xform.head, ctx->passWinSeen) : ctx->passWinSeen;
    ctx->passWinDirty = 1;
}

// Where a source's ray lands: the keyboard, the picture and its furniture, or
// in a room the picture and the stand in
static void hoverSource(XrCtx* ctx, InputFrame* f, int h) {
    // Native (lane deck-160): the PC Keys sheet on the wrist, in front of everything, and the other
    // controller's ray alone
    if (ctx->pcKeysPosition == PC_KEYS_WRIST && h < HAND_COUNT && ctx->profileKind[h] == PROFILE_CONTROLLER
            && keysHover(ctx, f, h)) {
        return;
    }
    // The keyboard is not modal, but it does own the ground it covers: it
    // hangs in front of the bar, so a ray that lands on it must not reach the
    // picture or the furniture behind.
    float kbU = 0.0f, kbV = 0.0f;
    int kbBack = 0;
    int onKbPlane = ctx->kbOpen
            && screenProjectTwoSided(f->aimPoses[h], ctx->kbPose, ctx->kbW, ctx->kbH, 0.0f, 0,
                                     &kbU, &kbV, &kbBack);
    int onKeyboard = onKbPlane && !kbBack && kbU >= 0.0f && kbU <= 1.0f && kbV >= 0.0f && kbV <= 1.0f;
    // Native (owner's request): the keyboard's move bar, under it, with the
    // same generous zone around the pill the picture's has (also reachable from behind)
    int onKbBar = onKbPlane && !onKeyboard && kbBarHit(ctx, kbU, kbV);
    if (onKeyboard) {
        f->hovers[h] = HOVER_KBPANEL;
        f->hitU[h] = kbU;
        f->hitV[h] = kbV;
    }
    else if (onKbBar) {
        f->hovers[h] = HOVER_KBBAR;
        f->hitU[h] = kbU;
        f->hitV[h] = kbV;
    }
    else if (ctx->pcKeysPosition == PC_KEYS_FLOAT && keysHover(ctx, f, h)) {
        return;   // native (lane pckeys-160): left open, in front of the picture and the stats, not of the keyboard
    }
    else if (ctx->split.live) {
        splitHover(ctx, f, h);
    }
    else if (!f->roomOn) {
        int screenBack = 0;
        if (screenProjectTwoSided(f->aimPoses[h], f->screenPose, ctx->screenWidth, f->height,
                                  f->radius, f->curved, &f->hitU[h], &f->hitV[h], &screenBack)) {
            int hover = pictureHover(ctx, f->hitU[h], f->hitV[h], ctx->screenWidth, f->height,
                                     f->cornerSide, &f->corners[h]);
            if (screenBack) {
                // From behind a spun-around screen, keep only the move bar grabbable
                if (hover == HOVER_BAR && barRowCanShow(ctx)) {
                    f->hovers[h] = HOVER_BAR;
                }
            }
            else {
                f->hovers[h] = furnitureHover(ctx, hover, f->hitU[h], f->hitV[h], &f->bar);
            }
        }
    }
    else {
        roomHover(ctx, f, h);
    }
    // Native (owner's request): the stats window, in front of whatever is
    // behind it but not of the keyboard. A grip on it takes it (applyGrab);
    // the trigger is still whatever the thing behind it makes of it, and
    // where nothing is behind it the window is a hover of its own so the ray
    // is known to be on something. Also reachable from behind if spun around.
    f->onStats[h] = 0;
    if (statsShown(ctx) && !onKeyboard && !onKbBar) {
        float su, sv;
        int back = 0;
        if (screenProjectTwoSided(f->aimPoses[h], ctx->statsPose, ctx->statsW, ctx->statsH, 0.0f, 0, &su, &sv, &back)
                && su >= 0.0f && su <= 1.0f && sv >= 0.0f && sv <= 1.0f) {
            f->onStats[h] = 1;
            // Native (lane diag-160): its keys do take the trigger. Not from a drag that began elsewhere, and not
            // with a panel up.
            int held = ctx->triggerDown[h] && !ctx->triggerEdge[h] && ctx->diagPress.src != h + 1;
            if (!back && !held && !panelUp(ctx) && statsKeyAt(ctx, su, sv) != DIAG_KEY_NONE) {
                f->hovers[h] = HOVER_STATSKEYS;
                f->hitU[h] = su;
                f->hitV[h] = sv;
            }
            else if (f->hovers[h] == HOVER_NONE) {
                f->hovers[h] = HOVER_STATS;
                f->hitU[h] = su;
                f->hitV[h] = sv;
            }
        }
    }
    passWinHover(ctx, f, h);
}

// Native, for the tests: what one ray (in the local space, screen world
// locked) lands on, through the same hover pass the frame uses, and where
// (u, v on whichever plane claimed it)
int xrHoverAt(XrCtx* ctx, XrPosef aim, float* outU, float* outV, int* outCorner) {
    InputFrame f;
    memset(&f, 0, sizeof(f));
    f.roomOn = roomEffective(ctx) > 0;
    f.height = xrScreenHeight(ctx);
    f.curved = !f.roomOn && effectiveCurvature(ctx) > 0.01f && ctx->cylinderSupported;
    f.radius = ctx->screenRadius;
    f.cornerSide = cornerSide(ctx);
    f.screenPose = ctx->screenPose;
    f.bar = barFrame(ctx);
    f.aimPoses[HAND_RIGHT] = aim;
    f.aimValid[HAND_RIGHT] = 1;
    statsPlace(ctx);
    hoverSource(ctx, &f, HAND_RIGHT);
    splitPoint(ctx, &f, HAND_RIGHT, f.hovers[HAND_RIGHT]);   // native (lane screens-160)
    if (outU) *outU = f.hitU[HAND_RIGHT];
    if (outV) *outV = f.hitV[HAND_RIGHT];
    if (outCorner) *outCorner = f.corners[HAND_RIGHT];
    return f.hovers[HAND_RIGHT];
}

// Native, for the tests: one frame of the right hand's grab, through the same
// hover pass and applyGrab the frame uses, with the trigger and grip as given
// (0 or 1) and the thumbstick tilted by stickY (north positive). The head is
// where ctx->headPos says. Returns what the ray was over.
int xrGrabStepAt(XrCtx* ctx, XrPosef aim, int trigger, int grip, float stickY) {
    XrVector2f stick = { 0.0f, stickY };
    return xrGrabStepStick(ctx, aim, trigger, grip, stick);
}

int xrGrabStepStick(XrCtx* ctx, XrPosef aim, int trigger, int grip, XrVector2f stick) {
    XrVector2f rest = { 0.0f, 0.0f };
    return xrGrabStepSticks(ctx, aim, trigger, grip, rest, stick);
}

// Native (owner's request), for the tests: the same with the left hand's stick
// as well, the left hand pointing at nothing
int xrGrabStepSticks(XrCtx* ctx, XrPosef aim, int trigger, int grip, XrVector2f left,
                     XrVector2f stick) {
    InputFrame f;
    memset(&f, 0, sizeof(f));
    f.roomOn = roomEffective(ctx) > 0;
    f.height = xrScreenHeight(ctx);
    f.curved = !f.roomOn && effectiveCurvature(ctx) > 0.01f && ctx->cylinderSupported;
    f.radius = ctx->screenRadius;
    f.cornerSide = cornerSide(ctx);
    f.screenPose = ctx->screenPose;
    f.bar = barFrame(ctx);
    f.aimPoses[HAND_RIGHT] = aim;
    f.aimValid[HAND_RIGHT] = 1;
    statsPlace(ctx);
    hoverSource(ctx, &f, HAND_RIGHT);
    int hover = f.hovers[HAND_RIGHT];
    splitPoint(ctx, &f, HAND_RIGHT, hover);   // native (lane screens-160)
    ctx->statsOver = f.onStats[HAND_RIGHT];

    ctx->triggerEdge[HAND_RIGHT] = trigger && !ctx->triggerDown[HAND_RIGHT];
    ctx->triggerDown[HAND_RIGHT] = trigger;
    ctx->lastInputNs = (ctx->lastInputNs != 0 ? ctx->lastInputNs : 1000000000L) + 11111111L;
    f.grab[HAND_RIGHT] = (float)grip;
    f.stick[HAND_RIGHT] = stick;
    f.stick[HAND_LEFT] = left;
    int offPicture = f.hitU[HAND_RIGHT] < 0.0f || f.hitU[HAND_RIGHT] > 1.0f
            || f.hitV[HAND_RIGHT] < 0.0f || f.hitV[HAND_RIGHT] > 1.0f;
    applyGrab(ctx, f.aimPoses, f.aimValid, f.grab, hover == HOVER_NONE ? -1 : HAND_RIGHT,
              hover, f.corners[HAND_RIGHT], offPicture, f.height, f.curved, f.stick);
    passWinCarry(ctx, &f);
    return hover;
}

// How fast the head is turning in the world, for the guard on a drag the eyes
// started. Head locked, a still hand stays put in the room while the head
// turns, so the world is the frame that matters either way.
static void updateHeadTurn(XrCtx* ctx, InputFrame* f) {
    if (!f->xform.ok) {
        ctx->headTurnLastValid = 0;
        ctx->headTurnRate = 0.0f;
        return;
    }
    ctx->headTurnRate = ctx->headTurnLastValid
            ? turnRateDegS(f->xform.head.orientation, ctx->headTurnLast, f->dt) : 0.0f;
    ctx->headTurnLast = f->xform.head.orientation;
    ctx->headTurnLastValid = 1;
}

// Says which source a hand's pinch is read from, the first time a hand uses
// it in the session: on a hand profile, or with no profile at all and the
// joints finding a hand
static void sayPinchSource(XrCtx* ctx, int h) {
    int src = ctx->pinchSrc[h];
    int seen = ctx->profileKind[h] == PROFILE_HANDS
            || (ctx->profileKind[h] == PROFILE_NONE && ctx->tipsValid[h]);
    if (!seen || (ctx->pinchSrcSaid & (1u << src))) {
        return;
    }
    ctx->pinchSrcSaid |= 1u << src;
    switch (src) {
        case PINCH_SRC_VALUE: {
            float on, off;
            pinchValuePair(ctx->onExtHands[h], &on, &off);
            LOGEV("pinch: the runtime's pinch value (%s), on %.2f, off %.2f", ctx->onExtHands[h]
                  ? "hand_interaction_ext" : "microsoft hand_interaction select", on, off);
            break;
        }
        case PINCH_SRC_AIM:
            LOGEV("pinch: the runtime's pinching flag (XR_FB_hand_tracking_aim), no hand "
                  "profile with a pinch on hand %d", h);
            break;
        case PINCH_SRC_JOINTS:
            LOGEV("pinch: thumb to index tip off the joints, on %.0f mm, off %.0f mm, the "
                  "runtime giving no pinch on hand %d", PINCH_ON_M * 1000.0f,
                  PINCH_OFF_M * 1000.0f, h);
            break;
        default:
            LOGEV("pinch: nothing to read one from on hand %d", h);
            break;
    }
}

// Native (lane ray-glitch): the recorder's row for this frame, started before
// the sources are read and filled in as they are
static void rayRowBegin(XrCtx* ctx, const InputFrame* f) {
    RayLogRow* r = &ctx->rayRow;
    memset(r, 0, sizeof(*r));
    r->t = f->now;
    r->toHead = f->xform.toHead;
    r->headFlags = f->headFlags;
    r->head = f->xform.head;
    r->chosen = -1;
    r->ray = -1;
}

// The filters forget a hand, so its ray does not sweep in from where it was
static void resetAimFilter(XrCtx* ctx, int h) {
    ctx->aimFilterPos[h][0].valid = 0;
    ctx->aimFilterPos[h][1].valid = 0;
    ctx->aimFilterPos[h][2].valid = 0;
    ctx->aimFilterRot[h].valid = 0;
}

// Native (lane wave4-headinput, PLAN 6.5): the head ray's filters forget it
static void resetHeadPointFilter(XrCtx* ctx) {
    ctx->headPointFilterPos[0].valid = 0;
    ctx->headPointFilterPos[1].valid = 0;
    ctx->headPointFilterPos[2].valid = 0;
    ctx->headPointFilterRot.valid = 0;
    gazeSteadyReset(&ctx->gazeSteady);   // native (lane a11y-final): the Eyes pointer's steadying
}

// Native (lane wave4-headinput): the eyes this frame, whatever is pointing, for
// xrGazeValid (a later lane reads both eyes shut off it)
static void readGazeValid(XrCtx* ctx) {
    if (!ctx->eyeGaze || ctx->aimSpaces[SRC_GAZE] == XR_NULL_HANDLE) {
        ctx->gazeValid = -1;
        ctx->gazeFlags = 0;
        return;
    }
    XrSpaceLocation loc = { XR_TYPE_SPACE_LOCATION };
    int ok = XR_SUCCEEDED(locateSpace(ctx, ctx->aimSpaces[SRC_GAZE], ctx->localSpace,
                                      ctx->predictedDisplayTime, &loc));
    ctx->gazeFlags = ok ? (unsigned)loc.locationFlags : 0u;
    ctx->gazeValid = ok && gazeUsable(ctx->gazeFlags);
    if (ctx->gazeValid) {
        ctx->gazeRaw = loc.pose;   // native (lane eye-calibration): uncorrected, for the calibration's run
    }
}

int xrGazeValid(const XrCtx* ctx) {
    return ctx != NULL ? ctx->gazeValid : -1;
}

// Reads every source: the triggers, the aim poses and where each ray lands
static void readSources(XrCtx* ctx, InputFrame* f) {
    int head = headPointing(ctx);
    int gazeSpace = head || ctx->aimSpaces[SRC_GAZE] != XR_NULL_HANDLE;
    rayRowBegin(ctx, f);
    readGazeValid(ctx);
    // Native (lane a11y-tab): the first gaze of the session, and the log line that says whether
    // one came; then the Eyes pointer: the gaze while it is tracked, the head's ray once it has
    // been lost for 200 ms, the gaze again after 300 ms tracked. A switch starts the smoothing
    // afresh, so the dot jumps rather than sweeping across.
    if (!ctx->gazeSeen || !ctx->gazeReported) {
        xrGazeWatch(ctx, f->now, ctx->sessionState == XR_SESSION_STATE_FOCUSED,
                    ctx->gazeReported ? 0 : gazeActionActive(ctx));
    }
    int eyesPoint = 0;
    if (head && ctx->pointerSource == POINTER_SOURCE_GAZE) {
        int switched = 0;
        eyesPoint = !gazeFallStep(&ctx->gazeFall, ctx->aimSpaces[SRC_GAZE] != XR_NULL_HANDLE ? ctx->gazeValid : -1,
                                  f->now, &switched);
        if (switched) {
            resetHeadPointFilter(ctx);
            ctx->eyesHoldValid = 0;
        }
    }
    else {
        gazeFallReset(&ctx->gazeFall);
    }
    // A controller that is the pad's points at nothing and presses nothing, so
    // it is never read here
    for (int h = 0; h < HAND_COUNT; h++) {
        ctx->aimSrc[h] = AIM_NONE;
        if (padHand(ctx, h)) {
            padHandAway(ctx, h);
            poseHoldReset(&ctx->aimHold[h]);
        }
    }
    // The eyes point and the hands only pinch, which is the rule while gaze
    // is on and no controller is in use
    int gazeMode = gazePointing(ctx) && gazeSpace;
    // The bridge still asks for the gaze, since it has to see the eyes come
    // back, but gives it nothing to point with
    int gazeWatch = gazeWanted(ctx) && gazeSpace;
    for (int h = 0; h <= SRC_GAZE; h++) {
        if (h < HAND_COUNT && padHand(ctx, h)) {
            continue;
        }
        if (h < HAND_COUNT) {
            f->grab[h] = seenGrip(ctx, h);
            f->stick[h] = seenStick(ctx, h);
            int wasDown = ctx->triggerDown[h];
            float value = seenTrigger(ctx, h);
            ctx->rayRow.hand[h].trigger = value;
            ctx->rayRow.hand[h].grip = f->grab[h];
            ctx->rayRow.hand[h].stick = f->stick[h];
            // The joints are read whatever is on the hand, since the ray and
            // the point a drag follows come out of them too
            readJoints(ctx, h, &f->xform, &f->headPose, f->headValid);
            if (ctx->profileKind[h] == PROFILE_CONTROLLER) {
                ctx->pinchDown[h] = 0;
                ctx->triggerDown[h] = pressHysteresis(value, wasDown, PRESS_ON, PRESS_OFF);
                // Native (owner's request): a pull on a key that sagged under
                // PRESS_ON and came back without letting go, for the click line
                if (!ctx->triggerDown[h]) {
                    ctx->kbTriggerSag[h] = 0;
                }
                else if (value < PRESS_ON) {
                    ctx->kbTriggerSag[h] = 1;
                }
                else if (ctx->kbTriggerSag[h]) {
                    ctx->kbTriggerSag[h] = 0;
                    if (ctx->kbOpen && ctx->kbHoverKey >= 0) {
                        ctx->kbDiagNearMiss++;
                    }
                }
            }
            else {
                // A hand's pinch comes from one source, the runtime's own
                // where it gives one, and is a press the frame it crosses.
                // Runtimes that offer nothing leave it at rest, which is what
                // a headset with nothing in its hands should report.
                int bound = (ctx->extHandClick && ctx->onExtHands[h])
                        || (ctx->msftHandClick && ctx->onMsftHands[h]);
                ctx->pinchSrc[h] = pinchSource(bound, ctx->handAim, ctx->jointTracking);
                ctx->pinchDown[h] = pinchStep(ctx->pinchSrc[h], ctx->onExtHands[h],
                                              ctx->pinchDown[h], value, ctx->aimPinch[h],
                                              ctx->tipsValid[h], ctx->tipGap[h]);
                ctx->triggerDown[h] = ctx->pinchDown[h];
                sayPinchSource(ctx, h);
            }
            ctx->triggerEdge[h] = ctx->triggerDown[h] && !wasDown;

            // Diagnostics only. A press held from a pinch reads zero here, so
            // a hand click shows as a hold that never leaves 0.00.
            ctx->triggerValue[h] = value;
            if (ctx->triggerEdge[h]) {
                ctx->triggerHoldMin[h] = value;
                ctx->triggerDipFrames[h] = 0;
                ctx->triggerRetaps[h] = 0;
                ctx->triggerDipping[h] = 0;
            }
            else if (ctx->triggerDown[h]) {
                if (value < ctx->triggerHoldMin[h]) {
                    ctx->triggerHoldMin[h] = value;
                }
                if (value < PRESS_ON) {
                    ctx->triggerDipFrames[h]++;
                    ctx->triggerDipping[h] = 1;
                }
                else if (ctx->triggerDipping[h]) {
                    ctx->triggerRetaps[h]++;
                    ctx->triggerDipping[h] = 0;
                }
            }
        }
        else if (!gazeWatch) {
            // No eyes, or a controller is doing the pointing: the gaze ray is
            // not built at all, so it hovers nothing and the pinch that stands
            // in for its button is left to the hands' own rays
            continue;
        }

        XrSpaceLocation loc = { XR_TYPE_SPACE_LOCATION };
        const XrSpaceLocationFlags needed = XR_SPACE_LOCATION_POSITION_VALID_BIT
                | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
        // Never the controller's on a hand: once the runtime has moved the
        // hand over, that can go on reporting a pose, fully valid, from
        // wherever the controller was put down
        int handActions = onHandActions(ctx, h);
        XrSpace space = handActions ? ctx->handAimSpaces[h] : ctx->aimSpaces[h];
        // Native (lane wave4-headinput, PLAN 6.5): head Point mode's ray is the view's own
        // (native, lane a11y-tab: the Eyes pointer's is the gaze while the eyes are tracked)
        if (h == SRC_GAZE && head) {
            space = eyesPoint ? ctx->aimSpaces[SRC_GAZE] : ctx->viewSpace;
        }
        // Native (lane ray-glitch): through the seam, and kept as the runtime
        // gave it for the recorder before the screen's frame moves it
        int found = space != XR_NULL_HANDLE
                && XR_SUCCEEDED(locateSpace(ctx, space, ctx->localSpace,
                                            ctx->predictedDisplayTime, &loc));
        // Native (lane eye-calibration): the eyes as the calibration in force corrects them, in the head's
        // frame, before anything smooths or holds them; nothing with none in force
        if (h == SRC_GAZE && found && space == ctx->aimSpaces[SRC_GAZE]
                && ctx->eyeCal.model != EYECAL_MODEL_NONE && f->xform.ok) {
            loc.pose.orientation = xrEyeCalCorrect(ctx, f->xform.head.orientation, loc.pose.orientation);
        }
        int active = 0;
        if (h < HAND_COUNT) {
            active = found && actionPoseActive(ctx, handActions ? ctx->handAimAction
                                                                : ctx->aimAction, h);
            RayLogHand* row = &ctx->rayRow.hand[h];
            row->ok = found;
            row->flags = found ? (unsigned)loc.locationFlags : 0u;
            row->active = active;
            row->pose = loc.pose;
        }
        XrPosef raw = loc.pose;
        int ok = found && intoFrame(&f->xform, &loc.pose);
        int located = ok && (loc.locationFlags & needed) == needed;
        if (h == SRC_GAZE) {
            // Tracked as well as valid. Untracked takes the not located path
            // below and leaves the gaze invalid for the frame.
            located = ok && gazeUsable((unsigned)loc.locationFlags);
            f->gazeAsked = 1;
            f->gazeUsable = located;
            // Native (lane a11y-tab): the Eyes pointer holds the last gaze through a blink,
            // until the fallback hands the pointer to the head
            if (eyesPoint) {
                if (located) {
                    ctx->eyesHold = raw;
                    ctx->eyesHoldValid = 1;
                }
                else if (ctx->eyesHoldValid) {
                    loc.pose = ctx->eyesHold;
                    located = intoFrame(&f->xform, &loc.pose);
                }
            }
        }
        else {
            // A hand the runtime has lost still reports a last known pose, and
            // taking that for a controller in use is what made the pointing
            // flap between it and the eyes
            ctx->aimTracked[h] = located && aimFullyTracked((unsigned)loc.locationFlags)
                    && active;
        }
        int fromJoints = 0;
        int held = 0;
        if (h < HAND_COUNT) {
            // Native (lane ray-glitch): the aim where it is placed, else the
            // ray out of the joints, but never on a controller's hand (H1)
            int src = aimFallbackFor(ctx->profileKind[h], located, ctx->handRayValid[h]);
            if (ctx->profileKind[h] == PROFILE_CONTROLLER) {
                // A controller's aim is drawn as it is only while it is
                // tracked by the rule its model goes by. Lost, valid or not,
                // its last tracked pose is held a moment and then the ray goes
                // with the model, rather than drawing SteamVR's extrapolation
                // and snapping back when tracking returns (H3).
                int live = src == AIM_POSE
                        && controllerPoseLive(active, (unsigned)loc.locationFlags);
                int state = poseHoldStep(&ctx->aimHold[h], live, f->now, POSE_HOLD_NS);
                src = state == POSE_LIVE ? AIM_POSE : (state == POSE_HELD ? AIM_HELD : AIM_NONE);
            }
            ctx->aimSrc[h] = src;
            if (src == AIM_NONE || src == AIM_HELD) {
                // Filtering across a tracking gap would sweep the ray in
                // from wherever the hand was last seen
                resetAimFilter(ctx, h);
            }
            if (src == AIM_NONE) {
                continue;
            }
            fromJoints = src == AIM_JOINTS;
            held = src == AIM_HELD;
            if (fromJoints) {
                // No controller and no pointer pose from the runtime, so the
                // ray built out of the joints stands in. This is what makes
                // hand pointing work on runtimes that refuse the hand profile.
                loc.pose = ctx->handRay[h];
            }
        }
        else if (!located) {
            if (head) {
                resetHeadPointFilter(ctx);
            }
            continue;
        }
        // The eyes are back but the bridge keeps the pointer with the hands
        // until the pinches let go, so the pose goes no further
        if (h == SRC_GAZE && !gazeMode) {
            continue;
        }
        // Hands and controllers go through the pose filter. Gaze does not:
        // eyes move in saccades and the cursor is already smoothed downstream.
        if (held) {
            f->aimPoses[h] = ctx->aimHold[h].pose;
        }
        else if (h < HAND_COUNT) {
            XrPosef filtered = loc.pose;
            filtered.position.x = euroFilter(&ctx->aimFilterPos[h][0], filtered.position.x,
                                             f->dt, ctx->aimMinCutoff, ctx->aimBeta);
            filtered.position.y = euroFilter(&ctx->aimFilterPos[h][1], filtered.position.y,
                                             f->dt, ctx->aimMinCutoff, ctx->aimBeta);
            filtered.position.z = euroFilter(&ctx->aimFilterPos[h][2], filtered.position.z,
                                             f->dt, ctx->aimMinCutoff, ctx->aimBeta);
            filtered.orientation = euroFilterQuat(&ctx->aimFilterRot[h], filtered.orientation,
                                                  f->dt, ctx->aimMinCutoff, ctx->aimBeta);
            f->aimPoses[h] = filtered;
            if (ctx->aimSrc[h] == AIM_POSE) {
                poseHoldKeep(&ctx->aimHold[h], filtered);
            }
        }
        else if (head) {
            // Native (lane wave4-headinput, PLAN 6.5): the head's ray is smoothed as a
            // controller's, since a head held still still trembles
            XrPosef filtered = loc.pose;
            filtered.position.x = euroFilter(&ctx->headPointFilterPos[0], filtered.position.x,
                                             f->dt, ctx->aimMinCutoff, ctx->aimBeta);
            filtered.position.y = euroFilter(&ctx->headPointFilterPos[1], filtered.position.y,
                                             f->dt, ctx->aimMinCutoff, ctx->aimBeta);
            filtered.position.z = euroFilter(&ctx->headPointFilterPos[2], filtered.position.z,
                                             f->dt, ctx->aimMinCutoff, ctx->aimBeta);
            // native (lane a11y-final): the eyes' direction steadied harder than the head's, so the
            // dot holds still through a fixation's jitter
            filtered.orientation = eyesPoint && h == SRC_GAZE
                    ? xrEyesSteady(ctx, filtered.orientation, f->dt)
                    : euroFilterQuat(&ctx->headPointFilterRot, filtered.orientation,
                                     f->dt, ctx->aimMinCutoff, ctx->aimBeta);
            f->aimPoses[h] = filtered;
        }
        else {
            f->aimPoses[h] = loc.pose;
        }
        f->aimValid[h] = 1;

        if (held) {
            // A held pose says nothing about how the hand moves, and the
            // first live one after it must not read as a jump
            ctx->poseSeen[h] = 0;
        }
        else if (ctx->poseSeen[h] && f->dt > 0.0f) {
            Vec3 now3 = { loc.pose.position.x, loc.pose.position.y, loc.pose.position.z };
            Vec3 was3 = { ctx->lastAim[h].position.x, ctx->lastAim[h].position.y,
                          ctx->lastAim[h].position.z };
            Vec3 step = vecSub(now3, was3);
            float speed = sqrtf(step.x * step.x + step.y * step.y + step.z * step.z) / f->dt;

            // Angle between the two orientations, from the dot product of the
            // quaternions, which is half the rotation
            XrQuaternionf a = loc.pose.orientation, b = ctx->lastAim[h].orientation;
            float dot = fabsf(a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w);
            if (dot > 1.0f) {
                dot = 1.0f;
            }
            float turn = 2.0f * acosf(dot) / f->dt;

            // Hands and eyes are never still, so their motion says nothing
            // about intent and the gate would just hold the pointer on forever.
            // A locked hand's is taken back out once the lock is applied.
            if (!ctx->usingHands[h] && h != SRC_GAZE
                    && (speed > POINTER_MOVE_SPEED || turn > POINTER_TURN_SPEED)) {
                f->moved = 1;
                f->handMoved[h] = 1;
            }
        }
        if (!held) {
            ctx->lastAim[h] = loc.pose;
            ctx->poseSeen[h] = 1;
        }

        // A tracked hand's ray is a guess drawn from the shoulder through the
        // knuckle, so left pointing while the eyes do it would claim every
        // press they aimed and drag whatever it lay across
        if (gazeMode && h < HAND_COUNT && (ctx->usingHands[h] || fromJoints || head)) {
            f->pinchOnly[h] = 1;
            continue;
        }
        hoverSource(ctx, f, h);
    }
}

// Puts the hand lock hint away, for good when asked, which Java stores so later
// sessions skip it
static void closeHandHint(XrCtx* ctx, InputFrame* f, int forGood, const char* by) {
    ctx->hintOpen = 0;
    ctx->hintHoverZone = HINT_ZONE_NONE;
    if (forGood) {
        f->out[IN_HINT] = 1.0f;
    }
    LOGEV("hand lock hint put away by %s, %s", by,
          forGood ? "not shown again" : "back next session");
}

// Locks the hands out or lets them back in, from the triple pinch
static void setHandsLocked(XrCtx* ctx, int locked, const char* from) {
    ctx->handsLocked = locked;
    LOGEV("hands %s by %s", locked ? "locked" : "unlocked", from);
    if (locked) {
        // Put the ray away and let go of anything held, so locking mid drag
        // does not leave the screen stuck to a hand or a button down on the
        // host
        ctx->pointerAwake = 0;
        ctx->buttonsDown = 0;
        ctx->stillFor = 0.0f;
        ctx->movingFor = 0.0f;
        if (ctx->grabMode != GRAB_NONE) {
            ctx->grabMode = GRAB_NONE;
            ctx->grabByGaze = 0;
            ctx->poseDirty = 1;
        }
    }
}

// The triple pinch, which is what turns the lock. Read before the lock is
// applied, since a locked hand has to be able to use it to get back, and off
// the press the pinch makes, whichever way the runtime reports it. The first
// two presses are left alone, so a click is never late; the third is held
// back from everything until it lets go, whichever way the lock went.
static void updateLockGesture(XrCtx* ctx, InputFrame* f) {
    for (int h = 0; h < HAND_COUNT; h++) {
        if (!ctx->handsEnabled || ctx->profileKind[h] == PROFILE_CONTROLLER) {
            triplePinchReset(&ctx->triplePinch[h]);
            continue;
        }
        if (triplePinchStep(&ctx->triplePinch[h], ctx->triggerDown[h], f->now)) {
            // Trying what the hint says puts the hint away too
            if (ctx->hintOpen && ctx->hintKind == HINT_KIND_HANDS) {
                closeHandHint(ctx, f, 0, "the triple pinch");
            }
            setHandsLocked(ctx, !ctx->handsLocked, "the triple pinch");
            // Nothing in view moves when a gesture locks the hands, so the
            // toast says so
            noticePush(&ctx->notices, ctx->handsLocked ? TOAST_HANDS_LOCKED
                                                       : TOAST_HANDS_UNLOCKED, 0);
        }
        if (triplePinchHeld(&ctx->triplePinch[h])) {
            ctx->triggerDown[h] = 0;
            ctx->triggerEdge[h] = 0;
        }
    }
}

// Keeps locked hands off everything, and gives gaze the pinch it clicks with
static void applyHandLock(XrCtx* ctx, InputFrame* f) {
    // Locked hands reach nothing. Everything is dropped at once, the aim as
    // well as the pinch, so there is no ray to chase, no click to land and no
    // grab to start, and their movement wakes nothing either. Every hand
    // that is not a controller, the test the triple pinch reads by, so a
    // hand pinching off the joints or the aim flag is locked as surely as
    // one on a hand profile. The triple pinch is read before this, so it
    // still gets them back. Controllers are untouched: they never had the
    // problem.
    int locked = 0;
    for (int h = 0; h < HAND_COUNT; h++) {
        if (!ctx->handsLocked || ctx->profileKind[h] == PROFILE_CONTROLLER) {
            continue;
        }
        f->hovers[h] = HOVER_NONE;
        f->aimValid[h] = 0;
        f->handMoved[h] = 0;
        ctx->triggerDown[h] = 0;
        ctx->triggerEdge[h] = 0;
        locked = 1;
    }
    // Movement is only ever a hand's, so what is left of it is the hands
    // still free
    if (locked) {
        f->moved = f->handMoved[HAND_LEFT] || f->handMoved[HAND_RIGHT];
    }

    gazeTrigger(ctx, f);
}

// Whether a button is down on this controller. Each is read on this hand's
// own path, since a press on the other controller says nothing about this one.
// Native (lane ray-glitch): the buttons read as RAYLOG_BTN_ bits, which the
// recorder keeps for the frame.
static int controllerPressed(XrCtx* ctx, const InputFrame* f, int h) {
    unsigned buttons = (actionBool(ctx, ctx->rightClickAction, h) ? RAYLOG_BTN_RIGHT_CLICK : 0u)
            | (actionBool(ctx, ctx->middleClickAction, h) ? RAYLOG_BTN_MIDDLE_CLICK : 0u)
            | (seenStickClick(ctx, h) ? RAYLOG_BTN_STICK_CLICK : 0u);
    ctx->rayRow.hand[h].buttons = buttons;
    return ctx->triggerDown[h] || f->grab[h] > PRESS_ON || stickPushed(f->stick[h])
            || buttons != 0;
}

// The pointer's clock again, one per controller. The shared one is held on by
// the other hand and the eyes, so on its own it never retires a controller
// that was put down, and while the eyes point a controller has to be awake on
// this one to take the pointer off them.
static void updateControllerClocks(XrCtx* ctx, InputFrame* f) {
    int eyesPoint = ctx->eyeGaze && ctx->gazeEnabled;
    int swallowed = 0;
    for (int h = 0; h < HAND_COUNT; h++) {
        // The pad's controllers are never in use as pointers, so the eyes keep
        // the pointer however the buttons are pressed
        // Native (lane wave4-headinput, PLAN 6.5): with the head pointing a controller is
        // only a clicker, and a press must never be spent waking it
        if (ctx->profileKind[h] != PROFILE_CONTROLLER || padHand(ctx, h) || headPointing(ctx)) {
            controllerClockReset(&ctx->aimClock[h]);
            continue;
        }
        // Where the eyes point, movement alone never wakes a controller: one
        // lying on a lap and nudged took the pointing off them for five
        // seconds at a time, often with its ray on nothing
        int pressWakes = eyesPoint;
        int pressed = pressWakes && controllerPressed(ctx, f, h);
        int holding = ctx->triggerDown[h] || stickPushed(f->stick[h]);
        int swallow = 0;
        int event = controllerClockStep(&ctx->aimClock[h], f->dt, f->handMoved[h], pressed,
                                        holding, ctx->triggerDown[h], pressWakes,
                                        sleepOn(ctx), ctx->pointerWake,
                                        ctx->pointerSleep, &swallow);
        if (event == CLOCK_PRESSED || event == CLOCK_PICKED_UP) {
            LOGI("controller %d %s, its ray is back", h,
                 event == CLOCK_PRESSED ? "pressed" : "picked up");
            // The shared pointer comes with it, or nothing would hover
            ctx->pointerAwake = 1;
            ctx->stillFor = 0.0f;
        }
        else if (event == CLOCK_PUT_DOWN) {
            LOGI("controller %d put down, its ray is gone", h);
        }
        // The press that woke it is held back for as long as it is held: its
        // ray was hidden, so there was nothing to aim it with
        if (swallow) {
            ctx->triggerDown[h] = 0;
            ctx->triggerEdge[h] = 0;
            swallowed = 1;
        }
    }
    // The eyes were already handed whatever trigger was down, so one held
    // back here has to come off them too
    if (swallowed && ctx->usingHands[SRC_GAZE]) {
        gazeTrigger(ctx, f);
    }
}

// Wakes the pointer on a pinch or a deliberate move and retires it once the
// controller has been still a while
static void updatePointerWake(XrCtx* ctx, InputFrame* f) {
    // A pinch is what a hand has instead of deliberate movement: it turns the
    // pointer on, and keeps it on for as long as pinches keep arriving. The
    // one that does the waking is swallowed rather than passed on as a click,
    // since the user was reaching for the pointer and not for the screen.
    for (int h = 0; h < SRC_COUNT; h++) {
        if (!ctx->usingHands[h]) {
            ctx->pinchSwallowed[h] = 0;
            continue;
        }
        if (ctx->triggerDown[h]) {
            f->pinching = 1;
            if (!ctx->pointerAwake) {
                ctx->pointerAwake = 1;
                ctx->pinchSwallowed[h] = 1;
            }
        }
        else {
            ctx->pinchSwallowed[h] = 0;
        }
        if (ctx->pinchSwallowed[h]) {
            ctx->triggerDown[h] = 0;
            ctx->triggerEdge[h] = 0;
        }
    }

    // A press taken by the grid, the panel or the keyboard stays taken for as
    // long as it is held, and letting go is what hands the trigger back
    for (int h = 0; h < SRC_COUNT; h++) {
        if (!ctx->triggerDown[h]) {
            ctx->triggerSwallowed[h] = 0;
        }
    }

    // The thumbstick is as deliberate as a pinch: a controller held still
    // while a long page scrolled used to be retired mid scroll, and the stick
    // did nothing until it was waved about. A push wakes the pointer at once
    // and holds it up for the usual time after the last one.
    int stick = stickPushed(f->stick[HAND_LEFT]) || stickPushed(f->stick[HAND_RIGHT]);
    if (stick) {
        ctx->pointerAwake = 1;
    }

    // Deliberate movement wakes the pointer, a controller put down retires it
    if (f->pinching || stick) {
        // Only the pinch clock matters while hands are in charge
        ctx->stillFor = 0.0f;
        ctx->movingFor = 0.0f;
    }
    else if (f->moved) {
        ctx->movingFor += f->dt;
        ctx->stillFor = 0.0f;
        if (ctx->movingFor >= ctx->pointerWake) {
            ctx->pointerAwake = 1;
        }
    }
    else {
        ctx->stillFor += f->dt;
        ctx->movingFor = 0.0f;
        if (ctx->stillFor >= ctx->pointerSleep) {
            ctx->pointerAwake = 0;
        }
    }

    // With the pause switched off a controller in the hand keeps the pointer
    // up however still it is held, so the stick and the trigger always work.
    // Hands keep their own rule, since a resting hand points at the screen.
    if (!sleepOn(ctx) && (ctx->profileKind[HAND_LEFT] == PROFILE_CONTROLLER
                          || ctx->profileKind[HAND_RIGHT] == PROFILE_CONTROLLER)) {
        ctx->pointerAwake = 1;
        ctx->stillFor = 0.0f;
    }
    // Native (lane wave4-headinput, PLAN 6.5): the head is always in use
    if (headPointing(ctx)) {
        ctx->pointerAwake = 1;
        ctx->stillFor = 0.0f;
    }
    // Native (lane deck-160): and a ray on the PC Keys sheet on the wrist is, in either mode, or in gamepad mode
    // on the one left open (which a controller lying in the lap may point at like any panel)
    int onKeys = 0;
    for (int h = 0; h < HAND_COUNT; h++) {
        onKeys |= (f->hovers[h] == HOVER_WRISTKEYS && (ctx->pcKeysPosition == PC_KEYS_WRIST || controllersAway(ctx))) << h;
    }
    if (onKeys) {
        ctx->pointerAwake = 1;
        ctx->stillFor = 0.0f;
    }
    // Native (lane wave2b-padmouse): with pad_arbitration = sleep a physical
    // pad in use rests the Frame controllers' pointer
    if (gamepadsFrameControllersAsleep()) {
        ctx->pointerAwake = 0;
    }

    // The hand lock hint and the Ko-fi sheet wait on a press, so the pointer
    // stays up under them. Retiring there would cost the press that puts one
    // away as a waking pinch.
    if (ctx->hintOpen || ctx->kofiOpen || ctx->hostOpen) {
        ctx->pointerAwake = 1;
        ctx->stillFor = 0.0f;
    }

    updateControllerClocks(ctx, f);
    for (int h = 0; h < HAND_COUNT; h++) {
        if ((onKeys & (1 << h)) && ctx->pointerAwake) {
            ctx->aimClock[h].awake = 1;   // native (lane deck-160)
            ctx->aimClock[h].stillFor = 0.0f;
        }
    }
}

// The panel that is up and takes every ray, by its hover, and where it stands: HOVER_NONE for none.
// (The keyboard is not one: the picture stays reachable round it.)
static int modalPanel(XrCtx* ctx, XrPosef* pose, float* w, float* h) {
    memset(pose, 0, sizeof(*pose));
    *w = *h = 0.0f;
    if (ctx->pickerOpen) {
        *pose = pickerPose(ctx, w, h);
        return HOVER_PICKER;
    }
    if (ctx->cogOpen) {
        *pose = ctx->cogPose;
        *w = ctx->cogW;
        *h = ctx->cogH;
        return HOVER_COGPANEL;
    }
    if (ctx->exitConfirmOpen) {
        *pose = ctx->exitPose;
        *w = ctx->exitW;
        *h = ctx->exitH;
        return HOVER_EXITPROMPT;
    }
    if (ctx->stereoPickOpen) {
        *pose = ctx->stereoPickPose;
        *w = ctx->stereoPickW;
        *h = ctx->stereoPickH;
        return HOVER_STEREOPICK;
    }
    if (ctx->reportOpen) {
        *pose = ctx->reportPose;
        *w = ctx->reportW;
        *h = ctx->reportH;
        return HOVER_REPORT;
    }
    if (ctx->hintOpen) {
        *pose = ctx->hintPose;
        *w = ctx->hintW;
        *h = ctx->hintH;
        return HOVER_HINT;
    }
    if (ctx->kofiOpen) {
        *pose = ctx->kofiPose;
        *w = ctx->kofiW;
        *h = ctx->kofiH;
        return HOVER_KOFI;
    }
    if (ctx->hostOpen) {
        *pose = ctx->hostPose;
        *w = ctx->hostW;
        *h = ctx->hostH;
        return HOVER_HOST;
    }
    return HOVER_NONE;
}

// Whether a source's ray lands on a panel
static int onPanelAt(const InputFrame* f, int src, XrPosef pose, float w, float h) {
    float u, v;
    return f->aimValid[src] && screenProject(f->aimPoses[src], pose, w, h, 0.0f, 0, &u, &v)
            && u >= 0.0f && u <= 1.0f && v >= 0.0f && v <= 1.0f;
}

// How long after its last key a hand still counts as typing, for the pointer
#define KB_TYPING_NS 1000000000LL
// How long a key pressed waits for its turn to go to the host
#define KB_WAIT_NS 250000000LL

// Whether a source's ray is on the keyboard, and not on the report sheet over it
static int onKeys(XrCtx* ctx, const InputFrame* f, int h) {
    return ctx->kbOpen && f->hovers[h] == HOVER_KBPANEL
            && !(ctx->reportOpen && onPanelAt(f, h, ctx->reportPose, ctx->reportW, ctx->reportH));
}

// Native (lane onehand-160): [vr] point_hand's frame (xr_onehand.h), before the pointing source is picked.
// It holds on the PC's picture only: with a panel or a keyboard of ours up, or anything else that already
// says who points, both controllers are as with Either.
static void oneHandFrame(XrCtx* ctx, InputFrame* f) {
    int point = ctx->pointHand == POINT_HAND_LEFT ? HAND_LEFT : HAND_RIGHT;
    int other = HAND_LEFT + HAND_RIGHT - point;
    OneHandGate g = {
        .setting = ctx->pointHand,
        .apply = !controllersAway(ctx) && !ctx->motion.on && !headPointing(ctx) && ctx->streaming
                && ctx->launcher == LAUNCHER_NONE && !panelUp(ctx) && !xrEyeCalUp(ctx) && !xrSteamKbUp(ctx)
                // (what the other one is still carrying is let go of first)
                && !(ctx->grabMode != GRAB_NONE && ctx->grabHand == other),
        .dt = f->dt,
    };
    if (ctx->pointHand != POINT_HAND_EITHER) {
        for (int h = 0; h < HAND_COUNT; h++) {
            // The keys hand needs no tracking: in a lap it stays keys and never turns into a second mouse
            g.there[h] = (h != point || f->aimValid[h]) && ctx->profileKind[h] == PROFILE_CONTROLLER
                    && !ctx->steam.hand[h].on;
        }
        g.moved = f->handMoved[point] || ctx->triggerDown[point] || controllerPressed(ctx, f, point)
                || stickPushed(f->stick[point]);
        g.press = f->aimValid[other] && ctx->triggerEdge[other] && f->hovers[other] != HOVER_WRISTKEYS;
        // (last frame's buttons, so the one that lets go still sends where it is)
        g.hold = ctx->oneHandKeys == 0 && ctx->lastHand == other && ctx->buttonsDown != 0;
    }
    OneHandOut o = oneHandStep(&ctx->oneHand, &g);
    if (o.off + 1 != ctx->oneHandOff) {
        LOGI("pointing controller: %s", o.off < 0 ? "either" : o.off == HAND_LEFT ? "right" : "left");
    }
    ctx->oneHandKeys = o.keys + 1;
    ctx->oneHandOff = o.off + 1;
    if (o.woke) {
        swallowTrigger(ctx, other);
        ctx->triggerEdge[other] = 0;
    }
    if (o.off < 0) {
        return;
    }
    if (f->hovers[o.off] != HOVER_WRISTKEYS) {
        f->hovers[o.off] = HOVER_NONE;
        f->onStats[o.off] = 0;
    }
    // The pointer is with the one that has a ray from this frame on
    if (ctx->pick.has && ctx->pick.prev == o.off) {
        ctx->pick.prev = HAND_LEFT + HAND_RIGHT - o.off;
    }
}

// Chooses the source doing the pointing, and what it is over
static void pickPointingSource(XrCtx* ctx, InputFrame* f) {
    // The hand holding the trigger wins, so a drag is never stolen by the other
    // one drifting across the screen. Right hand otherwise.
    static const int order[SRC_MOUSE] = { HAND_RIGHT, HAND_LEFT, SRC_GAZE };

    // While the eyes point, a controller has to be in use to take the pointer
    // off them. One put down goes on reporting a pose, and lying with its ray
    // across a button it lit the button and ate every pinch aimed elsewhere.
    if (gazePointing(ctx)) {
        for (int h = 0; h < HAND_COUNT; h++) {
            if (headPointing(ctx) || !handInUse(ctx, h)) {
                f->hovers[h] = HOVER_NONE;
            }
        }
    }

    // Native (lane ray-glitch, H2): the source that pointed last keeps the
    // pointer while its ray is on something, and for a moment after it slips
    // off; another takes it on a press, or once awake on its own clock. A
    // controller lying in a lap is asleep, so its ray lying across the picture
    // or the bar no longer takes the pointer and the beam out of the lap.
    // A hand on something still beats one merely near it, so a controller
    // resting in the margin never takes the pointer off the one being aimed.
    // With a panel up the ray belongs to it, so what counts is whose is on the panel, not what lies
    // behind it. (Each panel used to take the first source on it, the left hand's before the right's:
    // with both hands up the pointer went to the left whenever its ray crossed the panel and back
    // when it left, and the free beam went by hovers behind the panel.)
    XrPosef panelPose;
    float panelW, panelH;
    int panel = modalPanel(ctx, &panelPose, &panelW, &panelH);
    PickIn* in = &f->pick;
    memset(in, 0, sizeof(*in));
    in->count = SRC_MOUSE;
    for (int i = 0; i < SRC_MOUSE; i++) {
        int h = order[i];
        in->order[i] = h;
        in->hover[h] = f->hovers[h] == HOVER_NONE ? PICK_OFF
                // Native (lane pass-160): a hand resting over the passthrough window takes nothing from the other
                : (f->hovers[h] == HOVER_HALO || f->hovers[h] == HOVER_PASSWIN ? PICK_NEAR : PICK_ON);
        in->valid[h] = f->aimValid[h];
        // The hand holding the 3D button keeps the pointer too
        in->holds[h] = (f->hovers[h] == HOVER_SCREEN && ctx->triggerDown[h])
                || (f->hovers[h] != HOVER_NONE && ctx->stereoHold.on && ctx->stereoHold.src == h);
        if (panel != HOVER_NONE) {
            // The report sheet has the keyboard under it
            int on = canPoint(ctx, f, h)
                    && (onPanelAt(f, h, panelPose, panelW, panelH)
                        || (panel == HOVER_REPORT && ctx->kbOpen
                            && (f->hovers[h] == HOVER_KBPANEL || f->hovers[h] == HOVER_KBBAR)));
            in->hover[h] = on ? PICK_ON : PICK_OFF;
            // A slider keeps the hand on it, wherever its ray goes
            in->holds[h] = panel == HOVER_COGPANEL && ctx->cogDragSlider >= 0 && ctx->cogDragHand == h;
        }
        // (Not while something is carried: that is the other hand's, and nothing is pressed in it)
        in->edge[h] = ctx->triggerEdge[h] && ctx->grabMode == GRAB_NONE;
        // Native (lane pass-160): but its grip going down on the window, which takes it, does (applyGrab reads the
        // grips after this), and it keeps the pointer while it carries it
        if (h < HAND_COUNT && f->hovers[h] == HOVER_PASSWIN && panel == HOVER_NONE) {
            int takes = ctx->grabMode == GRAB_NONE && f->grab[h] > PRESS_ON && !ctx->grabDown[h];
            if (takes || (ctx->grabMode == GRAB_PASSMOVE && ctx->grabHand == h)) in->hover[h] = PICK_ON;
            in->edge[h] |= takes;
        }
        // Native (lane deck-160): the ray on the PC Keys sheet on the wrist has the pointer, as on a panel,
        // but for what another hand holds. (Its press is not an edge to anything else: wristKeysClaim.)
        int presser = keysPresser(ctx);
        if (presser >= 0 && f->hovers[presser] == HOVER_WRISTKEYS) {
            if (h == presser) in->edge[h] = ctx->triggerDown[h] && ctx->grabMode == GRAB_NONE;
            else if (!in->holds[h]) in->hover[h] = PICK_OFF;
        }
        else if (f->hovers[h] == HOVER_WRISTKEYS && panel == HOVER_NONE) {
            // (lane pckeys-160) On the one left open a press takes the pointer, as on the picture beside it
            in->edge[h] = ctx->triggerDown[h] && !ctx->keysPress[h].down && ctx->grabMode == GRAB_NONE;
        }
        if (h < HAND_COUNT && ctx->profileKind[h] == PROFILE_CONTROLLER) {
            in->awake[h] = ctx->aimClock[h].awake;
            in->pressed[h] = controllerPressed(ctx, f, h);
        }
        else {
            // Hands and eyes have no rest clock of their own
            in->awake[h] = 1;
            in->pressed[h] = ctx->triggerDown[h];
        }
    }
    // Native (1.6.0): with both hands typing, a press on a key is typed where
    // it is (typeKeys) and takes no pointer from the hand that typed a moment
    // ago, or the beam would jump from hand to hand with every key. Once that
    // one has rested, a press brings the pointer over as anywhere else.
    int typing = ctx->pick.has ? ctx->pick.prev : -1;
    if (typing >= 0 && typing < HAND_COUNT && in->hover[typing] == PICK_ON && onKeys(ctx, f, typing)
            && ctx->kbTypedNs[typing] != 0 && f->now - ctx->kbTypedNs[typing] < KB_TYPING_NS) {
        for (int h = 0; h < in->count; h++) {
            if (h != typing && onKeys(ctx, f, h)) {
                in->edge[h] = in->pressed[h] = in->awake[h] = 0;
            }
        }
    }
    if (ctx->mouse.points) {
        // Native (lane laser-mouse): the free mouse is the source, on something or not; the pick is
        // left as it was for when it rests. (A gamepad in use rests the controllers alone.)
        ctx->pointerAwake = 1;
        f->hand = f->picked = SRC_MOUSE;
        f->hover = f->hovers[SRC_MOUSE];
        ctx->hoverCorner = f->hover == HOVER_CORNER ? f->corners[SRC_MOUSE] : ctx->hoverCorner;
        return;
    }
    f->hand = pickHand(&ctx->pick, in, f->now, PICK_HOLD_NS);

    if (!ctx->pointerAwake && ctx->grabMode == GRAB_NONE) {
        f->hand = -1;
        for (int h = 0; h < SRC_COUNT; h++) {
            f->hovers[h] = HOVER_NONE;
        }
    }

    f->picked = f->hand;
    f->hover = f->hand >= 0 ? f->hovers[f->hand] : HOVER_NONE;
    if (f->hover == HOVER_CORNER) {
        ctx->hoverCorner = f->corners[f->hand];
    }
}

// Native (lane ray-glitch, H2): whose ray runs free into the room while no
// source is on anything. The one that pointed last, not the right hand first:
// that drew a near vertical beam out of a controller lying in the lap
// whenever the left one aimed past the picture. Never a hand that only
// pinches, nor a controller lying down while the eyes point (canPoint).
static int freeBeamHand(XrCtx* ctx, const InputFrame* f) {
    int able[SRC_COUNT] = { 0 };
    for (int h = 0; h < HAND_COUNT; h++) {
        able[h] = canPoint(ctx, f, h);
    }
    return pickFreeHand(&ctx->pick, &f->pick, able);
}

// The hand whose ray is drawn this frame, for the recorder: the pointing one,
// or the free beam's
static int rayHandOf(XrCtx* ctx, const InputFrame* f) {
    if (f->hand >= 0) {
        return f->hand < HAND_COUNT ? f->hand : -1;
    }
    if (!ctx->pointerAwake || !f->headValid) {
        return -1;
    }
    return freeBeamHand(ctx, f);
}

static const char* aimSrcName(int src) {
    switch (src) {
        case AIM_POSE: return "aim";
        case AIM_JOINTS: return "joints";
        case AIM_HELD: return "held";
        default: return "none";
    }
}

// One more of the recorder's log lines, at most RAY_LOG_PER_SEC a second
static int rayLogAllowed(XrCtx* ctx, int64_t now) {
    if (now - ctx->rayLogWindowNs >= 1000000000LL) {
        if (ctx->rayLogDropped > 0) {
            LOGI("ray debug: %d lines held back in the last second", ctx->rayLogDropped);
        }
        ctx->rayLogWindowNs = now;
        ctx->rayLogLines = 0;
        ctx->rayLogDropped = 0;
    }
    if (ctx->rayLogLines >= RAY_LOG_PER_SEC) {
        ctx->rayLogDropped++;
        return 0;
    }
    ctx->rayLogLines++;
    return 1;
}

// Native (lane ray-glitch): the recorder's row finished once the pointing
// source is picked, its log lines, and the row onto the CSV
static void rayRowEnd(XrCtx* ctx, const InputFrame* f) {
    RayLogRow* r = &ctx->rayRow;
    for (int h = 0; h < HAND_COUNT; h++) {
        r->hand[h].kind = ctx->profileKind[h];
        r->hand[h].src = ctx->aimSrc[h];
        r->hand[h].awake = ctx->aimClock[h].awake;
    }
    r->pointer = ctx->pointerAwake;
    r->chosen = f->hand;
    r->ray = rayHandOf(ctx, f);
    r->hover = f->hover;
    if (!ctx->rayDebug) {
        return;
    }

    for (int h = 0; h < HAND_COUNT; h++) {
        const RayLogHand* p = &r->hand[h];
        // How far the drawn ray points up or down, which is what a ray gone
        // vertical shows as
        float pitch = 0.0f;
        if (f->aimValid[h]) {
            Vec3 forward = { 0.0f, 0.0f, -1.0f };
            Vec3 d = quatRotate(f->aimPoses[h].orientation, forward);
            float y = d.y > 1.0f ? 1.0f : (d.y < -1.0f ? -1.0f : d.y);
            pitch = asinf(y) * 180.0f / (float)M_PI;
        }
        int steep = f->aimValid[h] && fabsf(pitch) > 80.0f;
        if (p->flags == ctx->raySaidFlags[h] && p->src == ctx->raySaidSrc[h]
                && steep == ctx->raySaidSteep[h]) {
            continue;
        }
        if (!rayLogAllowed(ctx, f->now)) {
            continue;
        }
        ctx->raySaidFlags[h] = p->flags;
        ctx->raySaidSrc[h] = p->src;
        ctx->raySaidSteep[h] = steep;
        LOGI("ray debug: t_ns %lld hand %d kind %d ok %d flags 0x%x active %d joints %d "
             "ray from %s pitch %.0f quat %.3f %.3f %.3f %.3f", (long long)r->t, h, p->kind,
             p->ok, p->flags, p->active, p->joints, aimSrcName(p->src), pitch,
             p->pose.orientation.x, p->pose.orientation.y, p->pose.orientation.z,
             p->pose.orientation.w);
    }
    if (r->chosen != ctx->raySaidHand && rayLogAllowed(ctx, f->now)) {
        ctx->raySaidHand = r->chosen;
        LOGI("ray debug: t_ns %lld pointing %d, ray drawn from %d, hovers left %d right %d "
             "gaze %d, awake left %d right %d, pointer %d", (long long)r->t, r->chosen, r->ray,
             f->hovers[HAND_LEFT], f->hovers[HAND_RIGHT], f->hovers[SRC_GAZE],
             r->hand[HAND_LEFT].awake, r->hand[HAND_RIGHT].awake, r->pointer);
    }

    if (ctx->rayFile == NULL || ctx->rayBytes > RAY_FILE_MAX_BYTES) {
        return;
    }
    char line[1024];
    int n = rayLogFormat(r, line, sizeof(line));
    if (n > 0) {
        fprintf(ctx->rayFile, "%s\n", line);
        ctx->rayBytes += n + 1;
        if (ctx->rayBytes > RAY_FILE_MAX_BYTES) {
            LOGW("ray debug: the CSV reached %ld MB, no more rows",
                 RAY_FILE_MAX_BYTES / (1024L * 1024L));
            rayDebugFlush(ctx, NULL);
        }
    }
    if (f->now - ctx->rayFlushNs >= RAY_FLUSH_NS) {
        ctx->rayFlushNs = f->now;
        rayDebugFlush(ctx, NULL);
    }
}

// Puts every button and hover mark back to rest, for this frame to relight
// whichever the ray is on
static void clearHotState(XrCtx* ctx) {
    ctx->pickerHover = -1;
    ctx->envButtonHot = 0;
    ctx->cogButtonHot = 0;
    ctx->cogHoverSlider = -1;
    ctx->cogHoverCell = -1;
    ctx->cogHoverStep = 0;
    ctx->pickerPick = -1;
    ctx->kbButtonHot = 0;
    ctx->kbHoverKey = -1;
    ctx->kbKeyDown = 0;
    ctx->exitButtonHot = 0;
    ctx->exitHoverZone = EXIT_ZONE_NONE;
    ctx->stereoButtonHot = 0;
    ctx->rayButtonHot = 0;
    ctx->aimButtonHot = 0;
    ctx->padButtonHot = 0;
    ctx->hostButtonHot = 0;
    ctx->reportHoverZone = REPORT_ZONE_NONE;
    ctx->cogReportHot = 0;
    ctx->cogKofiHot = 0;
    ctx->cogFeatureHot = 0;
    ctx->cogQueueHot = 0;
}

// The picker is modal: while it is open the ray belongs to it and nothing
// reaches the picture behind
static void updatePicker(XrCtx* ctx, InputFrame* f) {
    f->hover = HOVER_PICKER;
    // Anything the hands were pointing at before belongs to the screen,
    // and reading those coordinates as grid coordinates would land the
    // ray somewhere it never was
    f->hand = -1;
    float pickW, pickH;
    XrPosef pose = pickerPose(ctx, &pickW, &pickH);
    for (int h = 0; h < SRC_COUNT; h++) {
        float pu, pv;
        if (!panelTakes(ctx, f, h)) {
            continue;
        }
        if (!screenProject(f->aimPoses[h], pose, pickW, pickH, 0.0f, 0, &pu, &pv)) {
            continue;
        }
        if (pu < 0.0f || pu > 1.0f || pv < 0.0f || pv > 1.0f) {
            continue;
        }
        // Each band is a header strip over a row of cells. The strip is a
        // label and nothing else, so pointing at one is pointing at
        // nothing and a press there closes the grid like a press outside.
        int band = (int)(pv * PICKER_ROWS);
        if (band >= PICKER_ROWS) band = PICKER_ROWS - 1;
        float inBand = pv * PICKER_TEX_H - band * PICKER_BAND_PX;
        if (inBand < PICKER_HEADER_PX) {
            continue;
        }
        int col = (int)(pu * PICKER_COLS);
        if (col >= PICKER_COLS) col = PICKER_COLS - 1;
        // The grid is drawn full whatever shipped, so a cell past the last
        // real one is a blank tile: pointing at nothing, like a header strip
        int cell = band * PICKER_COLS + col;
        if (cell >= ctx->pickerCells) {
            continue;
        }
        ctx->pickerHover = cell;
        f->hand = h;
        f->hitU[h] = pu;
        f->hitV[h] = pv;

        if (ctx->triggerEdge[h]) {
            ctx->pickerPick = ctx->pickerHover;
            ctx->pickerOpen = 0;
            ctx->clickPending = 1;
            swallowTrigger(ctx, h);
        }
        break;
    }

    // A press that lands on no cell, whether on a header strip or nowhere
    // near the grid at all, closes it
    if (ctx->pickerOpen && ctx->pickerHover < 0) {
        for (int h = 0; h < SRC_COUNT; h++) {
            if (ctx->triggerEdge[h]) {
                ctx->pickerOpen = 0;
                swallowTrigger(ctx, h);
            }
        }
    }
}

// Puts the settings panel away for the report sheet, with the keyboard up
// under it on its letters and nothing held. The sheet shows once Java has
// drawn it for this opening, which the event says to do.
static void openReport(XrCtx* ctx, InputFrame* f) {
    ctx->cogOpen = 0;
    ctx->reportOpen = 1;
    ctx->reportFace = REPORT_FACE_COMPOSE;   // native (lane sentry-reports): the kind is the opener's
    ctx->reportReady = 0;
    ctx->reportSendReady = 0;
    ctx->reportHoverZone = REPORT_ZONE_NONE;
    ctx->reportPose = reportSheetPose(ctx, &ctx->reportW, &ctx->reportH);
    ctx->kbOpen = 1;
    ctx->kbState = KB_STATE_LOWER;
    ctx->kbMods = 0;
    kbHoldInit(&ctx->kbHold);
    kbPlace(ctx);
    f->out[IN_REPORT] = (float)REPORT_OPENED;
    LOGEV("report sheet open");
    // Native (lane ray-glitch): the recorder's CSV complete up to here, and the
    // moment marked in the log, so a glitch just seen is easy to find
    rayDebugFlush(ctx, "report sheet opened");
}

// A press on a key: the sheet it leaves showing and what it types, one key a
// frame, which is as fast as anyone presses them. Into the report sheet
// nothing is held, since nothing there would act on Ctrl, Alt or Win and the
// host must not be left holding one.
static void pressKey(XrCtx* ctx, InputFrame* f, int key, int intoReport, int h) {
    ctx->kbDiagKeys++;   // native (owner's request): for the click line
    // Native: a Full keyboard key, or the key that flips the layout
    if (xrKeyboardPress(ctx, f->out, key, h, f->now)) {
        return;
    }
    int code = ctx->kbCodes[ctx->kbState][key];
    KbPress press = kbPress(ctx->kbState, intoReport ? 0 : ctx->kbMods, code);
    if (intoReport) {
        press.mods = 0;
        press.codeMods = 0;
    }
    if (press.code > 0) {
        xrKeyboardType(ctx, f->out, press.code, press.codeMods);
    }
    if (press.mods != ctx->kbMods) {
        LOGI("keyboard modifiers %d -> %d%s", ctx->kbMods, press.mods,
             press.code > 0 ? ", let go after the key" : "");
    }
    ctx->kbState = press.sheet;
    ctx->kbMods = press.mods;
    if (press.hide) {
        ctx->kbOpen = 0;
        LOGI("keyboard closed");
    }
}

// Native (1.6.0), after Moonlight XR's typeWithHands: every source that may
// point types with its own ray, whichever the pointer is with. The press is the
// key's until it is let go, so a trigger held on one never clicks the PC from
// where the other hand points. One key goes to the host a frame: a press that
// finds the slot taken, or its hand's last key not up yet, waits for the next.
// The eyes type only while the pointer is theirs, and then alone: either
// hand's press is theirs as well.
static void typeKeys(XrCtx* ctx, InputFrame* f, int intoReport) {
    for (int h = 0; h < SRC_COUNT; h++) {
        if (f->now - ctx->kbTypedNs[h] > KB_WAIT_NS) {
            ctx->kbWait[h] = 0;   // something else was up in the meantime
        }
        ctx->kbTypes[h] = ctx->kbTypes[h] && ctx->triggerDown[h];
        // (While something is carried the other hand presses nothing)
        if (ctx->triggerEdge[h] && canPoint(ctx, f, h) && onKeys(ctx, f, h)
                && (h == f->hand || (h != SRC_GAZE && f->hand != SRC_GAZE && ctx->grabMode == GRAB_NONE))) {
            int key = kbKeyAt(ctx, f->hitU[h], f->hitV[h]);
            if (key >= 0) {
                ctx->kbWait[h] = key + 1;
                ctx->kbTypes[h] = 1;
                swallowTrigger(ctx, h);
            }
        }
        if (ctx->kbTypes[h]) {
            ctx->kbTypedNs[h] = f->now;
        }
        ctx->kbAt[h] = h == ctx->kbHold.rowSrc && onKeys(ctx, f, h) ? kbKeyAt(ctx, f->hitU[h], f->hitV[h]) + 1 : 0;
    }
    for (int h = 0; h < SRC_COUNT; h++) {
        int key = ctx->kbWait[h] - 1;
        if (key < 0 || xrKeyboardBusy(ctx, f->out, key, h)) {
            continue;
        }
        int layout = ctx->kbLayoutShown;
        ctx->kbWait[h] = 0;
        ctx->clickPending = 1;
        pressKey(ctx, f, key, intoReport, h);
        if (!ctx->kbOpen || ctx->kbLayoutShown != layout) {
            // The keys the others pressed are not there any more
            memset(ctx->kbWait, 0, sizeof(ctx->kbWait));
        }
    }
}

// A press on a part of the report sheet. A field takes the keys, bringing
// the keyboard back if it was hidden. Send goes only once Java has said the
// note will do, and closes the sheet along with Cancel.
static void pressReport(XrCtx* ctx, InputFrame* f, int zone) {
    if (zone == REPORT_ZONE_NONE || (zone == REPORT_ZONE_SEND && !ctx->reportSendReady)
            || (zone == REPORT_ZONE_UPLOAD && !ctx->reportUploadReady) || ctx->reportFace == REPORT_FACE_BUSY) {
        if (zone == REPORT_ZONE_SEND || zone == REPORT_ZONE_UPLOAD) {
            LOGI("report %s pressed before the note will do", zone == REPORT_ZONE_SEND ? "save" : "send");
        }
        return;
    }
    ctx->clickPending = 1;
    f->out[IN_REPORT] = (float)zone;
    if (zone == REPORT_ZONE_NOTE && ctx->reportFace == REPORT_FACE_PREVIEW) {
        LOGI("report preview: the next page");
        return;
    }
    // Native (lane sentry-reports): the tabs, See What's Sent and Send keep the sheet up; the panels put it
    // away once Send went
    if (zone >= REPORT_ZONE_CHIP && zone < REPORT_ZONE_CHIP + REPORT_CHIPS_MAX) {
        LOGI("report sheet: chip %d", zone - REPORT_ZONE_CHIP);
        return;
    }
    if (zone == REPORT_ZONE_CANCEL && ctx->reportFace == REPORT_FACE_CONSENT) {
        LOGEV("report sheet: the first Send's screen, cancelled");
        return;   // back to the note (the panels turn the face)
    }
    if (zone == REPORT_ZONE_TAB_PROBLEM || zone == REPORT_ZONE_TAB_FEATURE || zone == REPORT_ZONE_SEE
            || zone == REPORT_ZONE_UPLOAD) {
        if (zone == REPORT_ZONE_TAB_PROBLEM || zone == REPORT_ZONE_TAB_FEATURE) {
            ctx->reportKind = zone == REPORT_ZONE_TAB_PROBLEM ? REPORT_KIND_PROBLEM : REPORT_KIND_FEATURE;
        }
        LOGEV("report sheet: %s", zone == REPORT_ZONE_UPLOAD ? "send" : zone == REPORT_ZONE_SEE ? "see what's sent"
                                  : zone == REPORT_ZONE_TAB_PROBLEM ? "Report a Problem" : "Suggest a Feature");
        return;
    }
    if (zone == REPORT_ZONE_NOTE) {
        if (!ctx->kbOpen) {
            ctx->kbOpen = 1;
            ctx->kbState = KB_STATE_LOWER;
            kbPlace(ctx);
        }
        LOGI("report note takes the keys");
        return;
    }
    ctx->reportOpen = 0;
    ctx->kbOpen = 0;
    LOGEV("report sheet %s", zone == REPORT_ZONE_SEND ? "sent" : "cancelled");
}

// Puts the settings panel away for the Ko-fi sheet. Its art is drawn at the
// start of the session; until it has arrived the button does nothing, since a
// modal nobody can see would eat every press.
static void openKofi(XrCtx* ctx) {
    if (!ctx->kofiReady) {
        LOGI("Ko-fi pressed on the About tab before its sheet's art arrived");
        return;
    }
    ctx->cogOpen = 0;
    ctx->kofiOpen = 1;
    ctx->kofiHoverZone = KOFI_ZONE_NONE;
    ctx->kofiPose = kofiSheetPose(ctx, &ctx->kofiW, &ctx->kofiH);
    LOGEV("Ko-fi sheet open from the About tab");
}

// A press on a slider. The eyes only choose the row, so a gaze press hands the
// drag to the hand that pinched and remembers where the thumb was put.
static void cogStartDrag(XrCtx* ctx, InputFrame* f, int h, int face, int row, float pu,
                         float pv) {
    ctx->cogDragByGaze = 0;
    ctx->cogDragHand = h;
    ctx->cogDragRoom = roomEffective(ctx);
    if (h == SRC_GAZE) {
        Vec3 target = screenPoint(pu, pv, ctx->cogPose, ctx->cogW, ctx->cogH, 0.0f, 0);
        int hand = gazeDragHand(ctx, f->aimPoses, f->aimValid, target,
                                &ctx->cogDragHandStart, &ctx->cogDragScale);
        if (hand < 0) {
            // No hand to carry it, so the press sets the value where it
            // landed and the drag ends on the next frame, which is what
            // writes the value
            ctx->cogDragHand = -1;
            ctx->cogDragSlider = row;
            ctx->cogDragFace = face;
            cogApplySlider(ctx, face, row, pu);
            return;
        }
        ctx->cogDragByGaze = 1;
        ctx->cogDragHand = hand;
        ctx->cogDragStartU = pu;
        dragRampStart(&ctx->cogDragRamp, f->now);
        LOGI("gaze drag: slider %d by hand %d, scale %.2f", row, hand, ctx->cogDragScale);
    }
    ctx->cogDragSlider = row;
    ctx->cogDragFace = face;
    // Jumps to where the press landed rather than waiting for the first bit
    // of movement
    cogApplySlider(ctx, face, row, pu);
}

// Native (lane ft-aim): where the hand that carries the settings has hold of them
static void cogHeldAt(const XrCtx* ctx, const InputFrame* f, float* u, float* v) {
    *u = *v = 0.5f;
    screenProject(f->aimPoses[ctx->grabHand], ctx->cogPose, ctx->cogW, ctx->cogH, 0.0f, 0, u, v);
    *u = fmaxf(0.0f, fminf(1.0f, *u));
    *v = fmaxf(0.0f, fminf(1.0f, *v));
}

// Modal in the same way the grid is, and against the pose frozen when
// it opened rather than wherever the screen has since been dragged to
static void updateCogPanel(XrCtx* ctx, InputFrame* f) {
    f->hover = HOVER_COGPANEL;
    f->hand = -1;
    int face = ctx->cogTab;
    ctx->cogPointV = -1.0f;   // native (lane a11y-2): where the pointer is, for the Accessibility footer
    if ((ctx->cogMoved || ctx->grabMode == GRAB_COGMOVE) && ctx->cogHead != headAimCanAct(ctx)) {
        // Native (lane ft-aim): the head lock came on or went under a panel somebody moved, and its place means
        // another one now
        ctx->grabMode = ctx->grabMode == GRAB_COGMOVE ? GRAB_NONE : ctx->grabMode;
        ctx->cogPose = cogPanelPose(ctx, &ctx->cogW, &ctx->cogH);
    }
    if (ctx->grabMode == GRAB_COGMOVE) {
        // Carried: neither hand presses anything on it, nor closes it from beside it. The hit is the ray's for the
        // frame that lets go
        f->hand = ctx->grabHand;
        cogHeldAt(ctx, f, &f->hitU[f->hand], &f->hitV[f->hand]);
        ctx->cogHoverSlider = -1;
        ctx->cogHoverCell = -1;
        return;
    }

    // A drag keeps the hand that started it, and keeps it even once the
    // ray has wandered off the panel, so a slider can be run to either end
    // in one go.
    if (ctx->cogDragSlider >= 0 && (ctx->cogDragFace != face || ctx->cogDragRoom != roomEffective(ctx))) {
        // A room came or went mid drag, which only a debug property can do,
        // and the row under the thumb sets something else now
        cogDragEnded(ctx, f->out);
    }
    else if (ctx->cogDragSlider >= 0 && cogRowIsTrack(face, ctx->cogDragSlider)) {
        int h = ctx->cogDragHand;
        float pu = 0.0f, pv = 0.0f;
        int held = h >= 0 && ctx->triggerDown[h]
                && (f->aimValid[h] || (ctx->cogDragByGaze && pinchTracked(ctx, h)));
        if (held && ctx->cogDragByGaze) {
            // The eyes picked the row, the hand runs the thumb along it: its
            // travel across the panel's own width, past a dead zone, since at
            // the gearing a far panel asks for a shaking pinch would slide it
            Vec3 travel = vecSub(gazeHandPos(ctx, f->aimPoses, h), ctx->cogDragHandStart);
            Vec3 carry = gazeDragCarry(ctx, &ctx->cogDragRamp,
                                       dragDeadZone(travel, GAZE_DRAG_DEAD_M), f->now);
            Vec3 xAxis = { 1.0f, 0.0f, 0.0f };
            Vec3 right = quatRotate(ctx->cogPose.orientation, xAxis);
            pu = ctx->cogDragStartU + vecDot(carry, right) * ctx->cogDragScale / ctx->cogW;
            if (pu < 0.0f) pu = 0.0f;
            if (pu > 1.0f) pu = 1.0f;
            pv = cogRowV(face, ctx->cogDragSlider);
        }
        else if (held) {
            held = screenProject(f->aimPoses[h], ctx->cogPose, ctx->cogW, ctx->cogH,
                                 0.0f, 0, &pu, &pv);
        }
        if (held) {
            // Still the eyes' drag as far as the rest of the frame goes, so no
            // ray is drawn out of the hand that happens to be carrying it
            f->hand = ctx->cogDragByGaze ? SRC_GAZE : h;
            f->hitU[f->hand] = pu;
            f->hitV[f->hand] = pv;
            ctx->cogPointV = pv;
            ctx->cogHoverSlider = ctx->cogDragSlider;
            cogApplySlider(ctx, face, ctx->cogDragSlider, pu);
        }
        else {
            cogDragEnded(ctx, f->out);
        }
    }

    for (int h = 0; f->hand < 0 && h < SRC_COUNT; h++) {
        float pu, pv;
        if (!panelTakes(ctx, f, h)) {
            continue;
        }
        if (!screenProject(f->aimPoses[h], ctx->cogPose, ctx->cogW, ctx->cogH,
                           0.0f, 0, &pu, &pv)) {
            continue;
        }
        if (pu < 0.0f || pu > 1.0f || pv < 0.0f || pv > 1.0f) {
            continue;
        }
        f->hand = h;
        f->hitU[h] = pu;
        f->hitV[h] = pv;
        ctx->cogPointV = pv;

        // The tab bar runs across the top, one even slot per tab. A press
        // up here changes tab and reaches nothing else.
        if (pv < COG_TAB_BAR_B) {
            if (ctx->triggerEdge[h]) {
                // native (lane a11y-tab): the slots are of their own widths
                int t = cogTabAt(pu);
                ctx->cogTab = t;
                // Kept: the cog opens on this tab next time, this session
                // and the next. Skipped on the rare frame a slider drag
                // ending has the setting slot, which it must not lose.
                if (f->out[IN_SETTING] < 0.0f) {
                    f->out[IN_SETTING] = (float)SETTING_COG_TAB;
                    f->out[IN_SETTING_VALUE] = (float)t;
                }
                ctx->clickPending = 1;
                ctx->cogDragSlider = -1;
                ctx->cogDragHand = -1;
                ctx->cogDragFace = -1;
                ctx->cogDragByGaze = 0;
            }
            break;
        }

        // A row that can do nothing here is drawn greyed, and the ray
        // passes over it as if it were not there
        int rowCount = cogTabRowCount(face);
        int row = -1;
        for (int s = 0; s < rowCount; s++) {
            if (!cogRowLive(ctx, face, s)) {
                continue;
            }
            if (fabsf(pv - cogRowV(face, s)) < cogRowHalf(face)) {
                row = s;
                break;
            }
        }

        if (row >= 0 && !cogRowIsTrack(face, row)) {
            // Cells, so a press picks one rather than starting a drag
            // native (lane a11y-tab): the Accessibility tab's pointer row shows Eyes only where it works
            int cell = cogCellAt(pu, cogRowCellsNow(ctx, face, row));
            ctx->cogHoverSlider = cell >= 0 ? row : -1;
            ctx->cogHoverCell = cell;
            if (cell >= 0 && ctx->triggerEdge[h]) {
                cogApplyCell(ctx, face, row, cell, f->out);
                ctx->clickPending = 1;
            }
            break;
        }

        // Sliders: a step button at each end, then the run between them,
        // which stops where a button starts so a press on one is never a
        // jump along the track
        int part = row >= 0 ? cogTrackPart(pu) : TRACK_PART_NONE;
        if (part == TRACK_PART_NONE) {
            row = -1;
        }
        ctx->cogHoverSlider = row;
        if (part == TRACK_PART_DOWN || part == TRACK_PART_UP) {
            int dir = part == TRACK_PART_UP ? 1 : -1;
            ctx->cogHoverStep = dir;
            if (ctx->triggerEdge[h]) {
                cogStepTrack(ctx, face, row, dir, f->out);
                ctx->clickPending = 1;
            }
            break;
        }

        // The About tab has no rows, only the two buttons that open the
        // report sheet and the Ko-fi sheet in the panel's place
        if (face == COG_TAB_ABOUT) {
            ctx->cogReportHot = cogReportButtonAt(pu, pv);
            ctx->cogKofiHot = cogKofiButtonAt(pu, pv);
            // Native (lane sentry-reports, 1.4.0): Suggest a Feature beside it, Send Saved Reports under them
            ctx->cogFeatureHot = cogFeatureButtonAt(pu, pv);
            ctx->cogQueueHot = ctx->reportCanSend && ctx->reportQueued > 0 && cogQueueButtonAt(pu, pv);
            if ((ctx->cogReportHot || ctx->cogFeatureHot) && ctx->triggerEdge[h]) {
                ctx->clickPending = 1;
                // the badge: a crash report waits with its offer muted, and this is where it is answered
                ctx->reportKind = ctx->cogFeatureHot ? REPORT_KIND_FEATURE
                                : ctx->reportBadge ? REPORT_KIND_CRASH : REPORT_KIND_PROBLEM;
                openReport(ctx, f);
                if (ctx->reportKind == REPORT_KIND_CRASH) {
                    ctx->kbOpen = 0;   // its note is optional
                }
                swallowTrigger(ctx, h);
            }
            else if (ctx->cogQueueHot && ctx->triggerEdge[h]) {
                ctx->clickPending = 1;
                f->out[IN_REPORT] = (float)REPORT_SEND_SAVED;
                LOGEV("About: send saved reports (%d)", ctx->reportQueued);
                swallowTrigger(ctx, h);
            }
            else if (ctx->cogKofiHot && ctx->triggerEdge[h]) {
                ctx->clickPending = 1;
                openKofi(ctx);
                swallowTrigger(ctx, h);
            }
            break;
        }

        // Some tabs have a reset button under their rows
        int onReset = cogResetActs(ctx, face)
                && pu >= COG_RESET_L && pu <= COG_RESET_R
                && pv >= COG_RESET_T && pv <= COG_RESET_B;
        if (onReset && ctx->triggerEdge[h]) {
            ctx->clickPending = 1;
        }
        if (onReset && ctx->triggerEdge[h] && face == COG_TAB_3D) {
            // The running model's own pair, handed down when the session
            // started, so the button works the same way whatever the
            // preferences were left on. Still allowed while stereo is off,
            // where it does no harm and keeps the button from being a dead
            // rectangle.
            ctx->panelSeparation = ctx->defaultSeparation;
            ctx->separationCurrent = ctx->defaultSeparation;
            ctx->convergence = ctx->defaultConvergence;
            f->out[IN_SETTING] = (float)SETTING_RESET_3D;
            f->out[IN_SETTING_VALUE] = 0.0f;
            LOGEV("3d settings reset from the panel to separation %d, convergence %d",
                  separationUnits(ctx->defaultSeparation),
                  (int)roundf(ctx->defaultConvergence * 100.0f));
        }
        else if (onReset && ctx->triggerEdge[h] && face == COG_TAB_ROOM) {
            // Background dim, Glow level and Glow spread
            surroundingsReset(ctx);
            f->out[IN_SETTING] = (float)SETTING_RESET_ROOM;
            f->out[IN_SETTING_VALUE] = 0.0f;
        }
        else if (onReset && ctx->triggerEdge[h] && face == COG_TAB_SCREEN && roomEffective(ctx) > 0) {
            // The room's own size, the one row of the tab's placement a room has
            roomSizeReset(ctx, f->out);
        }
        else if (onReset && ctx->triggerEdge[h] && face == COG_TAB_PICTURE) {
            // All four colours at once, written by the same road
            pictureReset(ctx);
            f->out[IN_SETTING] = (float)SETTING_RESET_PICTURE;
            f->out[IN_SETTING_VALUE] = 0.0f;
        }
        else if (onReset && ctx->triggerEdge[h] && ctx->split.live) {
            xrSplitReset(ctx);   // native (lane screens-160): the arrangement as it starts
        }
        else if (onReset && ctx->triggerEdge[h]) {
            // Hands the curve back to the preference and drops the
            // placement, which is all it takes: updatePlacement reseeds
            // from the preferences on the next frame and marks the pose
            // dirty itself, so the reset persists with nothing else to do.
            // The panel stays open so the jump is visible.
            ctx->panelCurve = -1.0f;
            ctx->placementValid = 0;
            LOGI("screen placement reset from the panel");
        }
        else if (row >= 0 && ctx->triggerEdge[h]) {
            cogStartDrag(ctx, f, h, face, row, pu, pv);
            ctx->clickPending = 1;
        }
    }

    // A press that lands off the panel closes it, which is also how the
    // cog button shuts what it opened. One inside that hits nothing is
    // swallowed, so a near miss does not put the panel away.
    if (f->hand < 0) {
        for (int h = 0; h < SRC_COUNT; h++) {
            if (ctx->triggerEdge[h]) {
                ctx->cogOpen = 0;
                swallowTrigger(ctx, h);
            }
        }
    }
}

// Modal like the grid and the panel, and against the pose frozen when
// it opened. Ending the stream is not something to do by accident, so
// nothing outside the prompt is reachable while it is up.
static void updateExitPrompt(XrCtx* ctx, InputFrame* f) {
    f->hover = HOVER_EXITPROMPT;
    f->hand = -1;

    for (int h = 0; h < SRC_COUNT; h++) {
        float pu, pv;
        if (!panelTakes(ctx, f, h)) {
            continue;
        }
        if (!screenProject(f->aimPoses[h], ctx->exitPose, ctx->exitW, ctx->exitH,
                           0.0f, 0, &pu, &pv)) {
            continue;
        }
        if (pu < 0.0f || pu > 1.0f || pv < 0.0f || pv > 1.0f) {
            continue;
        }
        f->hand = h;
        f->hitU[h] = pu;
        f->hitV[h] = pv;
        ctx->exitHoverZone = exitPromptZoneFor(pu, pv, exitPromptHasDisconnect(ctx));

        if (ctx->triggerEdge[h]) {
            // The two buttons tick, and the rest of the sheet only closes it
            if (ctx->exitHoverZone != EXIT_ZONE_NONE) {
                ctx->clickPending = 1;
            }
            if (ctx->exitHoverZone == EXIT_ZONE_EXIT) {
                // Said once. Java takes the session down from here, and
                // the prompt closes either way so a refused exit leaves
                // the button usable.
                f->out[IN_EXIT] = (float)EXIT_SLOT_QUIT;
                LOGI("exit confirmed from the prompt");
            }
            else if (ctx->exitHoverZone == EXIT_ZONE_DISCONNECT) {
                // Native: leaves the stream, the app keeps running on the PC
                f->out[IN_EXIT] = (float)EXIT_SLOT_DISCONNECT;
                LOGI("disconnect confirmed from the prompt");
            }
            else if (ctx->exitHoverZone == EXIT_ZONE_FLAT) {
                // Native (lane flatvr-140): the stream goes on in the flat window
                f->out[IN_EXIT] = (float)EXIT_SLOT_FLAT;
                LOGI("switch to Flat from the prompt");
            }
            ctx->exitConfirmOpen = 0;
            swallowTrigger(ctx, h);
        }
        break;
    }

    // A press anywhere off the sheet puts it away, the way one off the
    // grid closes that
    if (f->hand < 0) {
        for (int h = 0; h < SRC_COUNT; h++) {
            if (ctx->triggerEdge[h]) {
                ctx->exitConfirmOpen = 0;
                swallowTrigger(ctx, h);
            }
        }
    }
}

// Modal like the prompt, but with the keyboard under it reachable too, since
// that is what fills it in. Keys go to Java in the key slot as ever, and Java
// puts them in the field that has them rather than sending them to the host.
// Losing a typed note to a stray press would be worse than the other panels'
// way of closing on one, so only Cancel and Send put it away.
static void updateReport(XrCtx* ctx, InputFrame* f) {
    f->hover = HOVER_REPORT;
    f->hand = -1;

    for (int h = 0; h < SRC_COUNT; h++) {
        float pu, pv;
        if (!panelTakes(ctx, f, h)) {
            continue;
        }
        if (screenProject(f->aimPoses[h], ctx->reportPose, ctx->reportW, ctx->reportH,
                          0.0f, 0, &pu, &pv)
                && pu >= 0.0f && pu <= 1.0f && pv >= 0.0f && pv <= 1.0f) {
            f->hand = h;
            f->hitU[h] = pu;
            f->hitV[h] = pv;
            ctx->reportHoverZone = reportZoneFor(pu, pv, ctx->reportKind, ctx->reportFace, ctx->reportCanSend);
            if (ctx->triggerEdge[h]) {
                pressReport(ctx, f, ctx->reportHoverZone);
                swallowTrigger(ctx, h);
            }
            break;
        }
        // Native: the keyboard's move bar works under the sheet too
        if (ctx->kbOpen && f->hovers[h] == HOVER_KBBAR) {
            f->hand = h;
            f->hover = HOVER_KBBAR;
            break;
        }
        // The keyboard under it, which this source's hover already found
        if (ctx->kbOpen && f->hovers[h] == HOVER_KBPANEL) {
            f->hand = h;
            f->hover = HOVER_KBPANEL;
            int key = kbKeyAt(ctx, f->hitU[h], f->hitV[h]);
            ctx->kbHoverKey = key;
            ctx->kbKeyDown = key >= 0 && ctx->triggerDown[h];
            break;
        }
    }
    if (ctx->reportOpen) {
        typeKeys(ctx, f, 1);
    }

    // Anywhere else a press does nothing, and reaches nothing behind
    if (f->hand < 0) {
        for (int h = 0; h < SRC_COUNT; h++) {
            if (ctx->triggerEdge[h]) {
                swallowTrigger(ctx, h);
            }
        }
    }
}

// The hand lock hint comes up the first time in a session a hand is doing the
// pointing, once it has for a moment, with nothing else up, nothing held and
// the hands not locked, and only once its art has arrived: a modal nobody can
// see would eat every press
static void updateHintOpening(XrCtx* ctx, InputFrame* f) {
    if (!ctx->hintWanted || ctx->hintShown || !ctx->hintReady) {
        return;
    }
    int hand = -1;
    for (int h = 0; h < HAND_COUNT && hand < 0; h++) {
        if (ctx->usingHands[h] && f->aimValid[h] && !f->pinchOnly[h]) {
            hand = h;
        }
    }
    int clear = !panelUp(ctx) && !ctx->panelFadingOut && !ctx->handsLocked
            && !ctx->controllerAwake && !pressHeld(ctx);
    if (hand < 0 || !clear) {
        ctx->hintPointingNs = 0;
        return;
    }
    if (ctx->hintPointingNs == 0) {
        ctx->hintPointingNs = f->now;
    }
    if (f->now - ctx->hintPointingNs < HINT_POINTING_NS) {
        return;
    }
    ctx->hintOpen = 1;
    ctx->hintShown = 1;
    ctx->hintKind = HINT_KIND_HANDS;
    ctx->hintHoverZone = HINT_ZONE_NONE;
    ctx->hintPose = handHintPose(ctx, &ctx->hintW, &ctx->hintH);
    // The press that puts it away wants a ray to aim with
    ctx->pointerAwake = 1;
    ctx->stillFor = 0.0f;
    LOGEV("hand lock hint up: hand %d is pointing", hand);
}

// Modal like the exit prompt, against the pose frozen when it opened. All it
// asks is to be read, so any press puts it away: on "Don't show this again"
// for good, anywhere else for this session.
static void updateHandHint(XrCtx* ctx, InputFrame* f) {
    f->hover = HOVER_HINT;
    f->hand = -1;
    int zone = HINT_ZONE_NONE;
    for (int h = 0; h < SRC_COUNT; h++) {
        float pu, pv;
        if (!panelTakes(ctx, f, h)) {
            continue;
        }
        if (!screenProject(f->aimPoses[h], ctx->hintPose, ctx->hintW, ctx->hintH,
                           0.0f, 0, &pu, &pv)) {
            continue;
        }
        if (pu < 0.0f || pu > 1.0f || pv < 0.0f || pv > 1.0f) {
            continue;
        }
        f->hand = h;
        f->hitU[h] = pu;
        f->hitV[h] = pv;
        zone = handHintZone(pu, pv);
        break;
    }
    ctx->hintHoverZone = zone;

    // The source on the sheet first, so a pinch the eyes aimed at a button
    // lands on it rather than reading as a press off it from the hand
    int pressed = f->hand >= 0 && ctx->triggerEdge[f->hand] ? f->hand : -1;
    for (int h = 0; h < SRC_COUNT && pressed < 0; h++) {
        if (ctx->triggerEdge[h]) {
            pressed = h;
        }
    }
    if (pressed < 0) {
        return;
    }
    int on = pressed == f->hand ? zone : HINT_ZONE_NONE;
    if (on != HINT_ZONE_NONE) {
        ctx->clickPending = 1;
    }
    if (ctx->hintKind == HINT_KIND_PT_CONTROLLERS || ctx->hintKind == HINT_KIND_PT_GLOW) {
        // Native (1.3.4): the passthrough questions, the same way
        ptSheetAnswer(ctx, on == HINT_ZONE_OK, f->out);
    }
    else {
        closeHandHint(ctx, f, on == HINT_ZONE_NEVER,
                      on == HINT_ZONE_NEVER ? "\"Don't show this again\""
                      : on == HINT_ZONE_OK ? "OK" : "a press off its buttons");
    }
    // The press was the sheet's, not the host's behind it
    for (int h = 0; h < SRC_COUNT; h++) {
        if (ctx->triggerEdge[h]) {
            swallowTrigger(ctx, h);
        }
    }
}

// Modal like the hint, against the pose frozen when it opened. It is there to
// be read and scanned, so any press or pinch puts it away, on its Close
// button, anywhere else on or off it, or on the cog button that stays up
// beside it, and reaches nothing behind.
static void updateKofiSheet(XrCtx* ctx, InputFrame* f) {
    f->hover = HOVER_KOFI;
    f->hand = -1;
    int zone = KOFI_ZONE_NONE;
    for (int h = 0; h < SRC_COUNT; h++) {
        float pu, pv;
        if (!panelTakes(ctx, f, h)) {
            continue;
        }
        if (!screenProject(f->aimPoses[h], ctx->kofiPose, ctx->kofiW, ctx->kofiH,
                           0.0f, 0, &pu, &pv)) {
            continue;
        }
        if (pu < 0.0f || pu > 1.0f || pv < 0.0f || pv > 1.0f) {
            continue;
        }
        f->hand = h;
        f->hitU[h] = pu;
        f->hitV[h] = pv;
        zone = kofiSheetZone(pu, pv);
        break;
    }
    ctx->kofiHoverZone = zone;

    int pressed = f->hand >= 0 && ctx->triggerEdge[f->hand] ? f->hand : -1;   // as the hint's: the source on it first
    for (int h = 0; h < SRC_COUNT && pressed < 0; h++) {
        if (ctx->triggerEdge[h]) {
            pressed = h;
        }
    }
    if (pressed < 0) {
        return;
    }
    int onClose = pressed == f->hand && zone == KOFI_ZONE_CLOSE;
    int onOpen = pressed == f->hand && zone == KOFI_ZONE_OPEN;
    if (onOpen) { ctx->clickPending = 1; kofiOpenPage(NULL); }
    if (onClose) {
        ctx->clickPending = 1;
    }
    ctx->kofiOpen = 0;
    ctx->kofiHoverZone = KOFI_ZONE_NONE;
    int byHand = pressed == SRC_GAZE
            || (pressed < HAND_COUNT && ctx->profileKind[pressed] != PROFILE_CONTROLLER);
    LOGEV("Ko-fi sheet put away by %s", onOpen ? "Open page" : onClose ? "Not now" : byHand ? "a pinch" : "a press");
    for (int h = 0; h < SRC_COUNT; h++) {
        if (ctx->triggerEdge[h]) {
            swallowTrigger(ctx, h);
        }
    }
}

// Native (1.6.0): a macro of hold: steps under a trigger that has just gone down on the PC Keys sheet
static int holdHostKeys(XrCtx* ctx, int zone, int h, int panel) {
    int was = ctx->hostHeld.src;
    if (!xrHostHoldPress(ctx, zone, h)) {
        return 0;
    }
    if (was == 0 && ctx->hostHeld.src != 0) {
        ctx->hostHeld.panel = panel;
        ctx->hostHeld.kind = h < HAND_COUNT ? ctx->profileKind[h] : 0;
        ctx->hostHeld.away = controllersAway(ctx);
    }
    return 1;
}

// Its keys stay down for another frame while that trigger does, wherever its ray is by now. Not with the sheet, the
// hand's tracking, its kind of controller or the mode it was pressed in gone; and a pass that ends before this
// is no yes either (xr_host.c holdStep).
static void keepHostKeys(XrCtx* ctx) {
    int h = ctx->hostHeld.src - 1;
    if (h < 0) {
        return;
    }
    int down = ctx->triggerDown[h]
            || (h == SRC_GAZE && (ctx->triggerDown[HAND_LEFT] || ctx->triggerDown[HAND_RIGHT]));
    int gone = h < HAND_COUNT && ctx->kbHandGone[h];
    if (h < HAND_COUNT && ctx->hostHeld.away && ctx->profileKind[h] == PROFILE_CONTROLLER) {
        // the controllers are the game's, read as pointers only while on the sheet (a bare hand always is one)
        XrPosef aim;
        down = ctx->padRead[h].trigger > PRESS_OFF;
        gone = !wristAimNow(ctx, h, &aim);
    }
    int up = ctx->hostHeld.panel ? ctx->hostOpen
           : keysSheetUp(ctx) && (ctx->pcKeysPosition != PC_KEYS_WRIST || h == keysPresser(ctx));
    ctx->hostHeld.asked = down && !gone && up && controllersAway(ctx) == ctx->hostHeld.away
            && (h >= HAND_COUNT || ctx->profileKind[h] == ctx->hostHeld.kind);
}

// Native (lane wave2-bind-wire): the Host sheet is modal like the Ko-fi
// sheet. The ray is on its cells; a press on one does what it says
// (xrHostPress: plays its keys, asks first, or puts the keyboard up for Send
// keys), and a press off the sheet puts it away.
static void updateHostSheet(XrCtx* ctx, InputFrame* f) {
    f->hover = HOVER_HOST;
    f->hand = -1;
    int zone = XR_HOST_ZONE_NONE;
    for (int h = 0; h < SRC_COUNT; h++) {
        float pu, pv;
        if (!panelTakes(ctx, f, h)) {
            continue;
        }
        if (!screenProject(f->aimPoses[h], ctx->hostPose, ctx->hostW, ctx->hostH, 0.0f, 0, &pu,
                           &pv)) {
            continue;
        }
        if (pu < 0.0f || pu > 1.0f || pv < 0.0f || pv > 1.0f) {
            continue;
        }
        f->hand = h;
        f->hitU[h] = pu;
        f->hitV[h] = pv;
        zone = xrHostZone(ctx, pu, pv);
        break;
    }
    ctx->hostHoverZone = zone;

    int pressed = f->hand >= 0 && ctx->triggerEdge[f->hand] ? f->hand : -1;
    for (int h = 0; h < SRC_COUNT && pressed < 0; h++) {
        if (ctx->triggerEdge[h]) {
            pressed = h;
        }
    }
    if (pressed < 0) {
        return;
    }
    if (pressed == f->hand) {
        int tick = holdHostKeys(ctx, zone, pressed, 1);
        if (!tick) {
            xrHostPress(ctx, f->hitU[pressed], f->hitV[pressed], &tick);
        }
        if (tick) {
            ctx->clickPending = 1;
        }
    }
    else {
        xrHostClose(ctx);
        LOGEV("host sheet put away by a press off it");
    }
    for (int h = 0; h < SRC_COUNT; h++) {
        if (ctx->triggerEdge[h]) {
            swallowTrigger(ctx, h);
        }
    }
}

// Native: the 3D button's press, from the frame after it to its end. Up again before STEREO_HOLD_NS
// it is the click that turns the 3D on or off, wherever the ray slipped to; still down on the button
// by then it opens the menu. The bar going from under it (the keyboard, a panel, gamepad mode), the
// 3D switched by something else, or the pointer taken from the hand by the mouse, the hands' lock or
// a grab: the press is dropped, or the trigger reading up there would pass for the click.
static void stepStereoHold(XrCtx* ctx, InputFrame* f) {
    int src = ctx->stereoHold.src;
    if (!ctx->stereoHold.on) {
        return;
    }
    if (!barRowCanShow(ctx) || !ctx->stereoButtonReady || ctx->grabMode != GRAB_NONE
            || ctx->stereoLive != ctx->stereoHold.live || controllersAway(ctx) != ctx->stereoHold.pad
            || ctx->handsLocked != ctx->stereoHold.locked || ctx->mouse.points != (src == SRC_MOUSE)) {
        ctx->stereoHold.on = 0;
        LOGI("the 3D button's press dropped");
        return;
    }
    // The eyes' trigger is the hands', which goes on when they blink
    int down = ctx->triggerDown[src]
            || (src == SRC_GAZE && (ctx->triggerDown[HAND_LEFT] || ctx->triggerDown[HAND_RIGHT]));
    if (!down) {
        ctx->stereoHold.on = 0;
        if (!ctx->stereoHold.late) {
            setStereoLive(ctx, !ctx->stereoLive, "the bar button");
            // The 3D tab rings its switch, but from the bar the only sign
            // is the picture going flat, which is easy to miss
            noticePush(&ctx->notices, ctx->stereoLive ? TOAST_3D_ON : TOAST_3D_OFF, 0);
        }
        return;
    }
    if (f->now - ctx->stereoHold.since < STEREO_HOLD_NS) {
        return;
    }
    ctx->stereoHold.late = 1;
    if (f->hand == src && f->hover == HOVER_STEREOBUTTON) {
        ctx->stereoHold.on = 0;
        ctx->stereoPickOpen = 1;
        ctx->stereoPickRow = -1;
        ctx->stereoPickPose = stereoPickPose(ctx, &ctx->stereoPickW, &ctx->stereoPickH);
        ctx->clickPending = 1;
        LOGI("3D menu open");
    }
}

// The menu itself, modal like the exit prompt: a press on a row picks it, and any press closes it
static void updateStereoPick(XrCtx* ctx, InputFrame* f) {
    f->hover = HOVER_STEREOPICK;
    f->hand = -1;
    ctx->stereoPickRow = -1;
    for (int h = 0; h < SRC_COUNT; h++) {
        float pu, pv;
        if (panelTakes(ctx, f, h)
                && screenProject(f->aimPoses[h], ctx->stereoPickPose, ctx->stereoPickW, ctx->stereoPickH,
                                 0.0f, 0, &pu, &pv)
                && pu >= 0.0f && pu <= 1.0f && pv >= 0.0f && pv <= 1.0f) {
            f->hand = h;
            f->hitU[h] = pu;
            f->hitV[h] = pv;
            ctx->stereoPickRow = stereoPickRowAt(pu, pv);
            break;
        }
    }
    if (f->hand >= 0 && ctx->triggerEdge[f->hand]) {
        if (ctx->stereoPickRow >= 0) {
            ctx->clickPending = 1;
            stereoPickApply(ctx, ctx->stereoPickRow, f->out);
        }
        ctx->stereoPickOpen = 0;
        swallowTrigger(ctx, f->hand);
    }
    for (int h = 0; f->hand < 0 && h < SRC_COUNT; h++) {
        if (ctx->triggerEdge[h]) {
            ctx->stereoPickOpen = 0;
            swallowTrigger(ctx, h);
        }
    }
}

// Lights whichever piece of furniture the ray is on, and acts on a press there.
// A press on any of them ticks, a key's in typeKeys.
static void updateFurniture(XrCtx* ctx, InputFrame* f) {
    int pressed = f->hand >= 0 && ctx->triggerEdge[f->hand];
    if (pressed && (f->hover == HOVER_ENVBUTTON || f->hover == HOVER_COGBUTTON
            || f->hover == HOVER_KBBUTTON || f->hover == HOVER_EXITBUTTON
            || f->hover == HOVER_STEREOBUTTON || f->hover == HOVER_RAYBUTTON
            || f->hover == HOVER_AIMBUTTON || f->hover == HOVER_PADBUTTON
            || f->hover == HOVER_HOSTBUTTON || f->hover == HOVER_HEREBUTTON)) {
        ctx->clickPending = 1;
    }
    if (f->hover == HOVER_ENVBUTTON) {
        ctx->envButtonHot = 1;
        if (ctx->triggerEdge[f->hand]) {
            ctx->pickerOpen = 1;
            swallowTrigger(ctx, f->hand);
        }
    }
    else if (f->hover == HOVER_COGBUTTON) {
        ctx->cogButtonHot = 1;
        if (ctx->triggerEdge[f->hand]) {
            swallowTrigger(ctx, f->hand);
            ctx->cogOpen = !ctx->cogOpen;
            if (ctx->cogOpen) {
                // Opens on the tab it was last left on (cogTab is kept, and
                // stored for the next session), so the Controls tab's rows are
                // one press away for whoever uses them
                ctx->cogPose = cogPanelPose(ctx, &ctx->cogW, &ctx->cogH);
            }
        }
    }
    else if (f->hover == HOVER_KBBUTTON) {
        ctx->kbButtonHot = 1;
        if (ctx->triggerEdge[f->hand] && xrSteamKbToggle(ctx, "the bar")) {
            swallowTrigger(ctx, f->hand);   // native (lane steamkb-160)
        }
        else if (ctx->triggerEdge[f->hand]) {
            ctx->kbOpen = !ctx->kbOpen;
            if (ctx->kbOpen) {
                // Always comes up in lowercase, so the first key is where the
                // eye expects it however it was left last time
                ctx->kbState = KB_STATE_LOWER;
                kbPlace(ctx);
            }
            // The row goes with this press, so the rest of it belongs to nothing: held onto the
            // picture it is no click there
            swallowTrigger(ctx, f->hand);
            LOGI("keyboard %s", ctx->kbOpen ? "open" : "closed");
        }
    }
    else if (f->hover == HOVER_EXITBUTTON) {
        ctx->exitButtonHot = 1;
        if (ctx->triggerEdge[f->hand]) {
            ctx->exitConfirmOpen = 1;
            ctx->exitHoverZone = EXIT_ZONE_NONE;
            ctx->exitPose = exitPromptPose(ctx, &ctx->exitW, &ctx->exitH);
            // The press belonged to the button, not to the host behind it
            swallowTrigger(ctx, f->hand);
            LOGI("exit prompt open");
        }
    }
    else if (f->hover == HOVER_STEREOBUTTON) {
        ctx->stereoButtonHot = 1;
        if (ctx->triggerEdge[f->hand]) {
            // A click or a hold, which its end tells (stepStereoHold)
            ctx->stereoHold.on = 1;
            ctx->stereoHold.src = f->hand;
            ctx->stereoHold.late = 0;
            ctx->stereoHold.since = f->now;
            ctx->stereoHold.live = ctx->stereoLive;
            ctx->stereoHold.pad = controllersAway(ctx);
            ctx->stereoHold.locked = ctx->handsLocked;
            swallowTrigger(ctx, f->hand);
        }
    }
    else if (f->hover == HOVER_RAYBUTTON) {
        ctx->rayButtonHot = 1;
        if (ctx->triggerEdge[f->hand]) {
            // The beam going or coming back under the hand is the feedback
            setRayOn(ctx, !raySwitchOn(ctx->raySetting, ctx->rayFlipped), "the bar button");
            swallowTrigger(ctx, f->hand);
        }
    }
    else if (f->hover == HOVER_AIMBUTTON) {
        ctx->aimButtonHot = 1;
        if (ctx->triggerEdge[f->hand]) {
            int on = !headAimSwitchOn(ctx->headAimSetting, ctx->headAimFlipped);
            setHeadAimOn(ctx, on, "the bar button");
            // Nothing shows it until the head turns, by which time the game
            // has turned with it
            noticePush(&ctx->notices, on ? TOAST_HEAD_AIM_ON : TOAST_HEAD_AIM_OFF, 0);
            swallowTrigger(ctx, f->hand);
        }
    }
    else if (f->hover == HOVER_PADBUTTON) {
        ctx->padButtonHot = 1;
        if (ctx->triggerEdge[f->hand]) {
            // Pressed with a controller this is the way into gamepad mode, the
            // press held back from the pad; the way out is the hands, the eyes
            // or the switch on the controllers. Says which with a toast.
            setPadMode(ctx, !ctx->padMode, "the bar button");
            swallowTrigger(ctx, f->hand);
        }
    }
    else if (f->hover == HOVER_HOSTBUTTON) {
        // Native (lane wave2-bind-wire): the Host sheet (docs/dev/host.md)
        ctx->hostButtonHot = 1;
        if (ctx->triggerEdge[f->hand]) {
            xrHostToggle(ctx);
            // The press belonged to the button, not to the host behind it
            swallowTrigger(ctx, f->hand);
        }
    }
    else if (f->hover == HOVER_HEREBUTTON) {
        // Bring here, a switch between the Desk preset and where the screen
        // was before it (xr_place.c). The screen moves under the ray, so the
        // press is held back from the PC. Lit off hoverKind (xr_layers.c), so
        // no hot flag.
        if (ctx->triggerEdge[f->hand]) {
            if (xrBringHereToggle(ctx) < 0) {
                LOGI("bring here from the bar: nothing moved (a room, head locked, or no placement yet)");
            }
            swallowTrigger(ctx, f->hand);
        }
    }
    else if (f->hover == HOVER_KBPANEL) {
        int key = kbKeyAt(ctx, f->hitU[f->hand], f->hitV[f->hand]);
        ctx->kbHoverKey = key;
        ctx->kbKeyDown = key >= 0 && ctx->triggerDown[f->hand];
    }
    if (ctx->kbOpen) {
        typeKeys(ctx, f, 0);
    }
}

// Native: while no stream is up the launcher's list (PC_LIST or APP_LIST)
// hangs in the picture's place, as large as fits it and centred. The ray on
// the picture is the ray on the list, and a press there is the list's, never
// the host's (there is no host behind it).
static void updateLauncher(XrCtx* ctx, InputFrame* f) {
    ctx->launcherHoverHit = -1;
    if (ctx->launcher == LAUNCHER_NONE || f->hand < 0 || f->hover != HOVER_SCREEN) {
        return;
    }
    float lu, lv;
    if (!launcherListUv(ctx, f->hitU[f->hand], f->hitV[f->hand], &lu, &lv)) {
        return;
    }
    ctx->launcherHoverHit = xrPanelsLauncherHit(ctx, lu, lv);
    if (ctx->triggerEdge[f->hand]) {
        ctx->launcherPressHit = ctx->launcherHoverHit;
        ctx->clickPending = 1;
        swallowTrigger(ctx, f->hand);
    }
}

// A press that lands on nothing at all puts the keyboard away, the same way
// one off the grid or the settings panel closes those. Only empty ground
// counts: a press on the picture is a mouse click and stays one, and the
// furniture and the keys themselves keep their own meanings. Every source
// is checked rather than the one doing the pointing, so a second hand can
// dismiss it while the first is still on the screen.
static void dismissKeyboard(XrCtx* ctx, InputFrame* f) {
    if (ctx->kbOpen && !ctx->pickerOpen && !ctx->cogOpen && !ctx->exitConfirmOpen
            && !ctx->reportOpen && !ctx->hintOpen && !ctx->kofiOpen && !ctx->hostOpen && !ctx->stereoPickOpen) {
        for (int h = 0; h < SRC_COUNT; h++) {
            if (!canPoint(ctx, f, h) || !ctx->triggerEdge[h]) {
                continue;
            }
            // The halo is the invisible fringe around the picture, so it reads
            // as empty space too
            if (f->hovers[h] == HOVER_NONE || f->hovers[h] == HOVER_HALO || f->hovers[h] == HOVER_PASSWIN) {
                ctx->kbOpen = 0;
                swallowTrigger(ctx, h);
                LOGI("keyboard closed");
                break;
            }
        }
    }
}

// One line that says whether gaze is tracking, whether it is the thing
// doing the pointing, and whether a pinch is reaching us at all. Logged
// only when it changes, so it costs nothing while it sits still.
static void logInputSnapshot(XrCtx* ctx, InputFrame* f) {
    int snapshot = (f->aimValid[SRC_GAZE] ? 1 : 0) | (f->hand == SRC_GAZE ? 2 : 0)
            | ((ctx->triggerDown[HAND_LEFT] || ctx->triggerDown[HAND_RIGHT]) ? 4 : 0)
            | (ctx->pointerAwake ? 8 : 0);
    if (snapshot != ctx->lastSnapshot) {
        ctx->lastSnapshot = snapshot;
        LOGI("input: gaze tracked %d, pointing by gaze %d, pinch %d, awake %d",
             (snapshot & 1) != 0, (snapshot & 2) != 0, (snapshot & 4) != 0,
             (snapshot & 8) != 0);
    }
}

// Native (lane beam-streak): what set the beam, for the log line when it reaches the head
enum {
    BEAM_BY_NONE,
    BEAM_BY_HANDLE,      // a held bar or corner (beamToHandle)
    BEAM_BY_KBMOVE,      // the keyboard held by its bar
    BEAM_BY_STATSMOVE,   // the stats window held
    BEAM_BY_FURNITURE,   // the furniture, a panel or the keyboard under the ray (beamToFurniture)
    BEAM_BY_SCREEN,      // the picture (sendPointer)
    BEAM_BY_ROOM,        // the free beam into the room (beamIntoRoom)
    BEAM_BY_KEYSMOVE,    // the PC Keys sheet held
    BEAM_BY_PASSMOVE,    // the passthrough window held
    BEAM_BY_COGMOVE,     // the settings held
};

static const char* beamByName(int by) {
    switch (by) {
        case BEAM_BY_HANDLE: return "the held handle";
        case BEAM_BY_KBMOVE: return "the held keyboard";
        case BEAM_BY_STATSMOVE: return "the held stats window";
        case BEAM_BY_FURNITURE: return "the panel or furniture under the ray";
        case BEAM_BY_SCREEN: return "the picture";
        case BEAM_BY_ROOM: return "the free beam";
        case BEAM_BY_KEYSMOVE: return "the held PC Keys sheet";
        case BEAM_BY_PASSMOVE: return "the held passthrough window";
        case BEAM_BY_COGMOVE: return "the held settings";
        default: return "nothing this frame";
    }
}

// The beam out of source h's aim this frame, and what set it
static void beamFrom(XrCtx* ctx, const InputFrame* f, int h, int by) {
    ctx->beamStart = f->aimPoses[h].position;
    ctx->beamBy = by;
    ctx->beamHand = h;
    ctx->beamAim = f->aimPoses[h].position;
    for (int k = 0; k < SRC_COUNT; k++) {
        ctx->beamAimValid[k] = f->aimValid[k];
    }
}

const char* xrHoverKindName(int hover) {
    static const char* const names[] = {
        [HOVER_NONE] = "nothing", [HOVER_SCREEN] = "the picture", [HOVER_BAR] = "the bar",
        [HOVER_CORNER] = "a corner", [HOVER_ENVBUTTON] = "the room button", [HOVER_PICKER] = "the room grid",
        [HOVER_HALO] = "the halo", [HOVER_HINT] = "the hand hint", [HOVER_COGBUTTON] = "the cog",
        [HOVER_COGPANEL] = "the settings", [HOVER_KBBUTTON] = "the keyboard button",
        [HOVER_KBPANEL] = "the keyboard", [HOVER_EXITBUTTON] = "the exit button",
        [HOVER_EXITPROMPT] = "the exit prompt", [HOVER_STEREOBUTTON] = "the 3D button",
        [HOVER_REPORT] = "the report sheet", [HOVER_RAYBUTTON] = "the ray button",
        [HOVER_AIMBUTTON] = "the head aim button", [HOVER_PADBUTTON] = "the pad button",
        [HOVER_KOFI] = "the Ko-fi sheet", [HOVER_KBBAR] = "the keyboard's bar",
        [HOVER_STATS] = "the stats window", [HOVER_HOSTBUTTON] = "the Host button",
        [HOVER_HOST] = "the Host sheet", [HOVER_HEREBUTTON] = "Bring here",
        [HOVER_STEREOPICK] = "the 3D menu", [HOVER_WRISTKEYS] = "the PC Keys sheet",
        [HOVER_STATSKEYS] = "the keys under the stats", [HOVER_PASSWIN] = "the passthrough window",
    };
    if (hover < 0 || hover >= (int)(sizeof(names) / sizeof(names[0])) || names[hover] == NULL) {
        return "something unnamed";
    }
    return names[hover];
}

// Native (lane beam-streak): the beam reached the head (it ran into or behind the eyes) and was cut
// off in front of them by the layers (beamClipAhead), or not drawn. Says what set it and where every
// source was, so the next time names its cause. At most a line a second, with the count between.
void xrBeamClipSay(XrCtx* ctx, int clip, XrVector3f start, XrVector3f end) {
    if (ctx == NULL) {
        return;
    }
    ctx->beamClipTrips++;
    int64_t now = nowNs();
    if (ctx->beamClipSaidNs != 0 && now - ctx->beamClipSaidNs < 1000000000LL) {
        return;
    }
    ctx->beamClipSaidNs = now;
    int h = ctx->beamHand;
    LOGI("ray debug: the beam reached the head and was %s (%d times since the last line): hand %d on %s, "
         "set by %s; start %.3f %.3f %.3f, end %.3f %.3f %.3f, the hand's aim %.3f %.3f %.3f, "
         "head %.3f %.3f %.3f facing %.2f %.2f %.2f; left %s placed %d, right %s placed %d, eyes placed %d",
         (clip & BEAM_CLIP_GONE) ? "hidden" : (clip & BEAM_CLIP_END) ? "cut short at the end"
                                                                    : "cut short at the start",
         ctx->beamClipTrips, h, xrHoverKindName(ctx->hoverKind), beamByName(ctx->beamBy),
         start.x, start.y, start.z, end.x, end.y, end.z, ctx->beamAim.x, ctx->beamAim.y, ctx->beamAim.z,
         ctx->headPos.x, ctx->headPos.y, ctx->headPos.z,
         ctx->headForward.x, ctx->headForward.y, ctx->headForward.z,
         aimSrcName(ctx->aimSrc[HAND_LEFT]), ctx->beamAimValid[HAND_LEFT],
         aimSrcName(ctx->aimSrc[HAND_RIGHT]), ctx->beamAimValid[HAND_RIGHT], ctx->beamAimValid[SRC_GAZE]);
    ctx->beamClipTrips = 0;
}

// Nothing goes to the host mid drag, and the ray ends on the handle
// being held rather than wherever it is now pointing
static void beamToHandle(XrCtx* ctx, InputFrame* f) {
    ctx->buttonsDown = 0;
    scrollAccReset(&ctx->scroll);
    ctx->filterU.valid = 0;
    ctx->filterV.valid = 0;

    if (f->headValid) {
        Vec3 local;
        local.z = 0.0f;
        if (ctx->grabMode == GRAB_COGMOVE) {
            // Where the hand has it: the panel is too big for its middle
            float u, v;
            cogHeldAt(ctx, f, &u, &v);
            Vec3 at = screenPoint(u, v, ctx->cogPose, ctx->cogW, ctx->cogH, 0.0f, 0);
            beamFrom(ctx, f, ctx->grabHand, BEAM_BY_COGMOVE);
            ctx->beamEnd = (XrVector3f){ at.x, at.y, at.z };
            ctx->beamVisible = 1;
            return;
        }
        if (ctx->grabMode == GRAB_KEYSMOVE) {
            beamFrom(ctx, f, ctx->grabHand, BEAM_BY_KEYSMOVE);
            ctx->beamEnd = ctx->keysPose.position;
            ctx->beamVisible = 1;
            return;
        }
        if (ctx->grabMode == GRAB_PASSMOVE) {
            beamFrom(ctx, f, ctx->grabHand, BEAM_BY_PASSMOVE);
            ctx->beamEnd = ctx->passWinSeen.position;
            ctx->beamVisible = 1;
            return;
        }
        if (ctx->grabMode == GRAB_STATSMOVE) {
            // The ray ends in the middle of the window it holds
            beamFrom(ctx, f, ctx->grabHand, BEAM_BY_STATSMOVE);
            ctx->beamEnd = ctx->statsPose.position;
            ctx->beamVisible = 1;
            return;
        }
        if (ctx->grabMode == GRAB_KBMOVE) {
            // The keyboard's own bar, hanging under the keyboard
            float pillW, pillH, drop;
            kbBarGeometry(ctx, &pillW, &pillH, &drop);
            Vec3 pill = { 0.0f, -drop, 0.0f };
            Vec3 at = quatRotate(ctx->kbPose.orientation, pill);
            beamFrom(ctx, f, ctx->grabHand, BEAM_BY_KBMOVE);
            ctx->beamEnd.x = ctx->kbPose.position.x + at.x;
            ctx->beamEnd.y = ctx->kbPose.position.y + at.y;
            ctx->beamEnd.z = ctx->kbPose.position.z + at.z;
            ctx->beamVisible = 1;
            return;
        }
        if (ctx->grabMode == GRAB_MOVE) {
            // Where the bar is drawn, under the picture as drawn
            local.x = 0.0f;
            local.y = -(f->bar.height * 0.5f + BAR_DROP_FRAC * f->bar.width);
        }
        else {
            // The bracket being held sits a half bracket outside the
            // corner, so the ray has to end out there with it
            float side = cornerSide(ctx);
            side -= 2.0f * cornerIn(ctx, ctx->screenWidth, f->height, side);   // native (lane looks-160): as drawn
            local.x = (ctx->grabOppX > 0.0f ? -0.5f : 0.5f) * (ctx->screenWidth + side);
            local.y = (ctx->grabOppY > 0.0f ? -0.5f : 0.5f) * (f->height + side);
        }
        curveLocal(&local, f->radius, f->curved, NULL);
        Vec3 handle = quatRotate(f->screenPose.orientation, local);
        beamFrom(ctx, f, ctx->grabHand, BEAM_BY_HANDLE);
        ctx->beamEnd.x = f->screenPose.position.x + handle.x;
        ctx->beamEnd.y = f->screenPose.position.y + handle.y;
        ctx->beamEnd.z = f->screenPose.position.z + handle.z;
        ctx->beamVisible = 1;
    }
}

// Native: while something is held and for half a second after, a drawn beam steeper than 60 degrees,
// or more than 25 degrees off where its hand points, is written down with everything that set it, once
// a hold. (A vertical ray was seen once during a hold of the bar, and no log said where it came from.)
#define GRAB_BEAM_STEEP 0.866f
#define GRAB_BEAM_OFF 0.906f
#define GRAB_BEAM_AFTER_NS 500000000LL
static void grabBeamWatch(XrCtx* ctx, const InputFrame* f) {
    int held = ctx->grabMode != GRAB_NONE;
    if (held) {
        if (!ctx->beamWatchHeld) {
            ctx->beamWatchSaid = 0;
        }
        ctx->beamWatchNs = f->now;
        ctx->beamWatchMode = ctx->grabMode;
    }
    ctx->beamWatchHeld = held;
    int h = ctx->beamHand;
    if (ctx->beamWatchSaid || ctx->beamWatchNs == 0 || f->now - ctx->beamWatchNs > GRAB_BEAM_AFTER_NS
            || !ctx->beamVisible || ctx->beamGaze || h < 0 || h >= HAND_COUNT) {
        return;
    }
    Vec3 along = { ctx->beamEnd.x - ctx->beamStart.x, ctx->beamEnd.y - ctx->beamStart.y,
                   ctx->beamEnd.z - ctx->beamStart.z };
    if (vecDot(along, along) < 0.01f) {
        return;
    }
    along = vecNorm(along);
    Vec3 forward = { 0.0f, 0.0f, -1.0f };
    Vec3 aim = quatRotate(f->aimPoses[h].orientation, forward);
    float same = vecDot(along, aim);
    if (fabsf(along.y) < GRAB_BEAM_STEEP && same > GRAB_BEAM_OFF) {
        return;
    }
    ctx->beamWatchSaid = 1;
    ctx->beamWatchLines++;
    const float deg = 180.0f / (float)M_PI;
    LOGI("ray debug: the beam %s is %.0f deg up and %.0f deg off its hand's aim: hold %d by hand %d, %.0f ms "
         "since it was held, beam of hand %d set by %s; start %.3f %.3f %.3f, end %.3f %.3f %.3f, aim %.2f %.2f "
         "%.2f, hover %s, picture at %.3f %.3f %.3f, %.2f m wide, head %.3f %.3f %.3f facing %.2f %.2f %.2f, "
         "left placed %d, right placed %d", held ? "of a hold" : "after a hold", asinf(along.y) * deg,
         acosf(same > 1.0f ? 1.0f : same < -1.0f ? -1.0f : same) * deg, ctx->beamWatchMode, ctx->grabHand,
         (double)(f->now - ctx->beamWatchNs) * 1e-6, h, beamByName(ctx->beamBy), ctx->beamStart.x,
         ctx->beamStart.y, ctx->beamStart.z, ctx->beamEnd.x, ctx->beamEnd.y, ctx->beamEnd.z, aim.x, aim.y, aim.z,
         xrHoverKindName(ctx->hoverKind), ctx->screenPose.position.x, ctx->screenPose.position.y,
         ctx->screenPose.position.z, ctx->screenWidth, ctx->headPos.x, ctx->headPos.y, ctx->headPos.z,
         ctx->headForward.x, ctx->headForward.y, ctx->headForward.z, ctx->beamAimValid[HAND_LEFT],
         ctx->beamAimValid[HAND_RIGHT]);
}

// Ends the ray on the furniture under it, whichever plane that sits on
static void beamToFurniture(XrCtx* ctx, InputFrame* f) {
    Vec3 end = furniturePoint(ctx, f->hover, f->hitU[f->hand], f->hitV[f->hand],
                              f->screenPose, f->height, f->radius, f->curved, &f->bar);
    if (ctx->split.live && (f->hover == HOVER_HALO || f->hover == HOVER_SCREEN || f->hover == HOVER_CORNER)) {
        // Native (lane screens-160): on the surface of the screen it is beside
        SplitPlace at = hitPlace(ctx, f, f->hand);
        end = screenPoint(f->hitU[f->hand], f->hitV[f->hand], at.pose, at.width, at.height, at.radius, at.radius > 0.0f);
    }
    beamFrom(ctx, f, f->hand, BEAM_BY_FURNITURE);
    ctx->beamEnd.x = end.x;
    ctx->beamEnd.y = end.y;
    ctx->beamEnd.z = end.z;
    ctx->beamVisible = f->headValid;
}

// ---- Native (lane wave2-bind-wire): bindings.ini at work -------------------
// The table (xr/core/xr_bind.h) for the mode the controllers are in and the
// host app on the screen. Pointer mode's mouse buttons go through
// pointerButtonsWanted as the trigger always did; gamepad mode's pad buttons
// through updatePad once the table is not the defaults (the defaults keep
// padMapGrips and padGuideStep exactly as they were); keys, wheel notches and
// app commands go out on the press and, for keys, the release. docs/dev/
// bindings.md has the file and what can never be bound.

// stick:mouse's own small dead zone
#define BIND_STICK_MOUSE_DEADZONE 0.15f

#define BIND_SRC_TRIGGER(h) ((h) == HAND_LEFT ? XR_BIND_SRC_LEFT_TRIGGER : XR_BIND_SRC_RIGHT_TRIGGER)
#define BIND_SRC_GRIP(h) ((h) == HAND_LEFT ? XR_BIND_SRC_LEFT_GRIP : XR_BIND_SRC_RIGHT_GRIP)
#define BIND_SRC_STICK(h) ((h) == HAND_LEFT ? XR_BIND_SRC_LEFT_STICK : XR_BIND_SRC_RIGHT_STICK)
#define BIND_SRC_CLICK(h) ((h) == HAND_LEFT ? XR_BIND_SRC_LEFT_STICK_CLICK : XR_BIND_SRC_RIGHT_STICK_CLICK)

// The tables for every mode from the file and the host app
static void bindResolve(XrCtx* ctx) {
    const XrBindSet* set = ctx->bindLoaded ? &ctx->bindSet : NULL;
    for (int m = 0; m < XR_BIND_MODES; m++) {
        xrBindResolveAim(set, m, ctx->bindApp, ctx->motion.left, &ctx->bindTable[m]);
        ctx->bindRunTable[m] = ctx->bindTable[m];
        xrBindTableExpandSticks(&ctx->bindRunTable[m]);
    }
    for (int h = 0; h < HAND_COUNT; h++) {   // native (lane onehand-160)
        xrBindOneHandTable(&ctx->bindTable[XR_BIND_MODE_POINTER], &ctx->bindTable[XR_BIND_MODE_ONEHAND],
                           h == HAND_LEFT, &ctx->bindOneHand[h]);
        xrBindTableExpandSticks(&ctx->bindOneHand[h]);
    }
    XrBindTable def;
    xrBindResolve(NULL, XR_BIND_MODE_GAMEPAD, NULL, &def);
    // A grip the file names is the file's, even as pad:lb or pad:rb, which
    // takes it from pad_grip, so that table is not the defaults' either
    const XrBindTable* pad = &ctx->bindTable[XR_BIND_MODE_GAMEPAD];
    ctx->bindPadCustom = !xrBindTableSame(pad, &def)
            || pad->from[XR_BIND_SRC_LEFT_GRIP] != XR_BIND_FROM_DEFAULT
            || pad->from[XR_BIND_SRC_RIGHT_GRIP] != XR_BIND_FROM_DEFAULT;
    ctx->bindGuideHold = xrBindTableGuideHold(&ctx->bindRunTable[XR_BIND_MODE_GAMEPAD]);
    ctx->bindReady = 1;
}

// What differs from the defaults, one line for the log
static void bindLogTables(XrCtx* ctx, const char* why) {
    char modes[XR_BIND_MODES][1024];
    int n = 0;
    for (int m = 0; m < XR_BIND_MODES; m++) {
        modes[m][0] = '\0';
        // (the other controller's table only counts with point_hand set)
        if (m != XR_BIND_MODE_ONEHAND || ctx->pointHand != POINT_HAND_EITHER) {
            n += xrBindSummary(&ctx->bindTable[m], modes[m], sizeof(modes[m]));
        }
    }
    if (n == 0) {
        LOGI("bindings%s%s%s: the defaults", why, ctx->bindApp[0] ? " for " : "", ctx->bindApp);
        return;
    }
    LOGI("bindings%s%s%s: pointer mode %s; gamepad mode %s; motion aim %s; other controller %s", why,
         ctx->bindApp[0] ? " for " : "", ctx->bindApp, modes[0][0] ? modes[0] : "as the defaults",
         modes[1][0] ? modes[1] : "as the defaults", modes[2][0] ? modes[2] : "as the defaults",
         modes[3][0] ? modes[3] : "as the defaults");
}

int xrBindLoad(XrCtx* ctx, const char* path) {
    if (ctx == NULL) {
        return 0;
    }
    static XrBindErrors errs;
    char where[1024];
    const char* file = path != NULL ? path : xrBindDefaultPath(where, sizeof(where));
    int r = xrBindLoadFile(&ctx->bindSet, file, &errs);
    // Read, written or not, the set is good: the defaults alone at worst
    ctx->bindLoaded = 1;
    if (r == 1) {
        LOGI("bindings: wrote %s, every line in it commented out (the defaults)", file);
    }
    else if (r == 0) {
        LOGI("bindings: read %s", file);
    }
    int kept = errs.count < XR_BIND_MAX_ERRORS ? errs.count : XR_BIND_MAX_ERRORS;
    for (int i = 0; i < kept; i++) {
        LOGW("bindings: %s:%s", file, errs.errors[i].text);
    }
    if (errs.count > kept) {
        LOGW("bindings: %d more errors in %s", errs.count - kept, file);
    }
    if (errs.count > 0) {
        char msg[64];
        snprintf(msg, sizeof(msg), "bindings.ini: %d error%s, see log", errs.count,
                 errs.count == 1 ? "" : "s");
        xrPanelsNotice(ctx, msg);
    }
    bindResolve(ctx);
    bindLogTables(ctx, "");
    return errs.count;
}

// A key: action going down or up, for dispatchInput to send. A full queue
// drops a press, never a release.
static void bindQueueKey(XrCtx* ctx, const XrBindAction* a, int down) {
    if (ctx->bindKeyCount >= XR_BIND_KEY_QUEUE) {
        if (down) {
            return;
        }
        // Make room for the release over the oldest press
        for (int i = 0; i < ctx->bindKeyCount; i++) {
            if (ctx->bindKeys[i].down) {
                ctx->bindKeys[i] = ctx->bindKeys[--ctx->bindKeyCount];
                break;
            }
        }
        if (ctx->bindKeyCount >= XR_BIND_KEY_QUEUE) {
            return;
        }
    }
    XrBindKey* k = &ctx->bindKeys[ctx->bindKeyCount++];
    k->vk = a->code;
    k->mods = a->mods;
    k->down = down;
}

void xrKeyboardToggle(XrCtx* ctx, const char* from) {
    if (ctx == NULL) {
        return;
    }
    if (xrSteamKbToggle(ctx, from)) {
        return;   // native (lane steamkb-160)
    }
    ctx->kbOpen = !ctx->kbOpen;
    if (ctx->kbOpen) {
        // Up in lowercase, as from the bar's button
        ctx->kbState = KB_STATE_LOWER;
        kbPlace(ctx);
    }
    LOGI("keyboard %s from %s", ctx->kbOpen ? "open" : "closed", from);
}

// app:recentre: what SteamVR's recentre does, the screen brought round to
// where the head faces. A screen locked to the head comes straight ahead.
static void bindRecentre(XrCtx* ctx) {
    int placed = ctx->placementValid;
    xrPassWinRecentre(ctx, xrPassWinHeading(ctx));   // native (lane pass-160)
    screenAhead(ctx);
    if (!placed) {
        return;
    }
    // The head's heading off its right hand side, which the frame keeps
    // (straight ahead with the screen locked to the head)
    float yaw = atan2f(-ctx->headRight.z, ctx->headRight.x);
    if (ctx->split.live) {
        xrSplitRecentre(ctx, yaw);   // native (lane screens-160)
    }
    else {
        XrPosef* pose = ctx->roomHoldingScreen ? &ctx->savedScreenPose : &ctx->screenPose;
        *pose = poseRecentredTo(*pose, yaw);
        // (locked to the head, the frame here is the head's, which says nothing of where it faces)
        if (!ctx->headLockedPref || roomEffective(ctx) > 0) {
            recentreHeldSplit(ctx, yaw);
        }
    }
    replacePanels(ctx);
    LOGEV("recentred from a binding, to the head's heading %.1f deg",
          yaw * 180.0f / (float)M_PI);
}

static void bindAppCommand(XrCtx* ctx, int code, float* out) {
    switch (code) {
        case XR_BIND_APP_KEYBOARD:
            xrKeyboardToggle(ctx, "a binding");
            break;
        case XR_BIND_APP_RAY: {
            // Off, Dot, Ray and round again, saved as the Controls tab's row is
            int cell = (cogOptionValue(ctx, COG_OPTION_RAY, ctx->headLockedPref) + 1) % COG_RAY_CELLS;
            if (out != NULL && out[IN_SETTING] < 0.0f) {
                cogApplyCell(ctx, COG_TAB_CONTROLS, COG_CONTROLS_ROW_RAY, cell, out);
            }
            else {
                cogApplyOption(ctx, COG_OPTION_RAY, cell);
            }
            LOGI("ray %s from a binding", cell == 0 ? "off" : cell == 1 ? "dot only" : "on");
            break;
        }
        case XR_BIND_APP_RECENTRE:
            bindRecentre(ctx);
            break;
        case XR_BIND_APP_COG:
            ctx->cogOpen = !ctx->cogOpen;
            if (ctx->cogOpen) {
                ctx->cogPose = cogPanelPose(ctx, &ctx->cogW, &ctx->cogH);
            }
            LOGI("cog panel %s from a binding", ctx->cogOpen ? "open" : "closed");
            break;
        case XR_BIND_APP_3D:
            if (ctx->stereoMode == DEPTH_MODE_OFF) {
                LOGI("3d from a binding: no 3D mode in this session");
                break;
            }
            setStereoLive(ctx, !ctx->stereoLive, "a binding");
            noticePush(&ctx->notices, ctx->stereoLive ? TOAST_3D_ON : TOAST_3D_OFF, 0);
            break;
        case XR_BIND_APP_GAMEPAD:
            setPadMode(ctx, !ctx->padMode, "a binding");
            break;
        case XR_BIND_APP_BRINGHERE:
            if (!xrBringScreenHere(ctx)) {
                LOGI("bring here from a binding: nothing moved (a room, head locked, or no head pose yet)");
            }
            break;
        case XR_BIND_APP_ZOOMIN: xrZoomStep(ctx, 1); break;
        case XR_BIND_APP_ZOOMOUT: xrZoomStep(ctx, -1); break;
        case XR_BIND_APP_ZOOMRESET: xrZoomStep(ctx, 0); break;
        case XR_BIND_APP_HOST:
            xrHostToggle(ctx);
            LOGI("host sheet %s from a binding", ctx->hostOpen || ctx->keysFloat ? "open" : "closed");
            break;
        case XR_BIND_APP_PASSTHROUGH:
            if (xrPassthroughToggle(ctx)) {
                LOGI("passthrough %s from a binding", ctx->passthrough ? "on" : "off");
            }
            else {
                LOGI("passthrough from a binding: this runtime has none");
            }
            break;
        case XR_BIND_APP_PASSWINDOW:
            // Saved as the Room tab's row is, and dead where that is
            if (!cogRowLive(ctx, COG_TAB_ROOM, COG_ROOM_ROW_PASSWIN)) {
                LOGI("passthrough window from a binding: not here (%s)",
                     ctx->alphaBlendSupported ? "passthrough is on" : "this runtime has no passthrough");
            }
            else if (out != NULL && out[IN_SETTING] < 0.0f) {
                cogApplyCell(ctx, COG_TAB_ROOM, COG_ROOM_ROW_PASSWIN, !ctx->passWinOn, out);
            }
            else {
                cogApplyOption(ctx, COG_OPTION_PASSWIN, !ctx->passWinOn);
            }
            break;
        default:
            break;
    }
}

// The presses and releases out: keys both ways, a wheel notch and an app
// command on the press. appsOnly lets only app commands through (a panel up
// in gamepad mode); releases always go, so nothing sticks on the host.
static void bindApply(XrCtx* ctx, const XrBindEdges* e, int appsOnly, float* out) {
    for (int i = 0; i < e->releasedCount; i++) {
        if (e->released[i].kind == XR_BIND_ACT_KEY) {
            bindQueueKey(ctx, &e->released[i], 0);
        }
    }
    for (int i = 0; i < e->pressedCount; i++) {
        const XrBindAction* a = &e->pressed[i];
        if (a->kind == XR_BIND_ACT_APP) {
            bindAppCommand(ctx, a->code, out);
        }
        else if (appsOnly) {
            continue;
        }
        else if (a->kind == XR_BIND_ACT_KEY) {
            bindQueueKey(ctx, a, 1);
        }
        else if (a->kind == XR_BIND_ACT_WHEEL) {
            int notch = a->code == XR_BIND_WHEEL_DOWN || a->code == XR_BIND_WHEEL_LEFT
                    ? -SCROLL_HIRES_NOTCH : SCROLL_HIRES_NOTCH;
            if (a->code == XR_BIND_WHEEL_LEFT || a->code == XR_BIND_WHEEL_RIGHT) {
                ctx->bindWheelH += notch;
            }
            else {
                ctx->bindWheelV += notch;
            }
        }
    }
}

// The controls down this frame as the pad reads them, with last frame's for
// the hysteresis
static uint64_t bindControlsDown(XrCtx* ctx) {
    uint64_t down = xrBindSourcesDown(&ctx->padSeen[HAND_LEFT], &ctx->padSeen[HAND_RIGHT],
                                      ctx->bindRaw);
    ctx->bindRaw = down;
    return down;
}

// Everything held let go: released on the host, and the controls still down
// kept off until let go
static void bindLetGo(XrCtx* ctx, uint64_t down, float* out) {
    XrBindEdges e;
    xrBindRunLetGo(&ctx->bindRun, down, &e);
    bindApply(ctx, &e, 1, out);
    ctx->bindMouse = 0;
    ctx->bindPadMouse = 0;
    scrollAccReset(&ctx->padScroll);
    memset(ctx->bindMouseCarry, 0, sizeof(ctx->bindMouseCarry));
    ctx->headLookHold = 0;
    xrPointerBackReset(ctx);   // native (lane a11y-final)
}

// Nothing is read this frame (focus gone, the pointer switched off): let go
static void bindRest(XrCtx* ctx, float* out) {
    if (ctx->bindModeRan != 0) {
        bindLetGo(ctx, ctx->bindRaw, out);
    }
}

void xrBindLetGoAll(XrCtx* ctx) { bindRest(ctx, NULL); }

// A frame in another mode from the last lets go of the last mode's actions;
// the press that switched (still down) belongs to neither
static void bindModeFrame(XrCtx* ctx, int mode, uint64_t down, float* out) {
    if (ctx->bindModeRan == mode + 1) {
        return;
    }
    if (ctx->bindModeRan != 0) {
        bindLetGo(ctx, down, out);
    }
    ctx->bindModeRan = mode + 1;
    scrollAccReset(&ctx->scroll);
}

// A whole stick bound to use (stick:scroll, stick:mouse), its tilt added to
// x and y, less the directions bound to something of their own
static void bindStickTilt(const XrBindTable* t, int h, const PadHand* p, int use, float* x,
                          float* y) {
    int src = BIND_SRC_STICK(h);
    const XrBindAction* a = &t->single[src];
    if (a->kind != XR_BIND_ACT_STICK || a->code != use) {
        return;
    }
    float sx = p->stickX, sy = p->stickY;
    // The four directions follow the stick: up, down, left, right
    if (t->single[src + 1].kind != XR_BIND_ACT_NONE && sy > 0.0f) {
        sy = 0.0f;
    }
    if (t->single[src + 2].kind != XR_BIND_ACT_NONE && sy < 0.0f) {
        sy = 0.0f;
    }
    if (t->single[src + 3].kind != XR_BIND_ACT_NONE && sx < 0.0f) {
        sx = 0.0f;
    }
    if (t->single[src + 4].kind != XR_BIND_ACT_NONE && sx > 0.0f) {
        sx = 0.0f;
    }
    *x += sx;
    *y += sy;
}

static float clampUnit(float v) {
    return v < -1.0f ? -1.0f : (v > 1.0f ? 1.0f : v);
}

// stick:scroll, any mode: the tilt of the sticks bound to it into the wheel. A wheel: binding says its own
// direction, so reverse_scroll_sticks is not for those (bindApply)
static void stickScroll(const XrCtx* ctx, ScrollAcc* a, float x, float y, float dt, int* v, int* side) {
    scrollAccStep(a, clampUnit(x), clampUnit(y), dt,
                  scrollNotchesPerSec(ctx->scrollSpeed, SCROLL_CLICKS_PER_SEC), SCROLL_DEADZONE, v, side);
    if (ctx->scrollRev) {
        *v = -*v;
        *side = -*side;
    }
}

// stick:mouse, any mode: the host's mouse moved by the stick
static void bindStickMouse(XrCtx* ctx, const XrBindTable* t, float dt) {
    for (int h = 0; h < HAND_COUNT; h++) {
        float x = 0.0f, y = 0.0f;
        bindStickTilt(t, h, &ctx->padSeen[h], XR_BIND_STICK_MOUSE, &x, &y);
        ctx->bindMouseDX += stickWind(&ctx->bindMouseCarry[h][0], x, dt,
                                      (float)ctx->stickMouseSpeed, BIND_STICK_MOUSE_DEADZONE);
        // Up the stick is up the screen, which is negative for the host
        ctx->bindMouseDY -= stickWind(&ctx->bindMouseCarry[h][1], y, dt,
                                      (float)ctx->stickMouseSpeed, BIND_STICK_MOUSE_DEADZONE);
    }
}

// Whether a stick's click does anything in pointer mode: its binding, unless
// that is still the default and MLXR_STICK_RIGHT_CLICK=0 gave the click back
// its old job of switching the pointer
// Native (lane onehand-160): pointer mode's table this frame
static const XrBindTable* pointerTable(const XrCtx* ctx) {
    return ctx->oneHandKeys != 0 ? &ctx->bindOneHand[ctx->oneHandKeys - 1] : &ctx->bindRunTable[XR_BIND_MODE_POINTER];
}

static int bindPointerClickLive(XrCtx* ctx, int h) {
    const XrBindTable* t = pointerTable(ctx);
    int src = BIND_SRC_CLICK(h);
    if (t->from[src] == XR_BIND_FROM_DEFAULT && !ctx->stickRightClick) {
        return 0;
    }
    return t->single[src].kind != XR_BIND_ACT_NONE;
}

// Native (owner's request): whether this hand's trigger went down on the picture's bar or the
// keyboard's this frame, which applyGrab is about to take (and hold back for the rest of the press):
// the PC hears none of it. A room holds the picture still, but not the keyboard
static int barTakesPress(XrCtx* ctx, const InputFrame* f, int h) {
    int bar = (f->hover == HOVER_BAR && roomEffective(ctx) == 0) || (f->hover == HOVER_KBBAR && ctx->kbOpen);
    return bar && f->hand == h && ctx->triggerEdge[h] && ctx->grabMode == GRAB_NONE;
}

// Pointer mode's frame, after the pointer has read the controllers and the
// panels have taken their presses: the triggers as the pointer reads them
// (press stabilisation's hysteresis, less a press spent on our UI), the grips
// out while they may grab our UI, the stick clicks as MLXR_STICK_RIGHT_CLICK
// leaves them
static void bindPointerStep(XrCtx* ctx, const InputFrame* f, float* out) {
    if (!ctx->bindReady) {
        bindResolve(ctx);
    }
    const XrBindTable* t = pointerTable(ctx);
    int keys = ctx->oneHandKeys - 1;   // native (lane onehand-160): or -1
    uint64_t down = bindControlsDown(ctx);
    for (int h = 0; h < HAND_COUNT; h++) {
        uint64_t trig = XR_BIND_BIT(BIND_SRC_TRIGGER(h));
        down &= ~trig;
        if (ctx->profileKind[h] == PROFILE_CONTROLLER && ctx->triggerDown[h]
                && !ctx->triggerSwallowed[h] && !barTakesPress(ctx, f, h)) {
            down |= trig;
        }
        if (h != keys && t->from[BIND_SRC_CLICK(h)] == XR_BIND_FROM_DEFAULT && !ctx->stickRightClick) {
            down &= ~XR_BIND_BIT(BIND_SRC_CLICK(h));
        }
    }
    // Native (lane a11y-final): the right Menu and grip held give the pointer back to the
    // controllers; Menu reaches the bindings only once it cannot be that
    xrPointerBackStep(ctx, &down, f->now, out);
    if (ctx->grabMode != GRAB_NONE || ctx->statsOver || f->hover == HOVER_BAR
            || f->hover == HOVER_CORNER || f->hover == HOVER_KBBAR || f->hover == HOVER_PASSWIN
            || (f->hover == HOVER_WRISTKEYS && ctx->pcKeysPosition == PC_KEYS_FLOAT)
            || (f->hover == HOVER_COGPANEL && f->hand >= 0)) {   // native (lane ft-aim)
        // Native (lane ft-aim): a grip down on the settings or the passthrough window is theirs until it is let go,
        // however the carry ends (they were closed, a recentre) and whatever the ray crosses then, or its key would go
        // down as they go
        int cogHand = ctx->grabMode == GRAB_COGMOVE || ctx->grabMode == GRAB_PASSMOVE ? ctx->grabHand
                : ctx->grabMode == GRAB_NONE && f->hover == HOVER_COGPANEL ? f->hand : -1;
        // Native (lane onehand-160): the other controller's grip is its own, wherever the pointing one is
        for (int h = 0; h < HAND_COUNT; h++) {
            if (h != keys && (h == cogHand || (ctx->bindRun.ignore & down & XR_BIND_BIT(BIND_SRC_GRIP(h))))) {
                ctx->bindRun.ignore |= down & XR_BIND_BIT(BIND_SRC_GRIP(h));
            }
            else if (h != keys) {
                down &= ~XR_BIND_BIT(BIND_SRC_GRIP(h));
            }
        }
    }
    if (keys >= 0) {
        // Native (lane onehand-160): View is the mode switch's while it is held with the left grip, and a
        // trigger on the PC Keys sheet is the sheet's
        if (!ctx->padStartOk) {
            down &= ~XR_BIND_BIT(XR_BIND_SRC_LEFT_VIEW);
        }
        if (f->hovers[keys] == HOVER_WRISTKEYS) {
            down &= ~XR_BIND_BIT(BIND_SRC_TRIGGER(keys));
        }
    }
    bindModeFrame(ctx, keys >= 0 ? XR_BIND_MODE_ONEHAND + keys : XR_BIND_MODE_POINTER, down, out);
    // Native (lane onehand-160): as its tracking goes, what the keys hand holds is let go until the controls
    // are; a press made after that counts
    int tracked = keys >= 0 && ctx->aimSrc[keys] == AIM_POSE;
    if (keys >= 0 && !tracked && ctx->oneHandTracked) {
        for (int i = 0; i < XR_BIND_SRC_COUNT; i++) {
            if ((i < XR_BIND_SRC_RIGHT_TRIGGER) == (keys == HAND_LEFT)) {
                ctx->bindRun.ignore |= down & XR_BIND_BIT(i);
            }
        }
    }
    ctx->oneHandTracked = tracked;
    // Native (lane steamkb-160): the buttons are Steam's keyboard's while it is up
    int appsOnly = xrSteamKbUp(ctx);
    if (appsOnly && !ctx->bindAppsOnly) {
        bindLetGo(ctx, down, out);
    }
    ctx->bindAppsOnly = appsOnly;
    XrBindEdges e;
    xrBindRunStep(&ctx->bindRun, t, down, &e);
    // Native (lane wave4-headinput, PLAN 4.4): head-look's pause, read by the next frame's head
    int lookBound = 0;
    for (int i = 0; i < e.heldCount; i++) {
        lookBound |= e.held[i].kind == XR_BIND_ACT_APP && e.held[i].code == XR_BIND_APP_LOOKHOLD;
    }
    ctx->headLookHold = headLookHeld(
            lookBound, (down & XR_BIND_BIT(XR_BIND_SRC_LEFT_GRIP)) != 0,
            t->single[XR_BIND_SRC_LEFT_GRIP].kind == XR_BIND_ACT_NONE,
            (down & XR_BIND_BIT(XR_BIND_SRC_RIGHT_GRIP)) != 0,
            t->single[XR_BIND_SRC_RIGHT_GRIP].kind == XR_BIND_ACT_NONE);
    int mask = xrBindEdgesMouse(&e);
    // A hand without a controller pinches the left button, as ever
    for (int h = 0; h < HAND_COUNT; h++) {
        if (ctx->profileKind[h] != PROFILE_CONTROLLER && ctx->triggerDown[h]
                && !ctx->triggerSwallowed[h] && !barTakesPress(ctx, f, h)) {
            mask |= VR_BUTTON_LEFT;
        }
    }
    ctx->bindMouse = appsOnly ? 0 : mask;
    ctx->bindPadMouse = 0;
    bindApply(ctx, &e, appsOnly, out);
    if (!appsOnly) {
        bindStickMouse(ctx, t, f->dt);
    }
}

// The seconds since the last frame that read the sticks here, for the two modes that
// have the controllers to themselves
static float bindPadSeconds(XrCtx* ctx, int64_t now) {
    float dt = ctx->bindPadNs != 0 ? (float)(now - ctx->bindPadNs) / 1e9f : 0.0f;
    ctx->bindPadNs = now;
    return dt > 0.1f ? 0.1f : dt;
}

// Their stick:mouse, and stick:scroll, which scrolls wherever the cursor was left
static void bindPadSticks(XrCtx* ctx, const XrBindTable* t, float dt) {
    bindStickMouse(ctx, t, dt);
    float sx = 0.0f, sy = 0.0f;
    for (int h = 0; h < HAND_COUNT; h++) {
        bindStickTilt(t, h, &ctx->padSeen[h], XR_BIND_STICK_SCROLL, &sx, &sy);
    }
    int wv = 0, wh = 0;
    stickScroll(ctx, &ctx->padScroll, sx, sy, dt, &wv, &wh);
    ctx->bindWheelV += wv;
    ctx->bindWheelH += wh;
}

// Whether a control is part of any chord in t
static int bindInChord(const XrBindTable* t, int src) {
    for (int i = 0; i < t->chordCount; i++) {
        if (t->chords[i].parts & XR_BIND_BIT(src)) {
            return 1;
        }
    }
    return 0;
}

// What a grip the file leaves alone is on the pad: the pad_grip setting's
static XrBindAction padGripAction(const XrCtx* ctx, int h) {
    XrBindAction a = { XR_BIND_ACT_NONE, 0, 0 };
    if (ctx->padGripMode != PAD_GRIP_NONE) {
        int clicks = ctx->padGripMode == PAD_GRIP_STICK_CLICKS;
        a.kind = XR_BIND_ACT_PAD;
        a.code = h == HAND_LEFT ? (clicks ? PAD_LS_CLICK : PAD_LB) : (clicks ? PAD_RS_CLICK : PAD_RB);
    }
    return a;
}

// Gamepad mode's frame, s already padMapGrips's. Keys, wheel, mouse and app
// commands from the table whatever it is; the pad itself from the table only
// once it is not the defaults. appsOnly: a panel is up or no controller is
// held, so the pad rests and only app commands go.
static void bindPadStep(XrCtx* ctx, int startOk, int appsOnly, int64_t now, PadState* s,
                        float* out) {
    if (!ctx->bindReady) {
        bindResolve(ctx);
    }
    XrBindTable* t = &ctx->bindRunTable[XR_BIND_MODE_GAMEPAD];
    const PadHand* seen = ctx->padSeen;
    float dt = bindPadSeconds(ctx, now);
    uint64_t down = bindControlsDown(ctx);
    // The menu button is the switch's while it is held with the left grip
    if (!startOk) {
        down &= ~XR_BIND_BIT(XR_BIND_SRC_LEFT_VIEW);
    }
    // A grip at its default is the pad_grip setting's, applied below, or in the
    // table where a chord has it, to give way to the chord; a trigger on its own
    // pad trigger goes on as it reads, not as a button
    uint64_t analogue = 0;
    int gripAlone[HAND_COUNT];
    for (int h = 0; h < HAND_COUNT; h++) {
        int g = BIND_SRC_GRIP(h), tr = BIND_SRC_TRIGGER(h);
        int own = t->from[g] == XR_BIND_FROM_DEFAULT;
        gripAlone[h] = own && !bindInChord(t, g);
        if (gripAlone[h]) {
            down &= ~XR_BIND_BIT(g);
        }
        else if (own) {
            t->single[g] = padGripAction(ctx, h);
        }
        const XrBindAction* a = &t->single[tr];
        if (a->kind == XR_BIND_ACT_PAD && (a->code & (PAD_HELD_LT | PAD_HELD_RT)) != 0
                && !bindInChord(t, tr)) {
            analogue |= XR_BIND_BIT(tr);
        }
    }
    bindModeFrame(ctx, XR_BIND_MODE_GAMEPAD, down, out);
    if (appsOnly && !ctx->bindAppsOnly) {
        bindLetGo(ctx, down, out);
    }
    ctx->bindAppsOnly = appsOnly;
    XrBindEdges e;
    xrBindRunStep(&ctx->bindRun, t, down & ~analogue, &e);
    bindApply(ctx, &e, appsOnly, out);
    ctx->bindMouse = 0;
    ctx->bindPadMouse = appsOnly ? 0 : xrBindEdgesMouse(&e);
    if (appsOnly) {
        scrollAccReset(&ctx->padScroll);
        return;
    }
    bindPadSticks(ctx, t, dt);
    if (!ctx->bindPadCustom) {
        return;
    }

    // The pad from the table
    int pulled = 0;
    int buttons = xrBindEdgesPad(&e, &pulled);
    for (int h = 0; h < HAND_COUNT; h++) {
        if (gripAlone[h] && ctx->padGrip[h]) {
            buttons |= padGripAction(ctx, h).code;
        }
    }
    s->buttons = buttons;
    s->leftTrigger = (pulled & PAD_HELD_LT) ? PAD_TRIGGER_FULL : 0;
    s->rightTrigger = (pulled & PAD_HELD_RT) ? PAD_TRIGGER_FULL : 0;
    int sticks[2][2] = { { 0, 0 }, { 0, 0 } };
    for (int h = 0; h < HAND_COUNT; h++) {
        const XrBindAction* a = &t->single[BIND_SRC_TRIGGER(h)];
        if (analogue & XR_BIND_BIT(BIND_SRC_TRIGGER(h))) {
            int v = padTriggerTuned(&ctx->padTune, h, seen[h].trigger);
            int* side = (a->code & PAD_HELD_LT) ? &s->leftTrigger : &s->rightTrigger;
            if (v > *side) {
                *side = v;
            }
        }
        for (int pad = 0; pad < 2; pad++) {
            float x = 0.0f, y = 0.0f;
            bindStickTilt(t, h, &seen[h], pad == 0 ? XR_BIND_STICK_PAD_LEFT : XR_BIND_STICK_PAD_RIGHT,
                          &x, &y);
            int px = 0, py = 0;
            padStickTuned(&ctx->padTune, h, x, y, ctx->padDeadzone, &px, &py);
            // Two sticks on one: the one pushed further
            if (abs(px) + abs(py) > abs(sticks[pad][0]) + abs(sticks[pad][1])) {
                sticks[pad][0] = px;
                sticks[pad][1] = py;
            }
        }
    }
    s->leftX = sticks[0][0];
    s->leftY = sticks[0][1];
    s->rightX = sticks[1][0];
    s->rightY = sticks[1][1];
}

void xrBindFrame(XrCtx* ctx, int64_t now, float dt, PadState* pad, float* out) {
    if (ctx->padMode) {
        bindPadStep(ctx, 1, 0, now, pad, out);
        return;
    }
    InputFrame f;
    memset(&f, 0, sizeof(f));
    f.out = out;
    f.dt = dt;
    f.now = now;
    f.hover = HOVER_SCREEN;
    bindPointerStep(ctx, &f, out);
}

// The session's host app, whose own lines go over the modes' (an empty name:
// none). Whatever is held is let go first.
void xrBindSetApp(XrCtx* ctx, const char* app) {
    if (ctx == NULL) {
        return;
    }
    if (app == NULL) {
        app = "";
    }
    if (ctx->bindReady && strcmp(app, ctx->bindApp) == 0) {
        return;
    }
    bindRest(ctx, NULL);
    snprintf(ctx->bindApp, sizeof(ctx->bindApp), "%s", app);
    bindResolve(ctx);
    bindLogTables(ctx, " now");
    xrHostSetApp(ctx);
}

// Native (lane pointer-clicks): the host buttons the controllers ask for this
// frame, VR_BUTTON_* bits, before the pointer being on the picture is asked.
// In pointer mode a click on either thumbstick is a right click. Native (lane
// wave2-bind-wire): pointer mode's are the bindings' (bindPointerStep), which
// by default are these and X1 and X2 on the bumpers.
_Static_assert(VR_BUTTON_LEFT == 1 && VR_BUTTON_RIGHT == 2 && VR_BUTTON_MIDDLE == 4,
               "pointerButtonMask returns VR_BUTTON_ bits");
static int pointerButtonsWanted(XrCtx* ctx) {
    if (!ctx->padMode) {
        return ctx->bindMouse;
    }
    PointerButtons b;
    memset(&b, 0, sizeof(b));
    for (int h = 0; h < HAND_COUNT; h++) {
        b.triggerDown[h] = ctx->triggerDown[h];
        b.triggerSwallowed[h] = ctx->triggerSwallowed[h];
    }
    b.padMode = ctx->padMode;
    if (!ctx->padMode) {
        b.rightButton = actionBool(ctx, ctx->rightClickAction, -1);
        b.middleButton = actionBool(ctx, ctx->middleClickAction, -1);
        b.stickRight = ctx->stickRightClick;
        if (ctx->stickRightClick) {
            b.stickClick[HAND_LEFT] = seenStickClick(ctx, HAND_LEFT);
            b.stickClick[HAND_RIGHT] = seenStickClick(ctx, HAND_RIGHT);
        }
    }
    return pointerButtonMask(&b);
}

// How far the trigger is pulled before the click hold starts: a touch, short of the press
#define CLICK_TOUCH_VALUE 0.12f

// The ray's smoothed point on the picture to the host: a position (IN_HIT,
// IN_U, IN_V), or how far it moved (IN_MOUSE_DX and DY). When the head is
// turning the host's mouse (head aim, head-look) a position from the ray
// would fight it, so the ray moves the cursor by how far its point moved
// instead, on top of the head's turn. Native (lane headinput-finish, PLAN
// 4b.10): mouse_mode relative does the same without the head, for games that
// capture the mouse.
void xrPointerToHost(XrCtx* ctx, int hand, float u, float v, float* out) {
    if (pointerAsMotion(ctx->headAimActive, ctx->mouseMode)) {
        int dx, dy;
        float speed = ctx->mouseMode == MOUSE_MODE_RELATIVE ? (float)ctx->mouseSpeed / 100.0f : 1.0f;
        // Native (lane detect-160): in the size [screen] shape gives the picture, not the frame's: that is where the
        // pixels of a wide desktop or a 4:3 game the PC squeezed are square, so the mouse goes as far up as across
        pointerNudgeAt(&ctx->headAimNudge, hand, u, v, ctx->inputFrames, ctx->videoWidth,
                       ctx->videoHeight, speed, &dx, &dy);
        out[IN_MOUSE_DX] += (float)dx;
        out[IN_MOUSE_DY] += (float)dy;
    }
    else {
        out[IN_HIT] = 1.0f;
        out[IN_U] = u;
        out[IN_V] = v;
    }
}

// ---- Native (lane laser-mouse): the free mouse as a source (xr_mouse.h) -------
// Read after the hands and the eyes, once they are known: whoever was used last has the pointer, and
// while that is the mouse nothing else points or presses.

// Whether something else that points is pressed: a controller's button as it goes down or its trigger
// for as long as it is held, a pinch that starts (not the hand that moves the mouse, just after it did),
// a grab or the headset's button
static int mouseOtherPress(XrCtx* ctx, const InputFrame* f) {
    XrMouse* m = &ctx->mouse;
    int press = ctx->assistPress != 0 || (ctx->grabMode != GRAB_NONE && ctx->grabHand != SRC_MOUSE);
    for (int h = 0; h < HAND_COUNT; h++) {
        if (ctx->profileKind[h] == PROFILE_CONTROLLER) {
            int down = !padHand(ctx, h) && controllerPressed(ctx, f, h);
            press |= (down && !m->pressPrev[h]) || (!padHand(ctx, h) && ctx->triggerDown[h]);
            m->pressPrev[h] = down;
            m->pinchPrev[h] = 0;
            continue;
        }
        m->pressPrev[h] = 0;
        press |= !m->points && ctx->triggerDown[h] && !m->pinchHeld[h];
        int pinch = ctx->pinchDown[h];
        press |= pinch && !m->pinchPrev[h] && m->points && f->now - m->usedNs > MOUSE_PINCH_QUIET_NS;
        m->pinchPrev[h] = pinch;
    }
    return press;
}

static void mouseSource(XrCtx* ctx, InputFrame* f) {
    XrMouse* m = &ctx->mouse;
    XrMouseIn in;
    memset(&in, 0, sizeof(in));
    in.now = f->now;
    in.toHead = f->xform.toHead;
    in.headValid = f->headValid;
    in.head = f->headPose;
    in.headPoints = headPointing(ctx);
    in.other = mouseOtherPress(ctx, f);
    for (int h = 0; h < HAND_COUNT; h++) {
        in.controller[h] = f->aimValid[h] && ctx->profileKind[h] == PROFILE_CONTROLLER
                && ctx->aimTracked[h] && !padHand(ctx, h);
        in.controllerAim[h] = f->aimPoses[h];
    }
    f->aimValid[SRC_MOUSE] = xrMouseStep(ctx, &in, &f->aimPoses[SRC_MOUSE]);
    for (int h = 0; h < HAND_COUNT; h++) {
        // Pressed while the mouse points, and not what takes the pointer from it: a press of nothing
        // until it is let go
        m->pinchHeld[h] = ctx->triggerDown[h] && (m->pinchHeld[h] || m->points);
        if (m->points || m->pinchHeld[h]) {
            ctx->triggerDown[h] = 0;
            ctx->triggerEdge[h] = 0;
        }
        if (m->points) {
            f->hovers[h] = HOVER_NONE;
        }
    }
    int toPc = 0, corner = 0;
    if (m->points) {
        f->hovers[SRC_GAZE] = HOVER_NONE;
        ctx->triggerDown[SRC_GAZE] = 0;
        ctx->triggerEdge[SRC_GAZE] = 0;
        // Pointer sleep is for a controller lying still: the mouse in use holds it off
        ctx->pointerAwake = 1;
        ctx->stillFor = 0.0f;
        hoverSource(ctx, f, SRC_MOUSE);
        float* u = &f->hitU[SRC_MOUSE];
        float* v = &f->hitV[SRC_MOUSE];
        if (m->pcDown != 0 && f->hovers[SRC_MOUSE] != HOVER_SCREEN) {
            // A button of the PC's held: the cursor keeps to the picture's edge, and nothing beside it
            // is hovered on the way
            float pu, pv;
            f->on[SRC_MOUSE] = ctx->split.pointed;   // native (lane screens-160): the screen it was on last
            SplitPlace at = hitPlace(ctx, f, SRC_MOUSE);
            if (screenProject(f->aimPoses[SRC_MOUSE], at.pose, at.width, at.height, at.radius,
                              at.radius > 0.0f, &pu, &pv)) {
                *u = pu < 0.0f ? 0.0f : (pu > 1.0f ? 1.0f : pu);
                *v = pv < 0.0f ? 0.0f : (pv > 1.0f ? 1.0f : pv);
                f->hovers[SRC_MOUSE] = HOVER_SCREEN;
            }
        }
        int hover = f->hovers[SRC_MOUSE];
        corner = hover == HOVER_CORNER;
        int modal = ctx->pickerOpen || ctx->cogOpen || ctx->exitConfirmOpen || ctx->reportOpen
                || ctx->hintOpen || ctx->kofiOpen || ctx->hostOpen || ctx->stereoPickOpen;
        toPc = (hover == HOVER_SCREEN || (corner && *u >= 0.0f && *u <= 1.0f && *v >= 0.0f && *v <= 1.0f))
                && !modal && ctx->grabMode == GRAB_NONE && ctx->pointerOn && ctx->launcher == LAUNCHER_NONE;
    }
    xrMouseRoute(ctx, toPc, corner);
    // Where the mode's ring shows while nothing of the mouse's points: on the picture, where the head
    // looks, which is where the free pointer starts
    if (xrMouseRingFrame(ctx) >= 0 && !m->points) {
        float u = 0.5f, v = 0.5f;
        int on = ctx->split.live && f->headValid ? xrSplitHit(ctx, f->headPose, &u, &v) : -1;
        f->on[SRC_MOUSE] = on >= 0 ? on : ctx->split.pointed;   // native (lane screens-160)
        SplitPlace at = hitPlace(ctx, f, SRC_MOUSE);
        if (f->headValid) {
            screenProject(f->headPose, at.pose, at.width, at.height, at.radius, at.radius > 0.0f, &u, &v);
        }
        u = u >= 0.0f && u <= 1.0f ? u : 0.5f;
        v = v >= 0.0f && v <= 1.0f ? v : 0.5f;
        Vec3 p = screenPoint(u, v, at.pose, at.width, at.height, at.radius, at.radius > 0.0f);
        m->ringAt = (XrVector3f){ p.x, p.y, p.z };
    }
}

// The free mouse's point on the picture to the PC, as it is: a mouse neither trembles nor jolts its aim
// with a press, so neither the smoothing nor Click steadiness is for it
static void mouseSend(XrCtx* ctx, InputFrame* f) {
    float u = wholeU(ctx, f, SRC_MOUSE), v = f->hitV[SRC_MOUSE];
    ctx->lastHand = SRC_MOUSE;   // a hand that points next starts its filters afresh
    ctx->lastHitNs = f->now;
    xrPointerToHost(ctx, SRC_MOUSE + f->on[SRC_MOUSE] * SRC_COUNT, u, v, f->out);
    Vec3 end = wholePoint(ctx, f, SRC_MOUSE, u, v);
    beamFrom(ctx, f, SRC_MOUSE, BEAM_BY_SCREEN);
    ctx->beamEnd = (XrVector3f){ end.x, end.y, end.z };
    ctx->beamVisible = f->headValid;
}

// The free mouse's pointer is its dot alone (a beam out of the eye would be seen end on), which shows
// where the ray is on nothing too, at the distance it last had
static void mouseDot(XrCtx* ctx, const InputFrame* f) {
    XrMouse* m = &ctx->mouse;
    m->dotOut = 0;
    if (!m->points || !f->headValid) {   // (a panel that is up has the hand off itself: the dot stays)
        return;
    }
    Vec3 from = { f->aimPoses[SRC_MOUSE].position.x, f->aimPoses[SRC_MOUSE].position.y,
                  f->aimPoses[SRC_MOUSE].position.z };
    if (ctx->beamVisible && !ctx->beamFree) {
        Vec3 to = { ctx->beamEnd.x - from.x, ctx->beamEnd.y - from.y, ctx->beamEnd.z - from.z };
        m->distance = sqrtf(vecDot(to, to));
    }
    else {
        Vec3 forward = { 0.0f, 0.0f, -1.0f };
        Vec3 d = quatRotate(f->aimPoses[SRC_MOUSE].orientation, forward);
        beamFrom(ctx, f, SRC_MOUSE, BEAM_BY_ROOM);
        ctx->beamEnd = (XrVector3f){ from.x + d.x * m->distance, from.y + d.y * m->distance,
                                     from.z + d.z * m->distance };
        ctx->beamVisible = 1;
        ctx->beamFree = 0;
    }
    ctx->beamStart = ctx->beamEnd;
    m->dotOut = f->hover != HOVER_SCREEN;
    // Behind the head there is no dot to draw (and no beam run into the eyes to speak of)
    Vec3 ahead = { ctx->beamEnd.x - ctx->headPos.x, ctx->beamEnd.y - ctx->headPos.y,
                   ctx->beamEnd.z - ctx->headPos.z };
    Vec3 fwd = { ctx->headForward.x, ctx->headForward.y, ctx->headForward.z };
    if (vecDot(ahead, fwd) < 0.1f) {
        ctx->beamVisible = 0;
    }
}

// Down, or on the way there. The head, the eyes and the mouse have no travel of their own
static int triggerTouched(const XrCtx* ctx, int h) {
    return ctx->triggerDown[h] || (h < HAND_COUNT && ctx->triggerValue[h] > CLICK_TOUCH_VALUE);
}

// Smooths the hit point, hands it to Java and ends the ray on it
static void sendPointer(XrCtx* ctx, InputFrame* f, int hit) {
    if (!hit) {
        // Native (lane radial-dwell): the dwell's start, while its radial menu has the dot off the picture
        xrDwellMenuSendHeld(ctx, f->hand, f->now, f->out);
        return;
    }
    if (f->hand == SRC_MOUSE) {
        mouseSend(ctx, f);   // native (lane laser-mouse)
        return;
    }
    // Filtering across a gap or a change of hands would slide the cursor
    // in from wherever it used to be
    // (Native, lane screens-160: and so would the way from one of a split's screens to the next)
    if (f->hand != ctx->lastHand || f->now - ctx->lastHitNs > POINTER_RESET_NS || f->on[f->hand] != ctx->split.sentOn) {
        ctx->filterU.valid = 0;
        ctx->filterV.valid = 0;
        ctx->ptrRawValid = 0;
        clickHoldReset(&ctx->clickHold);
        pressFixReset(&ctx->pressFix);
    }
    ctx->lastHand = f->hand;
    ctx->lastHitNs = f->now;
    ctx->split.sentOn = f->on[f->hand];

    float atU = wholeU(ctx, f, f->hand);
    float u = euroFilter(&ctx->filterU, atU, f->dt, ctx->pointerMinCutoff,
                         ctx->pointerBeta);
    float v = euroFilter(&ctx->filterV, f->hitV[f->hand], f->dt, ctx->pointerMinCutoff,
                         ctx->pointerBeta);
    // Native (lane av-latency): the smoothing's lag behind a moving hand, in
    // stream pixels and as time (distance over speed), for the log
    {
        float rx = atU * (float)ctx->videoWidth;
        float ry = f->hitV[f->hand] * (float)ctx->videoHeight;
        if (ctx->ptrRawValid && f->dt > 0.0f) {
            float speed = hypotf(rx - ctx->ptrRawX, ry - ctx->ptrRawY) / f->dt;
            float lagPx = hypotf(rx - u * (float)ctx->videoWidth, ry - v * (float)ctx->videoHeight);
            if (speed > 150.0f) {
                float lagMs = 1000.0f * lagPx / speed;
                ctx->ptrLagMsSum += lagMs < 500.0f ? lagMs : 500.0f;
                ctx->ptrLagPxSum += lagPx;
                ctx->ptrLagSamples++;
            }
        }
        ctx->ptrRawX = rx;
        ctx->ptrRawY = ry;
        ctx->ptrRawValid = 1;
    }
    // Native (lane click-hold): from the first touch of the trigger (or a
    // click button) the host cursor stays put until the aim is MLXR_CLICK_HOLD_PX
    // (off by default, 8 when set) host pixels away, and for 0.35 s after the
    // release. The pull jolts the aim past Windows' 4 px click slop, which
    // failed single and double clicks. The smoothing above stays on and the
    // dot follows the held point.
    {
        int h = f->hand;
        int touching = triggerTouched(ctx, h)
                // Native (lane onehand-160): with keys on the other controller, by what they do
                || (!ctx->padMode && (ctx->oneHandKeys != 0
                        ? (ctx->bindMouse & (VR_BUTTON_RIGHT | VR_BUTTON_MIDDLE)) != 0
                        : actionBool(ctx, ctx->rightClickAction, -1)
                          || actionBool(ctx, ctx->middleClickAction, -1)));
        // Native (lane wave2-lightgun-gyro): a lightgun wants the aim as it is, so the policy turns
        // the press fix, the double-click wait and the hold off whatever Click steadiness says
        PressFixCfg pressCfg = ctx->pressCfg;
        float holdPx = ctx->clickHoldPx;
        lightgunClickConfig(&ctx->lightgun, &pressCfg, &holdPx);
        // The double-click circle as wide to look at on every screen (xr_pressfix.h)
        if (ctx->doubleClickDeg > 0.0f && f->headValid) {
            float rect[4];
            xrZoomRect(ctx, rect);
            Vec3 eye = { f->headPose.position.x, f->headPose.position.y, f->headPose.position.z };
            SplitPlace at = hitPlace(ctx, f, h);
            float su = u;
            int wide = ctx->videoWidth;
            if (ctx->split.live) {
                int x;
                su = splitLocalU(ctx->split.live, f->on[h], ctx->videoWidth, u);
                splitRegion(ctx->split.live, f->on[h], ctx->videoWidth, &x, &wide);
            }
            float ppd = pressFixPxPerDeg(eye, su, v, at.pose, at.width, at.height,
                                         at.radius, at.radius > 0.0f, wide, ctx->videoHeight);
            pressCfg.doublePx = pressFixDoubleRadius(pressCfg.doublePx, ctx->doubleClickDeg, ppd, rect[2]);
        }
        clickHoldStep(&ctx->clickHold, touching && !ctx->triggerSwallowed[h], u, v,
                      ctx->videoWidth, ctx->videoHeight, holdPx, f->now, &u, &v);
        // Native (lane pointer-clicks): the point a press is sent at is the aim
        // from before the pull jolted it; live again the moment the aim leaves
        // 3 px, so drags are not held. Native (lane double-click): after a
        // click the cursor waits on its point while the aim stays within
        // MLXR_DOUBLE_CLICK_DEG at the viewer (at least 24 px) and Windows' double-click time runs
        // (MLXR_DOUBLE_CLICK_MS, 500, press to press), so a second click
        // lands on it with no motion sent in between; leaving the circle
        // ends the wait at once
        pressFixStep(&ctx->pressFix, triggerTouched(ctx, h),
                     pointerButtonsWanted(ctx) != 0, u, v, ctx->videoWidth, ctx->videoHeight,
                     pressCfg, f->now, &u, &v);
    }
    // Native (lane radial-dwell): the host's cursor stays on the dwell's start while its radial menu
    // is up and its click plays; the dot goes on following the head
    float hostU = u, hostV = v;
    xrDwellMenuHostPoint(ctx, f->now, &hostU, &hostV);
    xrPointerToHost(ctx, f->hand + f->on[f->hand] * SRC_COUNT, hostU, hostV, f->out);

    // The ray is only drawn when it lands on something, which is what
    // makes a laser readable rather than a light show
    Vec3 endPoint = wholePoint(ctx, f, f->hand, u, v);
    beamFrom(ctx, f, f->hand, BEAM_BY_SCREEN);
    ctx->beamEnd.x = endPoint.x;
    ctx->beamEnd.y = endPoint.y;
    ctx->beamEnd.z = endPoint.z;
    ctx->beamVisible = f->headValid;
}

// Native (lane wave2-lightgun-gyro, PLAN 2.3): a lightgun's recoil, one short strong pulse through
// the same vibration action the host's rumble uses, on the hand that pulled the trigger. Counted even
// where nothing can be played (no vibration bound), which is what the tests read.
static void recoilPulse(XrCtx* ctx, const InputFrame* f) {
    ctx->recoilPulses++;
    int h = -1;
    for (int k = 0; k < HAND_COUNT; k++) {
        if (ctx->triggerEdge[k]) {
            h = k;
        }
    }
    if (h < 0 && f->hand >= 0 && f->hand < HAND_COUNT) {
        h = f->hand;
    }
    if (h < 0) {
        h = HAND_RIGHT;
    }
    if (ctx->hapticAction == XR_NULL_HANDLE || !ctx->hapticBound
            || ctx->profileKind[h] != PROFILE_CONTROLLER) {
        return;
    }
    XrHapticActionInfo info = { XR_TYPE_HAPTIC_ACTION_INFO };
    info.action = ctx->hapticAction;
    info.subactionPath = ctx->handPaths[h];
    XrHapticVibration vibration = { XR_TYPE_HAPTIC_VIBRATION };
    vibration.duration = LIGHTGUN_RECOIL_NS;
    vibration.frequency = XR_FREQUENCY_UNSPECIFIED;
    vibration.amplitude = LIGHTGUN_RECOIL_AMPLITUDE;
    XrResult res = xrApplyHapticFeedback(ctx->session, &info, (const XrHapticBaseHeader*)&vibration);
    if (ctx->recoilPulses == 1) {
        LOGI("recoil on the %s controller: runtime said %s", h == HAND_LEFT ? "left" : "right",
             xrResultName(res));
    }
    else if (XR_FAILED(res)) {
        LOGW("recoil pulse on the %s controller refused: %s", h == HAND_LEFT ? "left" : "right",
             xrResultName(res));
    }
}

// Works out which host buttons are down, and logs each trigger transition
// Native (lane beam-streak, owner's request): whether the ray on this hover is on one of the
// picture's handles the trigger takes hold of rather than clicks through: the bar or a corner, in
// pointer mode, for a controller or a hand, without the lightgun policy (its trigger shoots)
static int cornerTakesTrigger(XrCtx* ctx, int hover, int hand) {
    return hover == HOVER_CORNER && hand >= 0 && hand < HAND_COUNT && !ctx->padMode
            && lightgunTriggerMayGrab(&ctx->lightgun, 0);
}

static void updateButtons(XrCtx* ctx, InputFrame* f, int hit) {
    int mask = pointerButtonsWanted(ctx);
    // Native (lane wave4-headinput, PLAN 6.5): a dwell click on the picture is the left button
    if (headPointing(ctx) && f->now < ctx->dwellHostUntil) {
        mask |= VR_BUTTON_LEFT;
    }
    // native (lane a11y-2): the headset button's (or the radial menu's) clicks on the picture
    if (headPointing(ctx) && !ctx->assistUi) {
        mask |= (ctx->assistButtons & ASSIST_BTN_LEFT ? VR_BUTTON_LEFT : 0)
                | (ctx->assistButtons & ASSIST_BTN_RIGHT ? VR_BUTTON_RIGHT : 0);
    }
    int prevButtons = ctx->buttonsDown;
    // Native (lane beam-streak, owner's request): a corner is a handle, so no button goes down on
    // it (the trigger takes hold of it in applyGrab). One held from the picture stays held, and the
    // cursor still follows the ray there.
    if (hit && cornerTakesTrigger(ctx, f->hover, f->hand)) {
        hit = 0;
    }
    // A press only counts while aimed at the screen, but a release always
    // does, so walking the pointer off the edge mid drag still lets go
    ctx->buttonsDown = (ctx->buttonsDown & mask) | (hit ? mask : 0);
    // Native (lane wave2-lightgun-gyro, PLAN 2.3): with the lightgun policy a trigger pulled off the
    // picture (the room, the margin round it, the bar under it) can be a right click, and a shot
    // pulses the controller
    {
        int clear = f->hover == HOVER_NONE || f->hover == HOVER_HALO || f->hover == HOVER_BAR || f->hover == HOVER_PASSWIN;
        ctx->buttonsDown = lightgunButtons(&ctx->lightgunReload, &ctx->lightgun, mask, hit, clear,
                                           ctx->buttonsDown);
        if (lightgunRecoilDue(&ctx->lightgun, &ctx->lightgunReload, prevButtons, ctx->buttonsDown)) {
            recoilPulse(ctx, f);
        }
    }
    f->out[IN_BUTTONS] = (float)ctx->buttonsDown;

    // Diagnostics for the click path, one line per transition, so an ordinary
    // click costs two. A release carries the low water mark of the analog
    // value and how many frames it spent under the press threshold, which is
    // what tells a genuine pair of taps from two that merged into one press.
    int rawNow = ctx->triggerDown[HAND_LEFT] || ctx->triggerDown[HAND_RIGHT];
    int leftNow = (ctx->buttonsDown & VR_BUTTON_LEFT) ? 1 : 0;
    if (rawNow != ctx->trigLogRaw || leftNow != ctx->trigLogLeft
            || ctx->triggerDown[HAND_LEFT] != ctx->trigLogDown[HAND_LEFT]
            || ctx->triggerDown[HAND_RIGHT] != ctx->trigLogDown[HAND_RIGHT]) {
        char rel[80];
        rel[0] = '\0';
        for (int h = 0; h < HAND_COUNT; h++) {
            if (ctx->trigLogDown[h] && !ctx->triggerDown[h]) {
                snprintf(rel, sizeof(rel),
                         " up hand=%d holdMin=%.2f dipFrames=%d retaps=%d",
                         h, ctx->triggerHoldMin[h], ctx->triggerDipFrames[h],
                         ctx->triggerRetaps[h]);
            }
        }
        LOGI("trig: raw=%d%d val=%.2f,%.2f swal=%d%d edge=%d%d hit=%d awake=%d left=%d%s",
             ctx->triggerDown[HAND_LEFT], ctx->triggerDown[HAND_RIGHT],
             ctx->triggerValue[HAND_LEFT], ctx->triggerValue[HAND_RIGHT],
             ctx->triggerSwallowed[HAND_LEFT], ctx->triggerSwallowed[HAND_RIGHT],
             ctx->triggerEdge[HAND_LEFT], ctx->triggerEdge[HAND_RIGHT],
             hit ? 1 : 0, ctx->pointerAwake, leftNow, rel);

        ctx->trigLogRaw = rawNow;
        ctx->trigLogLeft = leftNow;
        ctx->trigLogDown[HAND_LEFT] = ctx->triggerDown[HAND_LEFT];
        ctx->trigLogDown[HAND_RIGHT] = ctx->triggerDown[HAND_RIGHT];
    }
}

// Winds the thumbstick into the wheel while the pointer is on the picture.
// With the pause off it scrolls with the ray off the picture as well, wherever
// the host's cursor was left, the way a wheel does, as long as the ray is not
// on something of ours. Native (lane wave2-bind-wire): smooth, in 120ths of a
// notch every frame, sideways too, at the scroll_speed setting, from each
// stick bound to stick:scroll (both by default).
static void updateScroll(XrCtx* ctx, InputFrame* f, int hit) {
    // The sticks are the pad's in gamepad mode, and pressed in for the
    // gamepad shortcut they scroll nothing
    float x = 0.0f, y = 0.0f;
    if (!controllersAway(ctx) && !chordHasStickClick(ctx)) {
        const XrBindTable* t = pointerTable(ctx);
        // Native (lane pointer-clicks): pressing a stick in tilts it, which
        // must not scroll the page under the click
        int clicking = 0;
        for (int h = 0; h < HAND_COUNT; h++) {
            // (the other controller's click is a key, and stops no scroll: lane onehand-160)
            clicking |= ctx->oneHandKeys != h + 1 && ctx->padSeen[h].stickClick && bindPointerClickLive(ctx, h);
        }
        for (int h = 0; h < HAND_COUNT && !clicking; h++) {
            bindStickTilt(t, h, &ctx->padSeen[h], XR_BIND_STICK_SCROLL, &x, &y);
        }
    }
    int offPicture = !sleepOn(ctx) && !xrSteamKbUp(ctx)
            && (f->hover == HOVER_NONE || f->hover == HOVER_HALO || f->hover == HOVER_PASSWIN);
    int v = 0, side = 0;
    if (hit || offPicture) {
        stickScroll(ctx, &ctx->scroll, x, y, f->dt, &v, &side);
    }
    else {
        scrollAccReset(&ctx->scroll);
    }
    f->out[IN_SCROLL] = (float)v;
    f->out[IN_HSCROLL] = (float)side;
}

// Native (lane wave4-headinput, PLAN 6.5): a beam out of the face would be seen
// end on, so the head's pointer is the dot alone: the beam starts where it ends
static void headBeamDotOnly(XrCtx* ctx, const InputFrame* f) {
    if (headPointing(ctx) && f->hand == SRC_GAZE) {
        ctx->beamStart = ctx->beamEnd;
    }
    mouseDot(ctx, f);   // native (lane laser-mouse)
}

// Native (lane hover-line): how far a free beam runs. Between the room grid's tiles (a header, a blank
// one) the ray is at nothing, but the grid is still there, and 4 m of beam was painted right across its
// tiles to a point behind it.
static float freeBeamLength(XrCtx* ctx, const InputFrame* f, int hand, Vec3 d) {
    float w, h, u, v;
    if (!ctx->pickerOpen) {
        return FREE_BEAM_M;
    }
    XrPosef pose = pickerPose(ctx, &w, &h);
    if (!screenProject(f->aimPoses[hand], pose, w, h, 0.0f, 0, &u, &v)
            || u < 0.0f || u > 1.0f || v < 0.0f || v > 1.0f) {
        return FREE_BEAM_M;
    }
    Vec3 start = { ctx->beamStart.x, ctx->beamStart.y, ctx->beamStart.z };
    float to = vecDot(vecSub(screenPoint(u, v, pose, w, h, 0.0f, 0), start), d);
    return to > 0.0f && to < FREE_BEAM_M ? to : FREE_BEAM_M;
}

// Aimed at nothing at all, so the ray runs off into the room rather than
// blinking out. A laser that comes and goes is harder to aim than one that
// always shows where the hand is looking, so the only thing that retires it
// is the controller being put down.
static void beamIntoRoom(XrCtx* ctx, InputFrame* f) {
    if (!ctx->beamVisible && ctx->pointerAwake && f->headValid && !ctx->beamGaze
            && !headPointing(ctx)) {
        int free = f->hand;
        if (free < 0) {
            // Native (lane ray-glitch): the one that pointed last
            free = freeBeamHand(ctx, f);
        }
        if (free >= 0) {
            Vec3 forward = { 0.0f, 0.0f, -1.0f };
            Vec3 d = quatRotate(f->aimPoses[free].orientation, forward);
            beamFrom(ctx, f, free, BEAM_BY_ROOM);
            float length = freeBeamLength(ctx, f, free, d);
            ctx->beamEnd.x = ctx->beamStart.x + d.x * length;
            ctx->beamEnd.y = ctx->beamStart.y + d.y * length;
            ctx->beamEnd.z = ctx->beamStart.z + d.z * length;
            ctx->beamVisible = 1;
            // No target, so no cursor. The dot is what says a click would
            // land somewhere.
            ctx->beamFree = 1;
        }
    }
}

// The head's yaw against the screen, which the virtual surround turns its
// speakers by so the sound stays with the picture. A screen locked to the head
// turns with it, so there the answer is always 0; a room hangs the picture on
// its wall whatever the lock says. A frame that cannot place the head keeps
// the last answer rather than snapping the sound back to the front.
static void updateAudioYaw(XrCtx* ctx, int headLocked) {
    if (headLocked && roomEffective(ctx) <= 0) {
        ctx->audioYaw = 0.0f;
        return;
    }
    if (!ctx->sessionRunning || !ctx->placementValid) {
        return;
    }
    XrSpaceLocation head = { XR_TYPE_SPACE_LOCATION };
    if (XR_SUCCEEDED(xrLocateSpace(ctx->viewSpace, ctx->localSpace,
                                   ctx->predictedDisplayTime, &head))
            && (head.locationFlags & XR_SPACE_LOCATION_ORIENTATION_VALID_BIT) != 0) {
        ctx->audioYaw = yawBetween(head.pose.orientation, xrSplitFacing(ctx));   // the screen, or a split's middle
    }
}

// What head aim is doing, as the log says it. A frame dropped for a jump or a
// recentre, or one turning slower than the dead zone, is still head aim on.
static int headAimDoing(int what) {
    return what == HEAD_AIM_OFF || what == HEAD_AIM_PAUSED || what == HEAD_AIM_LOST
            ? what : HEAD_AIM_SENT;
}

// Native (lane wave4-headinput, PLAN 4.4): the log's name for what turns the mouse
static const char* headMouseName(int who) {
    return who == HEAD_MOUSE_LOOK ? "head-look" : "head aim";
}

// Head aim: with the screen locked to the head, the head's turn since the last
// frame goes to the host as relative mouse motion, in IN_MOUSE_DX and DY.
// Measured off the head in the local space, since the screen turns with it.
// Ahead of the early returns in the input pass, as it needs neither the
// pointer nor the controllers, but paused while a panel is up, so the panel
// can be looked at without turning the game, and while the session is not
// focused or the splash is up. Native (lane wave4-headinput, PLAN 4.4):
// head-look runs through the same step in pointer mode with the screen locked
// to the head or a room up (headMouseWho; head aim wins where both could), at
// its own pixels a degree, and pauses while its hold is down.
static void updateHeadAim(XrCtx* ctx, int headLocked, float* out) {
    int who = headMouseWho(headAimSwitchOn(ctx->headAimSetting, ctx->headAimFlipped),
                           ctx->headLookOn, !ctx->padMode, headLocked, roomEffective(ctx) > 0);
    int active = who != HEAD_MOUSE_OFF;
    int paused = !ctx->sessionRunning || ctx->sessionState != XR_SESSION_STATE_FOCUSED || ctx->headsetOff
            || ctx->splash.phase != SPLASH_GONE || !ctx->placementValid || panelUp(ctx)
            || (who == HEAD_MOUSE_LOOK && ctx->headLookHold)
            || ctx->motion.live   // native (lane motionaim-160): one thing turns the mouse
            || xrSteamKbUp(ctx);   // native (lane steamkb-160): a look at the keys is no aim
    int tracked = 0;
    float yaw = 0.0f;
    float pitch = 0.0f;
    if (active && !paused) {
        // A held orientation is not a tracked one, and turning from it to the
        // real one when tracking comes back would read as a turn
        const XrSpaceLocationFlags needed = XR_SPACE_LOCATION_ORIENTATION_VALID_BIT
                | XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT;
        XrSpaceLocation head = { XR_TYPE_SPACE_LOCATION };
        tracked = XR_SUCCEEDED(locateSpace(ctx, ctx->viewSpace, ctx->localSpace,
                                           ctx->predictedDisplayTime, &head))
                && (head.locationFlags & needed) == needed;
        if (tracked) {
            headAimAngles(head.pose.orientation, &yaw, &pitch);
        }
    }
    // Every frame up to the one shown once the recentre has landed is
    // dropped, whether or not head aim is on to see it
    int recentred = ctx->headAimRecentring;
    ctx->spaceRecentred = recentred;   // native (1.6.0): for gyro_mouse, later in the frame
    if (recentred && ctx->predictedDisplayTime >= ctx->headAimRecentreAt) {
        ctx->headAimRecentring = 0;
    }
    // A switch between the two starts afresh, so one's pixels owed never go
    // out at the other's rate
    if (active && ctx->headMouseWho != HEAD_MOUSE_OFF && who != ctx->headMouseWho) {
        headAimReset(&ctx->headAim);
    }

    int dx = 0;
    int dy = 0;
    float sensitivity = (float)(who == HEAD_MOUSE_LOOK ? ctx->headLookPxDeg
                                                       : ctx->headAimSensitivity);
    int what = headAimStep(&ctx->headAim, headAimBlocked(active, paused, tracked, recentred),
                           yaw, pitch, ctx->predictedDisplayTime,
                           sensitivity, (float)ctx->headAimDeadZone,
                           &dx, &dy);
    int whoWas = ctx->headMouseWho;
    ctx->headAimActive = active;
    if (active) {
        ctx->headMouseWho = who;
    }
    out[IN_HEAD_AIM] = active ? 1.0f : 0.0f;
    out[IN_MOUSE_DX] = (float)dx;
    out[IN_MOUSE_DY] = (float)dy;

    // On and off go in the file, the comings and goings in between only to
    // logcat, since a panel opening pauses it every time
    int doing = headAimDoing(what);
    if (doing != ctx->headAimSaid || (active && who != whoWas)) {
        int wasOn = ctx->headAimSaid >= 0 && ctx->headAimSaid != HEAD_AIM_OFF;
        if (doing == HEAD_AIM_OFF) {
            if (wasOn) {
                LOGEV("%s off", headMouseName(whoWas));
            }
            ctx->headMouseWho = HEAD_MOUSE_OFF;
        }
        else {
            if (!wasOn || who != whoWas) {
                LOGEV("%s on: %d px a degree, dead zone %d deg/s", headMouseName(who),
                      (int)sensitivity, ctx->headAimDeadZone);
            }
            LOGI("%s %s", headMouseName(who), doing == HEAD_AIM_SENT ? "measuring the head"
                                : doing == HEAD_AIM_PAUSED
                                ? (who == HEAD_MOUSE_LOOK && ctx->headLookHold
                                   ? "paused while its hold is down"
                                   : "paused while a panel is up or the session is not focused")
                                : "waiting for the head to be tracked");
        }
        ctx->headAimSaid = doing;
        ctx->headAimSentX = 0;
        ctx->headAimSentY = 0;
        ctx->headAimCountNs = ctx->predictedDisplayTime;
    }
    if (what == HEAD_AIM_JUMPED) {
        LOGI("%s dropped a frame turning faster than a head can", headMouseName(who));
    }
    if (doing == HEAD_AIM_SENT) {
        ctx->headAimSentX += dx;
        ctx->headAimSentY += dy;
        if (ctx->predictedDisplayTime - ctx->headAimCountNs >= HEAD_AIM_COUNT_NS) {
            if (ctx->headAimSentX != 0 || ctx->headAimSentY != 0) {
                LOGI("%s moved the mouse %ld, %ld px in %.0f s", headMouseName(who),
                     ctx->headAimSentX, ctx->headAimSentY,
                     (ctx->predictedDisplayTime - ctx->headAimCountNs) / 1e9);
            }
            ctx->headAimSentX = 0;
            ctx->headAimSentY = 0;
            ctx->headAimCountNs = ctx->predictedDisplayTime;
        }
    }
}

// Native (lane wave4-headinput, PLAN 4.4): see xr_native.h
void xrSetHeadLook(XrCtx* ctx, int on, int pxDeg) {
    if (ctx == NULL) {
        return;
    }
    ctx->headLookOn = on ? 1 : 0;
    ctx->headLookPxDeg = headLookSensitivityClamp(pxDeg);
    LOGEV("head-look %s at the start of the session, %d px a degree", on ? "on" : "off",
          ctx->headLookPxDeg);
}

// Native (lane headinput-finish, PLAN 4b.10): see xr_native.h
void xrSetMouseMode(XrCtx* ctx, int mode) {
    if (ctx == NULL) {
        return;
    }
    mode = mode == MOUSE_MODE_RELATIVE ? MOUSE_MODE_RELATIVE : MOUSE_MODE_ABSOLUTE;
    if (mode != ctx->mouseMode) {
        // the first frame in the other mode only takes the point
        pointerNudgeReset(&ctx->headAimNudge);
    }
    ctx->mouseMode = mode;
    if (mode == MOUSE_MODE_RELATIVE) {
        LOGEV("mouse mode relative: the ray sends how far its point moves, not where it is");
    }
}

// Native (1.6.0): see xr_native.h
void xrSetPadTune(XrCtx* ctx, const PadTune* tune) {
    if (ctx == NULL) {
        return;
    }
    ctx->padTune = *tune;
    padTuneClamp(&ctx->padTune);
}

// Native (1.6.0): see xr_native.h
void xrSetMouseSpeed(XrCtx* ctx, int percent) {
    if (ctx == NULL) {
        return;
    }
    ctx->mouseSpeed = mouseSpeedClamp(percent);
}

// Native (lane wave4-headinput, PLAN 6.5): see xr_native.h
void xrSetPointerSource(XrCtx* ctx, int source, int dwellMs) {
    if (ctx == NULL) {
        return;
    }
    ctx->pointerSource = source >= 0 && source < POINTER_SOURCE_COUNT ? source
                                                                      : POINTER_SOURCE_CONTROLLER;
    ctx->headDwellMs = dwellMsClamp(dwellMs);
    dwellReset(&ctx->dwell);
    ctx->dwellFraction = -1.0f;
    xrDwellMenuReset(ctx);   // native (lane radial-dwell)
    resetHeadPointFilter(ctx);
    gazeFallReset(&ctx->gazeFall);
    if (ctx->pointerSource != POINTER_SOURCE_CONTROLLER) {
        LOGEV("pointer source %s%s", ctx->pointerSource == POINTER_SOURCE_HEAD ? "head" : "eyes (the head while they are lost)",
              ctx->headDwellMs > 0 ? ", dwell click" : "");
        if (ctx->headDwellMs > 0) {
            LOGEV("dwell click after %d ms resting within %.1f degrees", ctx->headDwellMs,
                  accessDwellToleranceDeg(ctx->pointerSource));
        }
    }
}

// Native (lane wave4-headinput, PLAN 4.5): see xr_native.h
void xrSetOpentrack(XrCtx* ctx, int on, const char* host, int port) {
    if (ctx == NULL) {
        return;
    }
    ctx->opentrackOn = on ? 1 : 0;
    snprintf(ctx->opentrackHost, sizeof(ctx->opentrackHost), "%s", host != NULL ? host : "");
    ctx->opentrackPort = opentrackPortClamp(port);
    if (on) {
        LOGEV("opentrack on: the head pose to %s, UDP port %d, while streaming",
              ctx->opentrackHost[0] ? ctx->opentrackHost : "the stream's PC", ctx->opentrackPort);
    }
}

// Native (lane wave4-headinput, PLAN 4.5): the head pose to opentrack, every frame while streaming.
// The head in the local space at the frame's display time; a frame without a placed and turned head
// sends nothing (opentrack holds the last pose). The send drops rather than waits.
void xrOpentrackFrame(XrCtx* ctx) {
    int want = ctx->opentrackOn && ctx->streaming && ctx->sessionRunning;
    if (!want) {
        if (ctx->opentrackLive) {
            LOGEV("opentrack stopped after %ld packets", ctx->opentrackSent);
            mlxr_opentrack_close();
            ctx->opentrackLive = 0;
            ctx->opentrackSent = 0;
        }
        return;
    }
    ctx->opentrackLive = 1;
    const XrSpaceLocationFlags needed = XR_SPACE_LOCATION_ORIENTATION_VALID_BIT
            | XR_SPACE_LOCATION_POSITION_VALID_BIT;
    XrSpaceLocation head = { XR_TYPE_SPACE_LOCATION };
    if (XR_FAILED(locateSpace(ctx, ctx->viewSpace, ctx->localSpace, ctx->predictedDisplayTime,
                              &head))
            || (head.locationFlags & needed) != needed) {
        return;
    }
    OpentrackPose pose;
    uint8_t pkt[OPENTRACK_PACKET_BYTES];
    opentrackFromPose(head.pose, &pose);
    opentrackPack(&pose, pkt);
    if (mlxr_opentrack_send(ctx->opentrackHost, ctx->opentrackPort, pkt, sizeof(pkt)) == 1) {
        if (ctx->opentrackSent == 0) {
            char to[80];
            mlxr_opentrack_target(to, sizeof(to));
            LOGEV("opentrack: the head pose goes to %s every frame", to);
        }
        ctx->opentrackSent++;
    }
}

// Native (lane wave4-headinput), for the tests: see xr_native.h
void xrHeadMouseFrame(XrCtx* ctx, int headLocked, float* out) {
    ctx->inputFrames++;
    updateHeadAim(ctx, headLocked, out);
}

static void readRuntimePadHand(XrCtx* ctx, int h, PadHand* p);

// One controller as the pad reads it, all zero for a hand without one. Read
// whole in pointer mode too, since the shortcuts are made of its controls.
static void readPadHand(XrCtx* ctx, int h, PadHand* p) {
    memset(p, 0, sizeof(*p));
    // Native (lane steam-controller): the Steam Controller's buttons are the right controller's whichever
    // hand its ray is on, so a binding of theirs is one place; the trigger, the grip and the stick stay
    // with the ray. A right controller of the Frame's beside it keeps its own.
    const ScHand* steam = steamHand(ctx, HAND_LEFT) != NULL ? steamHand(ctx, HAND_LEFT) : steamHand(ctx, HAND_RIGHT);
    if (ctx->profileKind[h] == PROFILE_CONTROLLER && steamHand(ctx, h) != NULL) {
        p->grip = steam->grip;
        p->trigger = steam->trigger;
        p->stickX = steam->stick.x;
        p->stickY = steam->stick.y;
        p->stickClick = steam->stickClick;
    }
    else if (ctx->profileKind[h] == PROFILE_CONTROLLER) {
        readRuntimePadHand(ctx, h, p);
    }
    if (h == HAND_RIGHT && steam != NULL) {
        p->frame = 1;
        p->lower |= steam->a;
        p->upper |= steam->b;
        p->faceX |= steam->x;
        p->faceY |= steam->y;
        p->start |= steam->menu;
        p->bumper |= steam->bumper;
    }
}

static void readRuntimePadHand(XrCtx* ctx, int h, PadHand* p) {
    p->grip = actionFloat(ctx, ctx->grabAction, h);
    p->menu = h == HAND_LEFT && actionBool(ctx, ctx->menuAction, h);
    p->trigger = actionFloat(ctx, ctx->triggerAction, h);
    XrVector2f stick = actionVec2(ctx, ctx->scrollAction, h);
    p->stickX = stick.x;
    p->stickY = stick.y;
    p->stickClick = actionBool(ctx, ctx->toggleAction, h);
    p->lower = actionBool(ctx, ctx->rightClickAction, h);
    p->upper = actionBool(ctx, ctx->middleClickAction, h);
    if (ctx->onFrame[h]) {
        p->frame = 1;
        p->bumper = actionBool(ctx, ctx->padBumperAction, h);
        if (h == HAND_RIGHT) {
            p->faceX = actionBool(ctx, ctx->padXAction, h);
            p->faceY = actionBool(ctx, ctx->padYAction, h);
            p->start = actionBool(ctx, ctx->padStartAction, h);
        }
        else {
            p->dpadUp = actionBool(ctx, ctx->padUpAction, h);
            p->dpadLeft = actionBool(ctx, ctx->padLeftAction, h);
        }
    }
}

// The pad is plugged in on the host in gamepad mode while a controller is in
// either hand. Put both down and the hands take over, and it comes out until
// one is picked up again.
static int padPlugged(XrCtx* ctx) {
    // Native (lane steam-controller): never for the Steam Controller, which has the hand until the frame
    // after the mode changes and plays as the pad it is
    int there = 0;
    for (int h = 0; h < HAND_COUNT; h++) {
        there |= ctx->profileKind[h] == PROFILE_CONTROLLER && !ctx->steam.hand[h].on;
    }
    return ctx->padMode && there;
}

static void gyroMouseFrame(XrCtx* ctx, int live);
// Native (lane motionaim-160): motion aim's part of updatePad and restPad
static void motionFrame(XrCtx* ctx, int64_t now, float* out);
static void motionRest(XrCtx* ctx);
static void padStartFrame(XrCtx* ctx);   // native (lane ft-aim)

// The pad as it goes to Java: at rest unless live, with anything still held
// from before it was live kept off until let go, and the comings and goings
// logged
static void settlePad(XrCtx* ctx, int plugged, int live, PadState* s, const char* why) {
    if (!plugged || !live) {
        padRest(s);
        if (plugged && !ctx->padResting) {
            LOGI("gamepad resting: %s", why);
        }
        ctx->padResting = 1;
    }
    else if (ctx->padResting) {
        // A press that was for a panel or for the switch, or for the pointer
        // before it, is not the game's
        ctx->padHeld = padHeldIn(s);
        ctx->padResting = 0;
        LOGI("gamepad live%s", ctx->padHeld != 0 ? ", holding back what is still down" : "");
    }
    padHoldBack(&ctx->padHeld, s);

    if (plugged != ctx->padAttached) {
        if (plugged) {
            LOGEV("gamepad plugged in: the controllers are one Xbox pad on the host");
        }
        else {
            LOGEV("gamepad unplugged: %s", ctx->padMode ? "no controller in either hand"
                                                        : "pointer mode");
        }
        ctx->padAttached = plugged;
    }
    // Only the buttons, since the sticks and triggers move every frame
    if (s->buttons != ctx->padButtonsSaid) {
        LOGI("gamepad buttons 0x%04x, triggers %d %d", s->buttons, s->leftTrigger,
             s->rightTrigger);
        ctx->padButtonsSaid = s->buttons;
    }
    ctx->pad = *s;
    int64_t padNow = nowNs();
    xrPadBridgeFrame(plugged, s, padNow); // native: to the host (upstream: reportXrPad in Java)
    xrPadGyroFrame(ctx, plugged, live, padNow);
    gyroMouseFrame(ctx, plugged && live);   // native (1.6.0)
}

// Nothing is read this frame, so the pad lets go of everything and the switch
// starts again, but stays plugged in: a moment without focus is no reason for
// a game to lose its pad
static void restPad(XrCtx* ctx, const char* why) {
    PadState s;
    padRest(&s);
    padToggleReset(&ctx->padToggle);
    padChordReset(&ctx->padChord, ctx->padChord.parts);
    padGuideReset(&ctx->padGuide);
    settlePad(ctx, padPlugged(ctx), 0, &s, why);
    motionRest(ctx);
    // Native (lane wave2-bind-wire): and the bindings let go of their keys
    bindRest(ctx, NULL);
}

// One controller's vibration as the frame asks: a pulse at the host's level,
// or stopped. The first pulse on each controller after the host starts a
// rumble says how the runtime took it, and so does any failure.
static void hapticOut(XrCtx* ctx, int h, int action, float amp) {
    XrHapticActionInfo info = { XR_TYPE_HAPTIC_ACTION_INFO };
    info.action = ctx->hapticAction;
    info.subactionPath = ctx->handPaths[h];
    const char* side = h == HAND_LEFT ? "left" : "right";
    if (action == PAD_RUMBLE_APPLY) {
        XrHapticVibration vibration = { XR_TYPE_HAPTIC_VIBRATION };
        vibration.duration = PAD_RUMBLE_PULSE_NS;
        vibration.frequency = XR_FREQUENCY_UNSPECIFIED;
        vibration.amplitude = amp;
        XrResult res = xrApplyHapticFeedback(ctx->session, &info,
                                             (const XrHapticBaseHeader*)&vibration);
        ctx->rumblePulses++;
        if (!ctx->rumbleResultSaid[h]) {
            ctx->rumbleResultSaid[h] = 1;
            LOGI("rumble on the %s controller at %.2f for %ld ms: runtime said %s", side, amp,
                 (long)(PAD_RUMBLE_PULSE_NS / 1000000LL), xrResultName(res));
        }
        else if (XR_FAILED(res)) {
            LOGW("rumble pulse on the %s controller refused: %s", side, xrResultName(res));
        }
        return;
    }
    XrResult res = xrStopHapticFeedback(ctx->session, &info);
    LOGI("rumble stopped on the %s controller: runtime said %s", side, xrResultName(res));
}

// The host's rumble onto whichever controllers are the pad's this frame, live
// being 0 where nothing is read this frame, which stops them. What the host
// asked for stands while the pad is plugged in and goes when it comes out.
static void updateRumble(XrCtx* ctx, int live) {
    // Whether the host's rumble reaches us at all, the one line to look for in the log when
    // nothing is felt: said once per stream, before anything below can hold it back
    RumbleWord first;
    if (rumbleTakeFirst(rumbleGlobal(), &first)) {
        LOGI("rumble: the host's first request: low motor %u, high motor %u, left trigger %u, "
             "right trigger %u (of 65535); %s; haptic action %s",
             (unsigned)first.low, (unsigned)first.high, (unsigned)first.leftTrigger,
             (unsigned)first.rightTrigger,
             ctx->padAttached ? "gamepad mode is on, the controllers are the pad"
                              : "gamepad mode is off, so nothing is felt until it is on",
             ctx->hapticBound ? "bound" : "not bound");
    }
    if (ctx->hapticAction == XR_NULL_HANDLE || !ctx->hapticBound) {
        return;
    }
    int on[HAND_COUNT];
    int action[HAND_COUNT];
    float amp[HAND_COUNT];
    for (int h = 0; h < HAND_COUNT; h++) {
        on[h] = live && ctx->padAttached && ctx->profileKind[h] == PROFILE_CONTROLLER
                && ctx->padTune.rumble[h] > 0;
    }
    // Native: the host's rumble arrives on moonlight-common-c's thread into
    // input/rumble (upstream: XrRenderer.setRumble's lock and handshake); the
    // pulses are upstream's padRumbleStep inside rumblePoll.
    RumbleRequest rq[HAND_COUNT];
    rumblePoll(rumbleGlobal(), on, nowNs(), rq);
    for (int h = 0; h < HAND_COUNT; h++) {
        action[h] = rq[h].action;
        amp[h] = rq[h].amplitude * ((float)ctx->padTune.rumble[h] / 100.0f);
    }
    for (int h = 0; h < HAND_COUNT; h++) {
        if (action[h] != PAD_RUMBLE_KEEP) {
            hapticOut(ctx, h, action[h], amp[h]);
        }
    }
    if (!ctx->padAttached && ctx->rumbleOn) {
        LOGI("rumble from the host dropped after %ld pulses: the pad is out", ctx->rumblePulses);
        ctx->rumbleOn = 0;
        padRumbleReset(&ctx->rumble);
        rumbleReset(rumbleGlobal());
    }
}

// The parts of a chord as the log names them
static const char* chordPartNames(int parts, char* buf, size_t size) {
    static const char* names[PAD_PART_COUNT] = { "L3", "R3", "LT", "RT", "left grip",
                                                 "right grip" };
    size_t used = 0;
    buf[0] = '\0';
    for (int i = 0; i < PAD_PART_COUNT && used < size; i++) {
        if (parts & (1 << i)) {
            used += snprintf(buf + used, size - used, "%s%s", used > 0 ? ", " : "", names[i]);
        }
    }
    return parts != 0 ? buf : "nothing";
}

// The chord shortcuts in the log, so a held back press can be told from one
// that never came
static void logChord(XrCtx* ctx, int event, const PadState* rawPad) {
    char held[64], tapped[64];
    const PadChord* c = &ctx->padChord;
    if (event == PAD_CHORD_FORMING) {
        LOGI("gamepad shortcut: holding back %s while it may be %s (%s mode)",
             chordPartNames(c->held, held, sizeof(held)), padShortcutName(ctx->padShortcut),
             ctx->padMode ? "gamepad" : "pointer");
    }
    else if (event == PAD_CHORD_ABANDONED) {
        LOGI("gamepad shortcut given up after %ld ms: %s goes through now, %s as a tap; "
             "the pad as read 0x%04x, triggers %d %d",
             (long)((nowNs() - c->startNs) / 1000000L),
             chordPartNames(c->stirred, held, sizeof(held)),
             chordPartNames(c->replay, tapped, sizeof(tapped)), rawPad->buttons,
             rawPad->leftTrigger, rawPad->rightTrigger);
    }
    else if (event == PAD_CHORD_FIRED) {
        LOGI("gamepad shortcut held %ld ms, %s kept back until let go",
             (long)(PAD_CHORD_HOLD_NS / 1000000L), chordPartNames(c->taken, held, sizeof(held)));
    }
}

// Native (owner's request): both sticks while something is held, and each after
// until it is let back to the middle, are the hold's, so neither reaches the PC
// in either mode: the bindings (their directions, stick:mouse, stick:scroll),
// the pointer's scroll and gamepad mode's pad all read seen, where they rest.
// The hold reads the sticks itself (grabSticks).
void xrGrabKeepSticks(XrCtx* ctx, const PadHand* raw, PadHand* seen) {
    for (int h = 0; h < HAND_COUNT; h++) {
        if (ctx->grabMode != GRAB_NONE) {
            ctx->grabStickKept[h] = 1;
        }
        else if (fabsf(raw[h].stickX) <= GRAB_PUSH_DEADZONE
                 && fabsf(raw[h].stickY) <= GRAB_PUSH_DEADZONE) {
            ctx->grabStickKept[h] = 0;
        }
        if (ctx->grabStickKept[h]) {
            seen[h].stickX = 0.0f;
            seen[h].stickY = 0.0f;
        }
    }
}

// Gamepad mode's pass, after the actions are synced and before anything
// points. The shortcut chosen switches modes in either one, and only that one:
// the left menu button held with the left grip, or a chord, whose parts are
// held back from the pad and the pointer while it forms. In gamepad mode both
// controllers become the pad, which rests while a panel is up: the
// controllers cannot reach one, and whatever reaches it must not land in the
// game.
static void updatePad(XrCtx* ctx, float* out) {
    PadHand* raw = ctx->padRead;
    for (int h = 0; h < HAND_COUNT; h++) {
        readPadHand(ctx, h, &raw[h]);
    }
    // A chord needs a controller in each hand, and holds nothing back without
    int parts = ctx->profileKind[HAND_LEFT] == PROFILE_CONTROLLER
            && ctx->profileKind[HAND_RIGHT] == PROFILE_CONTROLLER
            ? padChordParts(ctx->padShortcut) : 0;
    if (parts != ctx->padChord.parts) {
        padChordReset(&ctx->padChord, parts);
    }
    int64_t now = nowNs();
    int chord = padChordStep(&ctx->padChord, &raw[HAND_LEFT], &raw[HAND_RIGHT], now);
    // Native (lane wave2-bind-wire): kept for the bindings
    PadHand* seen = ctx->padSeen;
    padChordApply(&ctx->padChord, &raw[HAND_LEFT], &raw[HAND_RIGHT], &seen[HAND_LEFT],
                  &seen[HAND_RIGHT]);
    xrGrabKeepSticks(ctx, raw, seen);
    // Native (lane deck-160): a trigger that may press the PC Keys sheet is the sheet's or the game's, never both
    for (int h = 0; h < HAND_COUNT; h++) {
        int presses = h == keysPresser(ctx)
                || (ctx->pcKeysPosition == PC_KEYS_FLOAT && ctx->profileKind[h] == PROFILE_CONTROLLER);
        if (presses && wristKeysHold(&ctx->keysPress[h], (ctx->keysOver & (1 << h)) != 0, raw[h].trigger)
                && controllersAway(ctx)) {
            seen[h].trigger = 0.0f;
        }
    }
    for (int h = 0; h < HAND_COUNT; h++) {
        ctx->padGrip[h] = padGripDown(seen[h].grip, ctx->padGrip[h]);
    }
    if (chord != PAD_CHORD_NOTHING) {
        PadState rawPad;
        int rawGrips[HAND_COUNT] = { raw[HAND_LEFT].grip >= PAD_GRIP_ON,
                                     raw[HAND_RIGHT].grip >= PAD_GRIP_ON };
        padMapGrips(&raw[HAND_LEFT], &raw[HAND_RIGHT], rawGrips, 1, ctx->padDeadzone,
                    ctx->padGripMode, &rawPad);
        logChord(ctx, chord, &rawPad);
    }

    // The menu button is Start unless its own shortcut is the one chosen and
    // has it
    int startOk = 1;
    int menuGrip = ctx->padShortcut == PAD_SHORTCUT_MENU_GRIP
            && padToggleStep(&ctx->padToggle, raw[HAND_LEFT].menu, ctx->padGrip[HAND_LEFT], now,
                             &startOk);
    if (menuGrip || chord == PAD_CHORD_FIRED) {
        // Native (lane motionaim-160): the pointer's other mode is motion aim while that is on
        int next = motionAimShortcut(ctx->padMode ? XR_BIND_MODE_GAMEPAD
                                     : ctx->motion.on ? XR_BIND_MODE_MOTION : XR_BIND_MODE_POINTER,
                                     ctx->motion.setting);
        if (next == XR_BIND_MODE_MOTION) {
            xrMotionAimSet(ctx, 1, padShortcutName(ctx->padShortcut));
            ctx->padPutAway = 1;
        }
        else {
            setPadMode(ctx, next == XR_BIND_MODE_GAMEPAD, padShortcutName(ctx->padShortcut));
        }
    }
    ctx->padStartOk = startOk;
    padStartFrame(ctx);
    motionFrame(ctx, now, out);

    PadState s;
    padMapTuned(&ctx->padTune, &seen[HAND_LEFT], &seen[HAND_RIGHT], ctx->padGrip, startOk,
                ctx->padDeadzone, ctx->padGripMode, &s);
    int plugged = padPlugged(ctx);
    // Native (lane wave2-bind-wire): the bindings' keys and app commands, and
    // the pad itself from them once they are not the defaults
    if (ctx->padMode) {
        bindPadStep(ctx, startOk, !plugged || panelUp(ctx) || xrSteamKbUp(ctx), now, &s, out);
    }
    // The Guide chord, left View with right Menu: only the pad's, so the pointer's frames
    // neither start nor log one. Native (lane wave2-bind-wire): unless the
    // bindings took the chord away or gave it another meaning
    if (ctx->padMode && (!ctx->bindPadCustom || ctx->bindGuideHold)) {
        if (padGuideStep(&ctx->padGuide, &s, now)) {
            LOGI("gamepad: Guide button (left View + right Menu held %ld ms), Start and Back "
                 "kept off until let go", (long)(PAD_GUIDE_HOLD_NS / 1000000L));
        }
    }
    else {
        padGuideReset(&ctx->padGuide);
    }
    settlePad(ctx, plugged, plugged && !panelUp(ctx) && !xrSteamKbUp(ctx), &s, "a panel is up");
}

// Native (lane steam-controller), for the tests: see xr_native.h
void xrPadStep(XrCtx* ctx) {
    float out[IN_SLOTS];
    memset(out, 0, sizeof(out));
    updatePad(ctx, out);
}

// The panels go when the controllers go to the pad, since nothing on them can
// reach a panel any more, and whatever the pointer was holding is let go
static void padPutPanelsAway(XrCtx* ctx, float* out) {
    if (!ctx->padPutAway) {
        return;
    }
    ctx->padPutAway = 0;
    if (ctx->cogDragSlider >= 0) {
        cogDragEnded(ctx, out);
    }
    if (ctx->grabMode != GRAB_NONE) {
        ctx->poseDirty |= ctx->grabMode != GRAB_COGMOVE;   // native (lane ft-aim)
        ctx->grabMode = GRAB_NONE;
        ctx->grabByGaze = 0;
    }
    if (panelUp(ctx)) {
        LOGI("gamepad mode put the panels away");
    }
    ctx->cogOpen = 0;
    ctx->pickerOpen = 0;
    ctx->kbOpen = 0;
    ctx->exitConfirmOpen = 0;
    ctx->reportOpen = 0;
    ctx->hintOpen = 0;   // native (1.3.3): a question put away unanswered is a Cancel
    ctx->kofiOpen = 0;
    ctx->hostOpen = 0;
    ctx->hostEditStep = XR_HOSTEDIT_NONE;   // or a macro's keyboard, gone, brings its page back
    ctx->stereoPickOpen = 0;
    ctx->stereoHold.on = 0;
    ctx->buttonsDown = 0;
}

// A room's size left by a corner goes to the preference once the grab is over,
// however it ended, on the first frame with the setting slot free. A room gone
// from under it in the meantime leaves nothing to write it to.
static void emitRoomScreen(XrCtx* ctx, float* out) {
    int style = ctx->roomScreenUnsaved;
    if (style == 0 || ctx->grabMode == GRAB_RESIZE || out[IN_SETTING] >= 0.0f) {
        return;
    }
    ctx->roomScreenUnsaved = 0;
    if (style != roomEffective(ctx)) {
        return;
    }
    out[IN_SETTING] = (float)SETTING_ROOM_SCREEN;
    out[IN_SETTING_VALUE] = (float)roomScreenPercent(ctx, style);
    LOGEV("room %d screen percent %d from a corner", style, roomScreenPercent(ctx, style));
}

// The slots read off state rather than written as things happen, filled last
// so they say what this frame left, then the lot to Java
static void handBack(XrCtx* ctx, float* out) {
    int readouts[READOUT_VALUES];
    for (int i = 0; i < READOUT_VALUES; i++) {
        readouts[i] = -1;
    }
    out[IN_SETTING_ROOM] = -1.0f;
    out[IN_STEREO] = 0.0f;
    out[IN_TOAST] = -1.0f;
    out[IN_TOAST_ARG] = 0.0f;
    out[IN_CLICK] = 0.0f;
    for (int m = 0; m < MARK_VALUES; m++) {
        out[IN_MARKS + m] = -1.0f;
    }
    out[IN_COG_OPEN] = 0.0f;
    out[IN_KB_MODS] = 0.0f;
    out[IN_KB_SHEET] = -1.0f;
    out[IN_REPORT_ZONE] = -1.0f;
    if (ctx != NULL) {
        // Native (lane wave2-bind-wire): the bindings' wheel notches and
        // stick:mouse on top of the pointer's, and gamepad mode's mouse buttons
        out[IN_SCROLL] += (float)ctx->bindWheelV;
        out[IN_HSCROLL] += (float)ctx->bindWheelH;
        out[IN_MOUSE_DX] += (float)ctx->bindMouseDX;
        out[IN_MOUSE_DY] += (float)ctx->bindMouseDY;
        ctx->bindWheelV = 0;
        ctx->bindWheelH = 0;
        ctx->bindMouseDX = 0;
        ctx->bindMouseDY = 0;
        if (controllersAway(ctx) && ctx->bindPadMouse != 0) {
            out[IN_BUTTONS] = (float)((int)out[IN_BUTTONS] | ctx->bindPadMouse);
        }
        out[IN_PAD] = ctx->padAttached ? 1.0f : 0.0f;
        out[IN_PAD_BUTTONS] = (float)ctx->pad.buttons;
        out[IN_PAD_LT] = (float)ctx->pad.leftTrigger;
        out[IN_PAD_RT] = (float)ctx->pad.rightTrigger;
        out[IN_PAD_LX] = (float)ctx->pad.leftX;
        out[IN_PAD_LY] = (float)ctx->pad.leftY;
        out[IN_PAD_RX] = (float)ctx->pad.rightX;
        out[IN_PAD_RY] = (float)ctx->pad.rightY;
        out[IN_REPORT_ZONE] = ctx->reportOpen ? (float)ctx->reportHoverZone : -1.0f;
        // Native: the Full keyboard's held key, repeat and modifiers
        xrKeyboardFrame(ctx, out, nowNs(), ctx->inputReady && !ctx->headsetOff
                        && ctx->sessionState == XR_SESSION_STATE_FOCUSED);
        // However the keyboard went away, it lets go of what it held
        if (!ctx->kbOpen && ctx->kbMods != 0) {
            LOGI("keyboard modifiers %d -> 0, keyboard closed", ctx->kbMods);
            ctx->kbMods = 0;
        }
        out[IN_KB_MODS] = (float)(ctx->kbMods | xrHostHoldMods(&ctx->hostHold));
        out[IN_KB_SHEET] = ctx->kbOpen ? (float)ctx->kbState : -1.0f;
        out[IN_CLICK] = ctx->clickPending ? 1.0f : 0.0f;
        ctx->clickPending = 0;
        // The option rows' choices while their tab is up, fading out included
        int showing = ctx->cogOpen || ctx->panelFades[FADE_COG].level > 0.0f;
        out[IN_COG_OPEN] = showing ? 1.0f : 0.0f;
        for (int m = 0; showing && m < COG_OPTION_COUNT; m++) {
            int tab, row;
            if (cogOptionRow(m, &tab, &row) && tab == ctx->cogTab) {
                // A greyed row has nothing in force to ring
                // Native (1.3.4): and Show controllers in passthrough before its sheet's I Understand
                int greyed = !cogRowLive(ctx, tab, row)
                        || (m == COG_OPTION_CONTROLLERS && xrPassthroughHidesModels(ctx));
                out[IN_MARKS + m] = greyed ? -1.0f : (float)cogOptionValue(ctx, m, ctx->headLockedPref);
            }
        }
        // The next notice goes up once its turn comes and the splash has
        // gone, and Java draws it the same frame. Native (1.3.3 final): and
        // while SteamVR's own menu has the headset (not focused) it waits for
        // the way back
        Notice up;
        int noticeHeld = ctx->splash.phase != SPLASH_GONE || ctx->sessionState != XR_SESSION_STATE_FOCUSED;
        if (noticeAdvance(&ctx->notices, nowNs(), noticeHeld, &up)) {
            out[IN_TOAST] = (float)up.kind;
            out[IN_TOAST_ARG] = (float)up.arg;
        }
        emitRoomScreen(ctx, out);
        // Every room keeps its own values, so a room setting says whose it is
        out[IN_SETTING_ROOM] = (float)roomCellForStyle(roomEffective(ctx));
        cogReadouts(ctx, readouts);
        out[IN_STEREO] = ctx->stereoMode != DEPTH_MODE_OFF && ctx->stereoLive ? 1.0f : 0.0f;
    }
    for (int i = 0; i < READOUT_VALUES; i++) {
        out[IN_READOUT + i] = (float)readouts[i];
    }
}

// Native (lane ray-glitch): the input frame set up, the head located through
// the seam, as every frame and the replay test (xrPointerStep) start it
static void beginPointerFrame(XrCtx* ctx, InputFrame* f, float* out, int headLocked,
                              int64_t now) {
    memset(f, 0, sizeof(*f));
    f->out = out;
    refreshLightgun(ctx); // Native (lane wave2-lightgun-gyro)
    // Both of these have to agree with what endFrame submits, or the ray lands
    // somewhere other than where the picture is drawn. A room world locks it
    // and flattens it whatever the preference and the panel say.
    f->roomOn = roomEffective(ctx) > 0;
    f->xform.toHead = headLocked && !f->roomOn;
    f->height = xrScreenHeight(ctx);
    f->curved = !f->roomOn && effectiveCurvature(ctx) > 0.01f && ctx->cylinderSupported;
    f->radius = ctx->screenRadius;
    f->cornerSide = cornerSide(ctx);
    f->screenPose = ctx->screenPose;
    f->bar = barFrame(ctx);

    f->now = now;
    f->dt = ctx->lastInputNs != 0 ? (f->now - ctx->lastInputNs) / 1e9f : 0.0f;
    ctx->lastInputNs = f->now;
    if (f->dt > 0.1f) {
        f->dt = 0.1f;
    }

    // The head in the local space, the one locate every frame makes whether
    // the screen is head locked or not
    XrSpaceLocation head = { XR_TYPE_SPACE_LOCATION };
    int headOk = XR_SUCCEEDED(locateSpace(ctx, ctx->viewSpace, ctx->localSpace,
                                          ctx->predictedDisplayTime, &head));
    f->headFlags = headOk ? (unsigned)head.locationFlags : 0u;
    const XrSpaceLocationFlags placed = XR_SPACE_LOCATION_POSITION_VALID_BIT
            | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
    f->xform.ok = headOk && (head.locationFlags & placed) == placed;
    f->xform.head = head.pose;
    if (f->xform.toHead) {
        // In its own frame the head is always at the origin looking down -z
        memset(&f->headPose, 0, sizeof(f->headPose));
        f->headPose.orientation.w = 1.0f;
        f->headValid = f->xform.ok;
    }
    else {
        f->headPose = head.pose;
        f->headValid = headOk && (head.locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT) != 0;
    }
    if (f->headValid) {
        ctx->headPos = f->headPose.position;
        // Native (lane ray-glitch): the beam's quad lies along it when the
        // head sights down the beam (beamBasis)
        Vec3 right = { 1.0f, 0.0f, 0.0f };
        Vec3 r = quatRotate(f->headPose.orientation, right);
        ctx->headRight.x = r.x;
        ctx->headRight.y = r.y;
        ctx->headRight.z = r.z;
        // Native (lane beam-streak): the way the eyes face, which the beam is cut off in front of
        Vec3 ahead = { 0.0f, 0.0f, -1.0f };
        Vec3 fw = quatRotate(f->headPose.orientation, ahead);
        ctx->headForward.x = fw.x;
        ctx->headForward.y = fw.y;
        ctx->headForward.z = fw.z;
    }
    updateHeadTurn(ctx, f);
}

// Native (lane eye-calibration): a frame of the eye calibration's run, in the cog's place while it is
// up. The pointer is on nothing and presses nothing; B or Menu cancels (the bindings are let go of as
// the run starts and ends, so neither does its own job too); the gaze as the runtime gave it and the
// dot as drawn, both in the head's frame of this frame, go to the run.
static void updateEyeCal(XrCtx* ctx, InputFrame* f) {
    f->hover = HOVER_COGPANEL;
    f->hand = -1;
    ctx->cogPointV = -1.0f;
    uint64_t raw = bindControlsDown(ctx);
    const uint64_t cancelBits = XR_BIND_BIT(XR_BIND_SRC_RIGHT_B) | XR_BIND_BIT(XR_BIND_SRC_RIGHT_MENU);
    uint64_t down = raw & cancelBits;
    if (!ctx->eyeCalBegun) {
        ctx->eyeCalBegun = 1;
        ctx->eyeCalButtons = down;
        if (ctx->bindModeRan != 0) {
            bindLetGo(ctx, raw, f->out);
        }
    }
    uint64_t pressed = down & ~ctx->eyeCalButtons;
    ctx->eyeCalButtons = down;
    if (pressed != 0) {
        xrEyeCalCancel(ctx, (pressed & XR_BIND_BIT(XR_BIND_SRC_RIGHT_B)) ? "B" : "Menu");
    }
    else {
        int gazeOk = ctx->gazeValid == 1 && f->xform.ok;
        float gy = 0.0f, gp = 0.0f, ty = 0.0f, tp = 0.0f;
        Vec3 point;
        float size;
        if (gazeOk && xrEyeCalDotPoint(ctx, (Vec3){ f->headPose.position.x, f->headPose.position.y,
                                                   f->headPose.position.z }, f->now, &point, &size)) {
            XrQuaternionf head = f->xform.head.orientation;
            Vec3 fwd = { 0.0f, 0.0f, -1.0f };
            xrEyeCalHeadAngles(head, quatRotate(ctx->gazeRaw.orientation, fwd), &gy, &gp);
            // the dot is in the frame the picture is in: the head's while it is head locked
            if (f->xform.toHead) {
                Vec3 off = quatRotate(head, point);
                point = (Vec3){ f->xform.head.position.x + off.x, f->xform.head.position.y + off.y,
                                f->xform.head.position.z + off.z };
            }
            Vec3 from = { ctx->gazeRaw.position.x, ctx->gazeRaw.position.y, ctx->gazeRaw.position.z };
            xrEyeCalHeadAngles(head, vecSub(point, from), &ty, &tp);
        }
        xrEyeCalFrame(ctx, f->now, gazeOk, gy, gp, ty, tp, f->out);
    }
    if (!xrEyeCalUp(ctx) && ctx->bindModeRan != 0) {
        bindLetGo(ctx, raw, f->out);
    }
}

// The sources read, the pointer woken or retired and the pointing source
// picked, and the recorder's row for the frame finished
// Native (lane wave4-headinput, PLAN 6.5): head Point mode's dwell click, at the
// end of the pointer's pass with the source and what it is over settled. The
// head resting on something a click lands on, nothing held, charges it; the
// click is the left button on the picture or the head's press on our UI, both
// from the next frame for DWELL_PRESS_NS. The handles (the move pill, a corner,
// the keyboard's bar) are never dwelt on: a press there grabs.
// Native (lane a11y-tab): the modal panel the head's (or the eyes') ray is on, for the dwell. The
// panels take their presses after the pointer's pass, so the pass's hover names the picture behind
// one instead (and a dwell there was a click on the hidden picture, which the open panel then
// kept from the PC). -1 with no modal panel up, HOVER_NONE with the ray off it: a dwell never
// lands beside a panel, where a press would put it away.
static int dwellPanelHover(XrCtx* ctx, const InputFrame* f) {
    XrPosef pose;
    float w, h;
    int kind = modalPanel(ctx, &pose, &w, &h);
    if (kind == HOVER_NONE) {
        return -1;
    }
    return onPanelAt(f, SRC_GAZE, pose, w, h) ? kind : HOVER_NONE;
}

static void updateDwell(XrCtx* ctx, InputFrame* f) {
    ctx->dwellUiEdge = 0;
    // native (lane eye-calibration): no dwell while the eyes rest on the calibration's dots
    // native (lane laser-mouse): nor while the free mouse has the pointer
    if (!headPointing(ctx) || ctx->headDwellMs <= 0 || xrEyeCalUp(ctx) || ctx->mouse.points) {
        dwellReset(&ctx->dwell);
        ctx->dwellFraction = -1.0f;
        xrDwellMenuReset(ctx);   // native (lane radial-dwell)
        return;
    }
    // Native (lane a11y-tab): the dwell's own click is waited out with the dwell as it is, so the
    // spot it clicked stays spent until the dot leaves it. (Counted as an invalid frame, it reset
    // the dwell and the same spot clicked again every dwell time.)
    if (f->now < ctx->dwellHostUntil || f->now < ctx->dwellUiUntil) {
        ctx->dwellFraction = -1.0f;
        return;
    }
    int panel = dwellPanelHover(ctx, f);
    int hover = panel >= 0 ? panel : f->hand == SRC_GAZE ? f->hover : HOVER_NONE;
    int target = hover != HOVER_NONE && hover != HOVER_HALO && hover != HOVER_BAR
            && hover != HOVER_CORNER && hover != HOVER_KBBAR;
    // a controller's press, or a grab, drops the dwell
    int held = ctx->triggerDown[HAND_LEFT] || ctx->triggerDown[HAND_RIGHT]
            || ctx->grabMode != GRAB_NONE
            || (ctx->triggerDown[SRC_GAZE] && f->now >= ctx->dwellUiUntil);
    int valid = target && !held && f->aimValid[SRC_GAZE]
            && (hover != HOVER_SCREEN || ctx->pointerOn);
    float yaw = 0.0f, pitch = 0.0f;
    if (f->aimValid[SRC_GAZE]) {
        headAimAngles(f->aimPoses[SRC_GAZE].orientation, &yaw, &pitch);
    }
    // Degrees across the view: yaw narrows toward straight up
    const float deg = 57.2957795f;
    float x = yaw * deg * cosf(pitch), y = pitch * deg;
    // Native (lane radial-dwell): the dwell goes through its radial menu (xr_dwellmenu.c), which plays
    // the menu's clicks itself and answers DWELL_CLICK for a plain one only. The open menu needs only
    // a pointer (the dot may leave the picture to pick); where on the picture the dwell started is
    // where its clicks land.
    XrVector3f at = { 0.0f, 0.0f, 0.0f };
    if (hover == HOVER_SCREEN) {
        Vec3 p = wholePoint(ctx, f, SRC_GAZE, wholeU(ctx, f, SRC_GAZE), f->hitV[SRC_GAZE]);
        at = (XrVector3f){ p.x, p.y, p.z };
    }
    int what = xrDwellMenuStep(ctx, valid, !held && f->aimValid[SRC_GAZE], x, y, f->now, hover == HOVER_SCREEN,
                               wholeU(ctx, f, SRC_GAZE), f->hitV[SRC_GAZE], at);
    if (what == DWELL_CLICK) {
        if (hover == HOVER_SCREEN) {
            ctx->dwellHostUntil = f->now + DWELL_PRESS_NS;
        }
        else {
            ctx->dwellUiUntil = f->now + DWELL_PRESS_NS;
            ctx->dwellUiEdge = 1;
        }
        ctx->dwellClicks++;
        LOGI("dwell click %ld on %s", ctx->dwellClicks,
             hover == HOVER_SCREEN ? "the picture" : "our UI");
    }
}

// Native (lane stats-view): what is on a controller goes by its aim pose as the runtime gives it for
// this frame, not the ray's smoothed one, as the controller's model is drawn (xr_model.c), so it does not swim
// against the hand. A bare hand has none.
int wristAimNow(XrCtx* ctx, int h, XrPosef* aim) {
    XrSpaceLocation loc = { XR_TYPE_SPACE_LOCATION };
    XrSpace space = ctx->aimSpaces[h];
    int live = ctx->profileKind[h] == PROFILE_CONTROLLER && space != XR_NULL_HANDLE
            && actionPoseActive(ctx, ctx->aimAction, h)
            && XR_SUCCEEDED(locateSpace(ctx, space, ctx->localSpace, ctx->predictedDisplayTime, &loc))
            && controllerPoseLive(1, (unsigned)loc.locationFlags);
    *aim = loc.pose;
    return live;
}

// Native (lane deck-160): nothing of the PC Keys sheet to press this frame. A trigger pulled on it stays
// its own until it is let go (wristKeysHold).
static void wristKeysRest(XrCtx* ctx) {
    statsWristReset(&ctx->keysWrist);
    for (int h = 0; h < SRC_COUNT; h++) {
        ctx->keysPress[h].pressed = 0;
    }
    ctx->keysOver = 0;
    ctx->keysWoken = 0;
    ctx->keysNear = 0;
}

// Native (lane stats-view): the stats on the controllers, each by its own turn; the right one's place is the
// left's in a mirror
void xrStatsWristFrame(XrCtx* ctx, int64_t now) {
    // Native (lane deck-160): the input pass places the PC Keys sheet, for its ray; with none (the headset
    // off, the pointer switched off) it is down
    if (!ctx->keysLive && ctx->keysWrist.hold.have) {
        wristKeysRest(ctx);
    }
    ctx->keysLive = 0;
    for (int h = 0; h < HAND_COUNT; h++) {
        StatsWrist* w = &ctx->statsWrist[h];
        if (!statsOnWrist(ctx->statsPosition, h) || !ctx->overlayVisible || !ctx->headPoseValid) {
            if (w->hold.have) {
                statsWristReset(w);
            }
            continue;
        }
        XrPosef aim, local = statsWristLocal(ctx->statsWristSide);
        int live = wristAimNow(ctx, h, &aim);
        wristWindowStep(w, live, aim, ctx->headPose.position, h == HAND_RIGHT ? wristKeysMirror(local) : local, now);
    }
}

// Native (lane pckeys-160): the PC Keys sheet left open, placed and found by every source's ray but those pressing
// elsewhere. In gamepad mode both controllers' rays are read while it is up, to see whether one is on it.
static void floatKeysPlace(XrCtx* ctx, InputFrame* f) {
    if (!keysFloatShown(ctx)) {
        if (ctx->keysOver) {
            wristKeysRest(ctx);
        }
        return;
    }
    keysFloatPlace(ctx);
    if (!keysFloatUp(ctx)) {
        return;
    }
    for (int h = 0; h < SRC_COUNT; h++) {
        f->keysUp |= (unsigned)!ctx->keysPress[h].elsewhere << h;
    }
    for (int h = 0; h < HAND_COUNT && controllersAway(ctx); h++) {
        ctx->keysWoken |= (ctx->profileKind[h] == PROFILE_CONTROLLER && (f->keysUp & (1u << h))) << h;
    }
}

// Native (lane deck-160): the PC Keys sheet on the wrist, placed before the rays are read, so the ray, the dot
// on it and the sheet are one frame's. In gamepad mode the other controller's ray is read while it is up.
static void wristKeysPlace(XrCtx* ctx, InputFrame* f) {
    ctx->keysWoken = 0;
    if (ctx->pcKeysPosition == PC_KEYS_FLOAT) {
        if (ctx->keysWrist.hold.have) {
            wristKeysRest(ctx);
        }
        floatKeysPlace(ctx, f);
        return;
    }
    if (ctx->pcKeysPosition != PC_KEYS_WRIST) {
        if (ctx->keysWrist.hold.have || ctx->keysOver) {
            wristKeysRest(ctx);
            memset(ctx->keysPress, 0, sizeof(ctx->keysPress));
        }
        return;
    }
    ctx->keysLive = 1;
    if (!f->xform.ok) {
        wristKeysRest(ctx);
        return;
    }
    XrPosef aim;
    const int h = keysPresser(ctx), wears = HAND_LEFT + HAND_RIGHT - h;
    int live = wristAimNow(ctx, wears, &aim);
    int side = wristKeysSide(statsOnWrist(ctx->statsPosition, wears) && ctx->overlayVisible,
                             ctx->statsWristSide);
    XrPosef local = wristWindowLocal(side, WRIST_KEYS_W, WRIST_KEYS_UP);
    wristWindowStep(&ctx->keysWrist, live, aim, f->xform.head.position,
                    wears == HAND_RIGHT ? wristKeysMirror(local) : local, f->now);
    int near = wristKeysDrawn(ctx);
    if (near && !ctx->keysNear) {
        xrHostWristNear(ctx);
    }
    ctx->keysNear = near;
    ctx->keysPose = ctx->keysWrist.pose;
    ctx->keysW = WRIST_KEYS_W;
    ctx->keysH = wristKeysHeight();
    if (wristKeysUp(ctx) && !ctx->keysPress[h].elsewhere && intoFrame(&f->xform, &ctx->keysPose)) {
        f->keysUp = 1u << h;
        ctx->keysWoken = controllersAway(ctx) ? 1 << h : 0;
    }
}

// A source's trigger pulled on the sheet is no press to anything else until it is let go. (A controller's is known
// from its own reading, updatePad; a hand's, the eyes' or the mouse's here, on the sheet left open.)
static void keysClaimPress(XrCtx* ctx, const InputFrame* f, int h) {
    WristKeysPress* p = &ctx->keysPress[h];
    if (ctx->pcKeysPosition == PC_KEYS_FLOAT && (h >= HAND_COUNT || ctx->profileKind[h] != PROFILE_CONTROLLER)) {
        wristKeysHold(p, f->hovers[h] == HOVER_WRISTKEYS, ctx->triggerDown[h] ? 1.0f : 0.0f);
    }
    if (p->mine && ctx->triggerDown[h]) {
        swallowTrigger(ctx, h);
        ctx->triggerEdge[h] = 0;
    }
}

// After the rays are read: off the sheet a controller is the pad's again
static void wristKeysClaim(XrCtx* ctx, InputFrame* f) {
    for (int h = 0; h < HAND_COUNT; h++) {
        if (!(ctx->keysWoken & (1 << h))) {
            continue;
        }
        // The pad's stick and grip, on the sheet or off it
        f->stick[h] = (XrVector2f){ 0.0f, 0.0f };
        f->grab[h] = 0.0f;
        if (f->hovers[h] != HOVER_WRISTKEYS) {
            ctx->keysWoken &= ~(1 << h);
            ctx->triggerDown[h] = ctx->triggerEdge[h] = 0;
            ctx->aimTracked[h] = 0;
            f->hovers[h] = HOVER_NONE;
            f->onStats[h] = 0;
            f->aimValid[h] = 0;
            f->handMoved[h] = 0;
            f->moved = f->handMoved[HAND_LEFT] || f->handMoved[HAND_RIGHT];
        }
    }
    for (int h = 0; h < SRC_MOUSE; h++) {
        keysClaimPress(ctx, f, h);
    }
}

// The sheet on the wrist or left open: the cell under the ray, and a press on it as the trigger comes up
static void updateWristKeys(XrCtx* ctx, InputFrame* f) {
    if (ctx->pcKeysPosition != PC_KEYS_WRIST && ctx->pcKeysPosition != PC_KEYS_FLOAT) {
        return;
    }
    int floats = ctx->pcKeysPosition == PC_KEYS_FLOAT;
    int fired = XR_HOST_ZONE_NONE, hovered = XR_HOST_ZONE_NONE;
    ctx->keysOver = 0;
    for (int h = 0; h < SRC_COUNT; h++) {
        int over = f->hovers[h] == HOVER_WRISTKEYS;
        int zone = XR_HOST_ZONE_NONE;
        ctx->keysOver |= over << h;
        if (over && f->hand == h && keysSheetUp(ctx) && ctx->grabMode == GRAB_NONE) {
            zone = floats ? xrHostZone(ctx, f->hitU[h], f->hitV[h]) : xrHostWristZone(ctx, f->hitU[h], f->hitV[h]);
            hovered = zone;
        }
        // A pose held through lost tracking presses nothing
        int sure = h >= HAND_COUNT || (ctx->profileKind[h] == PROFILE_CONTROLLER ? ctx->aimSrc[h] == AIM_POSE
                                                                                 : ctx->aimSrc[h] != AIM_HELD);
        int before = ctx->keysPress[h].pressed;
        int press = wristKeysPress(&ctx->keysPress[h], sure ? zone : XR_HOST_ZONE_NONE, ctx->triggerDown[h]);
        fired = press >= 0 ? press : fired;
        // Native (1.6.0): a macro of hold: steps goes as the trigger comes down, and that is all of the press
        if (before == 0 && ctx->keysPress[h].pressed != 0 && holdHostKeys(ctx, ctx->keysPress[h].pressed - 1, h, 0)) {
            ctx->keysPress[h].pressed = 0;
            ctx->clickPending = 1;
        }
    }
    if (floats ? keysFloatShown(ctx) : wristKeysDrawn(ctx)) {
        ctx->hostHoverZone = hovered;
    }
    if (fired < 0) {
        return;
    }
    int tick = 0;
    xrHostWristPress(ctx, fired, &tick);
    if (tick) {
        ctx->clickPending = 1;
    }
}

// Native (lane diag-160): the keys under the Graphs stats. The whole of a press that began on one is theirs,
// wherever the ray goes before it is let go, so the PC gets no part of it.
static void updateStatsKeys(XrCtx* ctx, InputFrame* f) {
    DiagPress* p = &ctx->diagPress;
    int on = f->hover == HOVER_STATSKEYS && f->hand >= 0 && ctx->grabMode == GRAB_NONE;
    if (!on && p->src == 0) {
        return;
    }
    int src = f->hand >= 0 && f->hand < SRC_COUNT ? f->hand : -1;
    int key = on ? statsKeyAt(ctx, f->hitU[f->hand], f->hitV[f->hand]) : DIAG_KEY_NONE;
    int fired = diagPressStep(p, src, key, src >= 0 && ctx->triggerDown[src], src >= 0 && ctx->triggerEdge[src], f->now);
    if (p->src != 0) {
        swallowTrigger(ctx, p->src - 1);
    }
    if (fired != DIAG_KEY_NONE
            && diagViewPress(&ctx->diagView, &ctx->diag, xrStatsHistoryOn(ctx), fired, f->now, (int64_t)time(NULL))) {
        ctx->clickPending = 1;
    }
}

static void pointerPass(XrCtx* ctx, InputFrame* f) {
    statsPlace(ctx);
    wristKeysPlace(ctx, f);   // native (lane deck-160)
    readSources(ctx, f);
    wristKeysClaim(ctx, f);
    gazeBridgeTrack(&ctx->gazeBridge, f->gazeAsked, f->gazeUsable, f->now);
    updateLockGesture(ctx, f);
    applyHandLock(ctx, f);
    mouseSource(ctx, f);   // native (lane laser-mouse)
    keysClaimPress(ctx, f, SRC_MOUSE);   // native (lane pckeys-160)
    updatePointerWake(ctx, f);
    oneHandFrame(ctx, f);   // native (lane onehand-160)
    pickPointingSource(ctx, f);
    splitPoint(ctx, f, f->hand, f->hover);   // native (lane screens-160)
    rayRowEnd(ctx, f);
    updateDwell(ctx, f);
}

// Native (lane ray-glitch), for the tests: the pointer's part of one input
// frame, every runtime read through the seams, see xr_native.h
void xrPointerStep(XrCtx* ctx, int64_t now, int headLocked) {
    float out[IN_SLOTS];
    memset(out, 0, sizeof(out));
    InputFrame f;
    beginPointerFrame(ctx, &f, out, headLocked, now);
    pointerPass(ctx, &f);
}

// Native (lane a11y-tab), for the tests: see xr_native.h
void xrPointerPanelStep(XrCtx* ctx, int64_t now, int headLocked, float* out) {
    memset(out, 0, sizeof(float) * IN_SLOTS);
    out[IN_PICKER_PICK] = -1.0f;
    out[IN_SETTING] = -1.0f;
    out[IN_KEY] = -1.0f;
    out[IN_REPORT] = -1.0f;
    InputFrame f;
    beginPointerFrame(ctx, &f, out, headLocked, now);
    pointerPass(ctx, &f);
    clearHotState(ctx);
    if (xrEyeCalUp(ctx) && !ctx->cogOpen) {
        xrEyeCalCancel(ctx, "the panel closed");   // native (lane eye-calibration)
    }
    if (ctx->cogOpen) {
        if (xrEyeCalUp(ctx)) {
            updateEyeCal(ctx, &f);
        }
        else {
            updateCogPanel(ctx, &f);
        }
    }
    xrEyeCalSave(ctx, out);
    ctx->hoverKind = f.hover;
}

// Native (lane wave2-lightgun-gyro), for the tests: see xr_native.h
int xrButtonsFrame(XrCtx* ctx, int wanted, int hover, int hit) {
    float out[IN_SLOTS];
    memset(out, 0, sizeof(out));
    InputFrame f;
    memset(&f, 0, sizeof(f));
    f.out = out;
    f.hover = hover;
    f.hand = hover == HOVER_NONE ? -1 : HAND_RIGHT;
    ctx->bindMouse = wanted;
    refreshLightgun(ctx);
    updateButtons(ctx, &f, hit);
    return ctx->buttonsDown;
}

// Reads the controllers and works out where they are pointing on the screen.
// Java turns the result into host mouse events, so nothing here knows about
// the connection.
// Native (owner's request): the sticks a hold reads. A controller that is
// gamepad mode's pad is read for the frame's pointer as nothing, but its stick
// still turns what the other hand holds (the pad has it at rest meanwhile,
// xrGrabKeepSticks).
static void grabSticks(XrCtx* ctx, const InputFrame* f, XrVector2f* sticks) {
    for (int h = 0; h < HAND_COUNT; h++) {
        sticks[h] = padHand(ctx, h) ? seenStick(ctx, h) : f->stick[h];
    }
}

static void pointerFrame(XrCtx* ctx, int headLocked, int64_t now, float* out);

// Native (lane steam-controller): the Steam Controller's frame, ahead of everything that reads a controller
void xrSteamInput(XrCtx* ctx, int64_t now, int allowed) {
    XrSpaceLocation head = { XR_TYPE_SPACE_LOCATION };
    const XrSpaceLocationFlags placed = XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
    int ok = XR_SUCCEEDED(locateSpace(ctx, ctx->viewSpace, ctx->localSpace, ctx->predictedDisplayTime, &head))
            && (head.locationFlags & placed) == placed;
    xrSteamFrame(ctx, now, head.pose, ok, allowed);
}

void xrUpdateInput(XrCtx* ctx, float distance, float quadWidth, float curvature, int headLocked,
                   int pointerEnabled, int gazeEnabled, int pointerSleep, float* out) {
    memset(out, 0, sizeof(float) * IN_SLOTS);
    if (ctx != NULL) {
        // Native (lane wave4-headinput, PLAN 6.5): pointer_source = gaze is the gaze switch on;
        // head pointing leaves the eyes out of it
        // native (lane a11y-tab): and the Accessibility tab's Eyes is head Point mode with the
        // gaze's ray (headPointing), so it leaves the controllers' gaze switch out too
        ctx->gazeEnabled = ctx->pointerSource != POINTER_SOURCE_CONTROLLER ? 0 : gazeEnabled;
        ctx->pointerSleepOn = pointerSleep;
        ctx->headLockedPref = headLocked;
        // Before anything asks who is pointing, off the last frame's clocks and
        // gaze, which are the only ones there are until the sources are read
        updateControllerAwake(ctx);
        updateGazeBridge(ctx);
        ctx->prefCurvature = curvature;
        // Ahead of every early return below, none of which clear it, so the
        // sound follows the head with the pointer off or focus lost too
        updateAudioYaw(ctx, headLocked);
        out[IN_HEAD_YAW] = ctx->audioYaw;
        // The same for head aim, which turns the game with the pointer off
        ctx->inputFrames++;
        updateHeadAim(ctx, headLocked, out);
        // Native (lane wave4-headinput, PLAN 4.5): the head to opentrack, focused or not
        xrOpentrackFrame(ctx);
    }
    // Zero is a real cell, so "nothing picked" has to be said explicitly. Every
    // early return below would otherwise read as a press on the first one. Same
    // for the setting id, and nothing clears it again once a row has written
    // one, so the early returns carry it out too.
    out[IN_PICKER_PICK] = -1.0f;
    out[IN_SETTING] = -1.0f;
    // Backspace is 8, so a zeroed slot would type one every frame
    out[IN_KEY] = -1.0f;
    out[IN_REPORT] = -1.0f;
    if (ctx != NULL) {
        xrKeyboardSync(ctx, out);
        evmouse_free_allow(pointerEnabled && ctx->mouseSwitch);   // native (lane laser-mouse)
    }

    // Anything held has to come back up when pointing stops, or the host is
    // left with a stuck button. Nothing is pointed at under the splash either:
    // it hides everything a press could land on. The pad lets go the same way.
    // Native, after Moonlight XR's: nor with the headset off, which the session can stay focused through.
    if (ctx == NULL || !ctx->inputReady || !ctx->placementValid
            || ctx->sessionState != XR_SESSION_STATE_FOCUSED || ctx->headsetOff
            || ctx->splash.phase != SPLASH_GONE) {
        if (ctx != NULL) {
            releaseInput(ctx, out);
            xrSteamRest(ctx);   // native (lane steam-controller)
            restPad(ctx, ctx->headsetOff ? "the headset is off" : "the session is not focused");
            updateRumble(ctx, 0);
        }
        handBack(ctx, out);
        return;
    }

    XrActiveActionSet active;
    active.actionSet = ctx->actionSet;
    active.subactionPath = XR_NULL_PATH;

    XrActionsSyncInfo sync = { XR_TYPE_ACTIONS_SYNC_INFO };
    sync.countActiveActionSets = 1;
    sync.activeActionSets = &active;
    // Native, after Moonlight XR's: XR_SESSION_NOT_FOCUSED is no failure, but it reads nothing either
    if (xrSyncActions(ctx->session, &sync) != XR_SUCCESS) {
        out[IN_MOUSE_DX] = out[IN_MOUSE_DY] = 0.0f;
        releaseInput(ctx, out);
        restPad(ctx, "the controllers could not be read");
        updateRumble(ctx, 0);
        handBack(ctx, out);
        return;
    }
    // The controller models read their grips off this sync
    ctx->actionsSynced = 1;
    xrAssistClickRead(ctx, nowNs());   // native (lane a11y-2): assist_click_path's presses

    xrSteamInput(ctx, nowNs(), pointerEnabled);   // native (lane steam-controller)

    // The pad before anything points, so a switch between the two lands
    // before the controllers are read for the pointer
    updatePad(ctx, out);
    updateRumble(ctx, 1);
    if (!pointerEnabled) {
        // The pointer is switched off in the settings, so only the pad and
        // the switch to it are read
        if (!controllersAway(ctx)) {
            bindRest(ctx, out);
        }
        releaseInput(ctx, out);
        padPutPanelsAway(ctx, out);
        handBack(ctx, out);
        return;
    }

    // In gamepad mode the stick clicks are the pad's, and while the gamepad
    // shortcut has one each hand is read as the shortcut leaves it
    int toggle = chordHasStickClick(ctx)
            ? seenStickClick(ctx, HAND_LEFT) || seenStickClick(ctx, HAND_RIGHT)
            : actionBool(ctx, ctx->toggleAction, -1);
    // Native (lane pointer-clicks): a stick click is a right click now, so it
    // no longer switches the pointer off (MLXR_STICK_RIGHT_CLICK=0 gives that back)
    // Native (lane onehand-160): the keys hand's stick click is a key, and does not switch the pointer off
    int keyClick = ctx->pointerOn && ctx->oneHandKeys != 0
            && !seenStickClick(ctx, HAND_LEFT + HAND_RIGHT - (ctx->oneHandKeys - 1));
    if (toggle && !ctx->togglePrev && !keyClick && !controllersAway(ctx) && !ctx->stickRightClick) {
        ctx->pointerOn = !ctx->pointerOn;
        LOGI("pointer %s", ctx->pointerOn ? "on" : "off");
    }
    ctx->togglePrev = toggle;
    out[IN_POINTER] = ctx->pointerOn ? 1.0f : 0.0f;

    pointerFrame(ctx, headLocked, nowNs(), out);
}

// Native (lane laser-mouse), for the tests: see xr_native.h
void xrPointerFrameStep(XrCtx* ctx, int64_t now, int headLocked, float* out) {
    memset(out, 0, sizeof(float) * IN_SLOTS);
    out[IN_PICKER_PICK] = -1.0f;
    out[IN_SETTING] = -1.0f;
    out[IN_KEY] = -1.0f;
    out[IN_REPORT] = -1.0f;
    pointerFrame(ctx, headLocked, now, out);
}

// Native (lane steamkb-160): Steam's keyboard is up, and the ray that types on it goes on through it. No press
// means anything of ours but one on the keyboard button, which closes it; it is let go of before the next counts
static void steamKbShield(XrCtx* ctx, const InputFrame* f) {
    for (int h = 0; h < SRC_COUNT; h++) {
        if (!ctx->triggerEdge[h] || f->hovers[h] == HOVER_KBBUTTON) {
            continue;
        }
        ctx->steamKb.kept++;
        if (ctx->steamKb.probe != 0) {
            LOGEV("steam keyboard probe: our session sees a press of source %d on %d", h, f->hovers[h]);
        }
        swallowTrigger(ctx, h);
        ctx->triggerEdge[h] = 0;
    }
}

// The pointer's frame, the controllers read: xrUpdateInput's, and the tests' (xrPointerFrameStep)
static void pointerFrame(XrCtx* ctx, int headLocked, int64_t now, float* out) {
    InputFrame f;
    beginPointerFrame(ctx, &f, out, headLocked, now);
    pointerPass(ctx, &f);
    for (int h = 0; h < HAND_COUNT; h++) {
        // Native (1.6.0): off the air its trigger reads as let go at once, though
        // its last pose is held a moment longer
        ctx->kbHandGone[h] = !f.aimValid[h]
                || (ctx->aimSrc[h] == AIM_HELD && !ctx->rayRow.hand[h].active);
    }
    ctx->statsOver = f.hand >= 0 && f.hand < SRC_COUNT && f.onStats[f.hand];
    if (xrSteamKbUp(ctx)) {
        steamKbShield(ctx, &f);
    }
    clearHotState(ctx);
    updateHintOpening(ctx, &f);
    stepStereoHold(ctx, &f);
    // Native (lane eye-calibration): a run lasts while the cog's panel it took the place of is open
    if (xrEyeCalUp(ctx) && !ctx->cogOpen) {
        xrEyeCalCancel(ctx, "the panel closed");
    }
    // A slider's drag ends with the panel too (a button closed it): its value is written as the slot is free
    if (ctx->cogDragSlider >= 0 && !ctx->cogOpen && out[IN_SETTING] < 0.0f) {
        cogDragEnded(ctx, out);
    }
    // Native (lane sentry-reports): a crash report from the last run, offered on the sheet once nothing else
    // is up; the keyboard stays down, since the note is optional for it
    if (ctx->reportOffer && !ctx->pickerOpen && !ctx->cogOpen && !ctx->exitConfirmOpen && !ctx->reportOpen
            && !ctx->hintOpen && !ctx->kofiOpen && !ctx->hostOpen && !ctx->stereoPickOpen) {
        ctx->reportOffer = 0;
        ctx->reportKind = REPORT_KIND_CRASH;
        openReport(ctx, &f);
        ctx->kbOpen = 0;
    }
    XrPosef modalPose;
    float modalW, modalH;
    int modal = modalPanel(ctx, &modalPose, &modalW, &modalH) != HOVER_NONE;
    if (ctx->pickerOpen) {
        updatePicker(ctx, &f);
    }
    else if (ctx->cogOpen && xrEyeCalUp(ctx)) {
        updateEyeCal(ctx, &f);
    }
    else if (ctx->cogOpen) {
        updateCogPanel(ctx, &f);
    }
    else if (ctx->exitConfirmOpen) {
        updateExitPrompt(ctx, &f);
    }
    else if (ctx->stereoPickOpen) {
        updateStereoPick(ctx, &f);
    }
    else if (ctx->reportOpen) {
        updateReport(ctx, &f);
    }
    else if (ctx->hintOpen) {
        updateHandHint(ctx, &f);
    }
    else if (ctx->kofiOpen) {
        updateKofiSheet(ctx, &f);
    }
    else if (ctx->hostOpen) {
        updateHostSheet(ctx, &f);
    }
    else {
        updateFurniture(ctx, &f);
        // Native: the launcher's list stands where the picture would
        updateLauncher(ctx, &f);
    }
    // Native: a press with a panel up is the panel's until it is let go, whichever hand's it is and wherever that
    // one aims, or it would click the PC once the panel is put away under it
    for (int h = 0; modal && h < SRC_COUNT; h++) {
        if (ctx->triggerEdge[h]) {
            swallowTrigger(ctx, h);
        }
    }
    updateWristKeys(ctx, &f);   // native (lane deck-160)
    updateStatsKeys(ctx, &f);   // native (lane diag-160)
    dismissKeyboard(ctx, &f);
    // Gamepad mode just came on, from the switch, the bar or the Controls tab
    padPutPanelsAway(ctx, out);
    keepHostKeys(ctx);
    logInputSnapshot(ctx, &f);
    // Native (lane wave2-bind-wire): pointer mode's bindings, once the panels
    // have taken their presses. Native (lane eye-calibration): none while a calibration runs.
    if (!controllersAway(ctx) && !xrEyeCalUp(ctx)) {
        bindPointerStep(ctx, &f, out);
    }
    xrEyeCalSave(ctx, out);

    // Where the handle is clear of the picture, so a trigger press there cannot
    // have been meant as a click
    int offPicture = f.hand >= 0 && (f.hitU[f.hand] < 0.0f || f.hitU[f.hand] > 1.0f
                                     || f.hitV[f.hand] < 0.0f || f.hitV[f.hand] > 1.0f);
    XrVector2f sticks[HAND_COUNT];
    grabSticks(ctx, &f, sticks);
    applyGrab(ctx, f.aimPoses, f.aimValid, f.grab, f.hand, f.hover, ctx->hoverCorner,
              offPicture, f.height, f.curved, sticks);
    passWinCarry(ctx, &f);   // native (lane pass-160)
    f.screenPose = ctx->screenPose;
    f.height = xrScreenHeight(ctx);
    f.radius = ctx->screenRadius;
    f.bar = barFrame(ctx);

    // A handle stays lit while it is being dragged, however far the ray has
    // wandered from it in the meantime
    if (ctx->grabMode == GRAB_MOVE) {
        ctx->hoverKind = HOVER_BAR;
    }
    else if (ctx->grabMode == GRAB_RESIZE) {
        ctx->hoverKind = HOVER_CORNER;
    }
    else if (ctx->grabMode == GRAB_KBMOVE) {
        ctx->hoverKind = HOVER_KBBAR;
        // The ray sweeping over the keys while the keyboard is carried
        // presses and rings none of them
        ctx->kbHoverKey = -1;
        ctx->kbKeyDown = 0;
    }
    else {
        ctx->hoverKind = f.hover;
    }

    ctx->screenOrientation = f.screenPose.orientation;
    ctx->beamVisible = 0;
    ctx->beamFree = 0;
    ctx->beamBy = BEAM_BY_NONE;
    ctx->beamHand = -1;
    // Eyes aim by looking, so a ray out of the face would be nonsense, and a
    // cursor riding on them shakes too much to be anything but a distraction.
    // Gaze draws nothing: the handle lighting up is the feedback.
    // A grab the eyes started counts as theirs though a hand carries it
    ctx->beamGaze = ctx->grabMode != GRAB_NONE
            ? (ctx->grabByGaze || ctx->grabHand == SRC_GAZE) : f.hand == SRC_GAZE;
    // Native (lane wave4-headinput, PLAN 6.5): the head's pointer is drawn, as the dot alone
    // (headBeamDotOnly), so its rest can be seen and its dwell ring with it
    if (headPointing(ctx)) {
        ctx->beamGaze = 0;
    }

    out[IN_PICKER_PICK] = (float)ctx->pickerPick;   // with the pointer off or something held too

    if (ctx->grabMode != GRAB_NONE) {
        beamToHandle(ctx, &f);
        grabBeamWatch(ctx, &f);
        headBeamDotOnly(ctx, &f);
        writeInputPose(ctx, out);
        handBack(ctx, out);
        return;
    }

    if (!ctx->pointerOn) {
        // The ray still shows on the handles and the grid, so the screen can
        // be tidied and the environment changed with the mouse switched off
        if (f.hand >= 0 && f.hover != HOVER_NONE && f.hover != HOVER_SCREEN) {
            beamToFurniture(ctx, &f);
        }
        headBeamDotOnly(ctx, &f);
        ctx->buttonsDown = 0;
        writeInputPose(ctx, out);
        handBack(ctx, out);
        return;
    }

    // The bar, the button and the picker all sit off the picture, so pointing
    // at them must not drag the host cursor to the edge
    int hit = (f.hover == HOVER_SCREEN || f.hover == HOVER_CORNER)
            && (f.hand != SRC_GAZE || headPointing(ctx))
            // Native (lane motionaim-160): a ray back for a panel must not turn the game
            && (!ctx->motion.on || ctx->launcher != LAUNCHER_NONE || f.hand == SRC_MOUSE)
            && !xrSteamKbUp(ctx);   // native (lane steamkb-160): the cursor stays where the text goes
    if ((f.hover == HOVER_BAR || f.hover == HOVER_ENVBUTTON || f.hover == HOVER_PICKER
            || f.hover == HOVER_HINT || f.hover == HOVER_HALO || f.hover == HOVER_COGBUTTON
            || f.hover == HOVER_COGPANEL || f.hover == HOVER_KBBUTTON
            || f.hover == HOVER_KBPANEL || f.hover == HOVER_KBBAR || f.hover == HOVER_EXITBUTTON
            || f.hover == HOVER_EXITPROMPT || f.hover == HOVER_STEREOBUTTON
            || f.hover == HOVER_STEREOPICK || f.hover == HOVER_WRISTKEYS || f.hover == HOVER_STATSKEYS
            || f.hover == HOVER_PASSWIN
            || f.hover == HOVER_RAYBUTTON || f.hover == HOVER_AIMBUTTON
            || f.hover == HOVER_PADBUTTON || f.hover == HOVER_REPORT || f.hover == HOVER_KOFI
            || f.hover == HOVER_HOSTBUTTON || f.hover == HOVER_HOST || f.hover == HOVER_HEREBUTTON)
            && f.headValid && f.hand >= 0) {
        beamToFurniture(ctx, &f);
    }
    sendPointer(ctx, &f, hit);
    // Native (lane radial-dwell): a click the dwell's menu chose lands on the dwell's start, with the
    // host's cursor held there, wherever the dot went to pick it
    updateButtons(ctx, &f, hit || xrDwellMenuHostPoint(ctx, f.now, &(float){ 0 }, &(float){ 0 }));
    updateScroll(ctx, &f, hit);
    beamIntoRoom(ctx, &f);
    grabBeamWatch(ctx, &f);
    headBeamDotOnly(ctx, &f);

    writeInputPose(ctx, out);
    handBack(ctx, out);
}

// The host's rumble on gamepad mode's pad, the two motors as the host sent
// them, each word arming a pulse on the next input pass. Frame loop only.
void xrSetRumble(XrCtx* ctx, int lowMotor, int highMotor) {
    if (ctx == NULL) {
        return;
    }
    padRumbleAsk(&ctx->rumble, lowMotor, highMotor);
    int on = ctx->rumble.want[HAND_LEFT] > 0.0f || ctx->rumble.want[HAND_RIGHT] > 0.0f;
    if (on && !ctx->rumbleOn) {
        ctx->rumblePulses = 0;
        for (int h = 0; h < HAND_COUNT; h++) {
            ctx->rumbleResultSaid[h] = 0;
        }
        LOGI("rumble from the host: low %.2f on the left, high %.2f on the right%s",
             ctx->rumble.want[HAND_LEFT], ctx->rumble.want[HAND_RIGHT],
             !ctx->hapticBound ? ", but no vibration is bound"
                               : (ctx->padAttached ? "" : ", the pad not plugged in"));
    }
    else if (!on && ctx->rumbleOn) {
        LOGI("rumble from the host stopped after %ld pulses", ctx->rumblePulses);
    }
    ctx->rumbleOn = on;
}

// Puts back a placement saved from a previous session. Marking the sliders as
// already seen stops the first frame taking the screen straight back off it.
void xrSetScreenPose(XrCtx* ctx, const float* p) {
    if (ctx == NULL || p == NULL) {
        return;
    }
    if (p[7] < SCREEN_MIN_WIDTH || p[7] > SCREEN_MAX_WIDTH || p[8] <= 0.0f) {
        LOGW("stored screen placement out of range, ignoring it");
        return;
    }
    int split = xrSplitHold(ctx);   // native (lane screens-160): this is the single screen's
    // Anything below zero means the panel never set a curve, and anything else
    // out of range is not worth trusting either
    ctx->panelCurve = (p[9] >= 0.0f && p[9] <= 1.0f) ? p[9] : -1.0f;

    ctx->screenPose.position.x = p[0];
    ctx->screenPose.position.y = p[1];
    ctx->screenPose.position.z = p[2];
    ctx->screenPose.orientation.x = p[3];
    ctx->screenPose.orientation.y = p[4];
    ctx->screenPose.orientation.z = p[5];
    ctx->screenPose.orientation.w = p[6];
    ctx->screenPose.orientation = quatNorm(ctx->screenPose.orientation);
    // Native (lane aspect-ratio): p[7] is the size (a 16:9 picture's width); this picture keeps its height, at
    // most 8 m wide
    ctx->screenWidth = xrScreenWidthFor(ctx, SCREEN_SLOT_SHOWN, p[7]);
    ctx->screenRadius = p[8];
    ctx->placementValid = 1;
    ctx->sliderSeen = 0;
    LOGI("restored screen placement %.2f %.2f %.2f, %.2f m wide",
         p[0], p[1], p[2], ctx->screenWidth);
    xrSplitRelease(ctx, split);
}

// Whether this session may show the hand lock hint: hands on, and the hint not
// put away for good in an earlier one. Handed down before the first frame.
void xrSetHandHint(XrCtx* ctx, int wanted) {
    if (ctx == NULL) {
        return;
    }
    ctx->hintWanted = wanted && ctx->handsEnabled;
    LOGI("hand lock hint %s", ctx->hintWanted ? "shows the first time a hand points"
                              : ctx->handsEnabled ? "put away for good in an earlier session"
                                                  : "not wanted, hands are off");
}

// ---- Native (lane wave2-lightgun-gyro): settings, and the gamepad's gyro (PLAN 2.9) ------------------

void xrSetLightgun(XrCtx* ctx, int setting, int reload, int recoil) {
    if (ctx == NULL) {
        return;
    }
    ctx->lightgunSetting = lightgunSettingClamp(setting);
    ctx->lightgunReloadSetting = reload != 0;
    ctx->lightgunRecoilSetting = recoil != 0;
    refreshLightgun(ctx);
}

// Native (1.6.0): the turn goes to the PC once, so with gyro_mouse on pad_gyro sends nothing. The
// Frame pad advertises motion only with pad_gyro on, and then only on its own slot
static void padGyroOrMouse(XrCtx* ctx) {
    int mouse = ctx->gyroMouseMode != GYRO_MOUSE_OFF;
    int wins = mouse && ctx->padGyroSource != PAD_GYRO_OFF;
    xrPadBridgeSetMotion(ctx->padGyroSource != PAD_GYRO_OFF && !mouse);
    if (wins && !ctx->gyroMouseWins) {
        LOGW("gyro_mouse and pad_gyro are both on: the controller's turn moves the mouse, and pad_gyro is off");
    }
    ctx->gyroMouseWins = wins;
}

void xrSetPadGyro(XrCtx* ctx, int source, int ratchet) {
    if (ctx == NULL) {
        return;
    }
    static const char* const sources[PAD_GYRO_COUNT] = { "off", "controller", "head" };
    ctx->padGyroSource = padGyroSourceClamp(source);
    ctx->padGyroRatchet = padGyroRatchetClamp(ratchet);
    ctx->padGyroPrevWho = -2;
    ctx->padGyroSaidHz = 0;
    ctx->padGyroSaidFallback = 0;
    padGyroOrMouse(ctx);
    if (ctx->padGyroSource != PAD_GYRO_OFF) {
        LOGEV("gamepad gyro from the %s, motion sent %s", sources[ctx->padGyroSource],
              ctx->padGyroRatchet == PAD_GYRO_RATCHET_STICK_TOUCH ? "while the right thumb touches the stick"
                                                                  : "always");
    }
}

// One space's orientation and angular velocity in the local space, from the runtime's own
// XrSpaceVelocity where it gives one
typedef struct {
    XrQuaternionf q;
    Vec3 w;       // rad/s about the local space's axes
    int velocity; // w is the runtime's
} GyroSample;

static int locateGyro(XrCtx* ctx, XrSpace space, int needTracked, GyroSample* out) {
    if (space == XR_NULL_HANDLE) {
        return 0;
    }
    XrSpaceVelocity vel = { XR_TYPE_SPACE_VELOCITY };
    XrSpaceLocation loc = { XR_TYPE_SPACE_LOCATION };
    loc.next = &vel;
    if (XR_FAILED(locateSpace(ctx, space, ctx->localSpace, ctx->predictedDisplayTime, &loc))) {
        return 0;
    }
    XrSpaceLocationFlags need = XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
    if (needTracked) {
        need |= XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT;
    }
    if ((loc.locationFlags & need) != need) {
        return 0;
    }
    out->q = quatNorm(loc.pose.orientation);
    out->velocity = (vel.velocityFlags & XR_SPACE_VELOCITY_ANGULAR_VALID_BIT) != 0;
    out->w.x = vel.angularVelocity.x;
    out->w.y = vel.angularVelocity.y;
    out->w.z = vel.angularVelocity.z;
    return 1;
}

// The ratchet: the right thumb on the right stick. The sensor counts only where a Frame profile
// took its binding and the right hand is on that profile now; elsewhere it is always, said each
// time that starts. Native (1.6.0): the gyro mouse's too, to turn the hand back without it.
static int padGyroRatchetOpen(XrCtx* ctx, const char* what) {
    int touchAvailable = ctx->stickTouchAction != XR_NULL_HANDLE && ctx->stickTouchBound
            && ctx->onFrame[HAND_RIGHT];
    int touching = touchAvailable && actionBool(ctx, ctx->stickTouchAction, HAND_RIGHT);
    int fallsBack = padGyroRatchetFallsBack(ctx->padGyroRatchet, touchAvailable);
    if (fallsBack && !ctx->padGyroSaidFallback) {
        LOGW("pad_gyro_ratchet = stick_touch, but the right thumbstick's touch is not read (%s): "
             "the %s is sent always",
             !ctx->stickTouchBound ? "the runtime did not take its binding"
                                   : "the right hand is not on the Steam Frame controller profile", what);
    }
    else if (!fallsBack && ctx->padGyroSaidFallback) {
        LOGEV("pad_gyro_ratchet = stick_touch: the right thumbstick's touch is read again");
    }
    ctx->padGyroSaidFallback = fallsBack;
    return padGyroGateOpen(ctx->padGyroRatchet, touchAvailable, touching);
}

// The gyroscope and the accelerometer of the gamepad the Frame controllers make, from the right
// controller's aim pose (the left one's when the right is not tracked) or from the head, as the
// pad_gyro setting says. Sent only while the pad is on the host and the host asked for motion on it
// (setMotionEventState), so with the setting off, or in pointer mode, nothing is read or sent.
// A panel up, or the thumb off the stick under the ratchet, sends a still gyroscope (zeroes, which
// the pad drops once they repeat); the accelerometer is gravity alone, turned into the device's frame.
void xrPadGyroFrame(XrCtx* ctx, int plugged, int live, int64_t now) {
    if (ctx->padGyroSource == PAD_GYRO_OFF || ctx->gyroMouseMode != GYRO_MOUSE_OFF || !plugged) {
        ctx->padGyroPrevWho = -2;
        ctx->padGyroSaidHz = 0;
        return;
    }
    int gyroHz = xrPadBridgeMotionRate(PADOUT_MOTION_GYRO);
    int accelHz = xrPadBridgeMotionRate(PADOUT_MOTION_ACCEL);
    if (gyroHz != ctx->padGyroSaidHz) {
        LOGEV("gamepad gyro: the host %s the gyroscope (%d Hz) and %s the accelerometer (%d Hz)",
              gyroHz > 0 ? "asks for" : "does not ask for", gyroHz,
              accelHz > 0 ? "asks for" : "does not ask for", accelHz);
        ctx->padGyroSaidHz = gyroHz;
    }
    if (gyroHz <= 0 && accelHz <= 0) {
        ctx->padGyroPrevWho = -2;
        return;
    }

    GyroSample s = { { 0.0f, 0.0f, 0.0f, 1.0f }, { 0.0f, 0.0f, 0.0f }, 0 };
    int who = -2;
    int ok = 0;
    if (ctx->padGyroSource == PAD_GYRO_HEAD) {
        ok = locateGyro(ctx, ctx->viewSpace, 0, &s);
        who = -1;
    }
    else {
        static const int order[HAND_COUNT] = { HAND_RIGHT, HAND_LEFT };
        for (int i = 0; i < HAND_COUNT && !ok; i++) {
            int h = order[i];
            if (ctx->profileKind[h] == PROFILE_CONTROLLER && locateGyro(ctx, ctx->aimSpaces[h], 1, &s)) {
                ok = 1;
                who = h;
            }
        }
    }

    Vec3 gyro = { 0.0f, 0.0f, 0.0f };
    if (ok) {
        if (s.velocity) {
            gyro = padGyroFromVelocity(s.q, s.w);
        }
        else if (ctx->padGyroPrevWho == who && ctx->padGyroPrevNs > 0 && now > ctx->padGyroPrevNs
                 && now - ctx->padGyroPrevNs < 100000000LL) {
            // A runtime that gives no velocity: the turn since the last sample
            gyro = padGyroFromTurn(ctx->padGyroPrev, s.q, (float)(now - ctx->padGyroPrevNs) * 1e-9f);
        }
        ctx->padGyroPrev = s.q;
        ctx->padGyroPrevNs = now;
        ctx->padGyroPrevWho = who;
    }
    else {
        ctx->padGyroPrevWho = -2;
    }

    if (!padGyroRatchetOpen(ctx, "gyro") || !ok || !live) {
        gyro.x = gyro.y = gyro.z = 0.0f;
    }

    if (gyroHz > 0 && xrPadBridgeMotion(PADOUT_MOTION_GYRO, gyro.x, gyro.y, gyro.z, now)) {
        ctx->padGyroSamples++;
    }
    if (accelHz > 0 && ok) {
        Vec3 g = padGyroGravity(s.q);
        xrPadBridgeMotion(PADOUT_MOTION_ACCEL, g.x, g.y, g.z, now);
    }
}

// Every control let go, as read as well as with a shortcut's presses held back
static int controlsNeutral(XrCtx* ctx) {
    int neutral = 1;
    for (int h = 0; h < HAND_COUNT; h++) {
        neutral = neutral && gyroMouseNeutral(&ctx->padRead[h]) && gyroMouseNeutral(&ctx->padSeen[h]);
    }
    return neutral;
}

// Native (lane ft-aim): [vr] controllers_start, after the shortcut has had its say and by the same way. Not
// before the shortcut back can be pressed, so with both controllers there, nor with a panel up, which gamepad
// mode would put away unanswered.
static void padStartFrame(XrCtx* ctx) {
    int ready = ctx->launcher == LAUNCHER_NONE && ctx->videoShown && ctx->padButtonReady && !panelUp(ctx)
            && !xrSteamKbUp(ctx) && ctx->grabMode == GRAB_NONE;
    for (int h = 0; h < HAND_COUNT; h++) {
        ready = ready && ctx->profileKind[h] == PROFILE_CONTROLLER && !ctx->steam.hand[h].on;
    }
    int go = padStartStep(&ctx->padStart, ctx->padStartMode, ctx->motion.on || ctx->motion.setting,
                          ctx->streaming ? ctx->playStartNs : 0, ready && controlsNeutral(ctx), ctx->padMode);
    if (go != 0) {
        setPadMode(ctx, go > 0, go > 0 ? "the settings" : "the stream's end");
    }
}

// Where a controller aims, or 0 while that is not known or the space has just moved under it
static int handAimAngles(XrCtx* ctx, int hand, float* yaw, float* pitch) {
    GyroSample s;
    *yaw = *pitch = 0.0f;
    if (ctx->spaceRecentred || ctx->profileKind[hand] != PROFILE_CONTROLLER
            || !locateGyro(ctx, ctx->aimSpaces[hand], 1, &s)) {
        return 0;
    }
    headAimAngles(s.q, yaw, pitch);
    return 1;
}

// Native (1.6.0): the right controller's turn as the PC's mouse. It goes out with the bindings' own
// mouse motion (handBack), which gamepad mode has already.
static void gyroMouseFrame(XrCtx* ctx, int live) {
    if (ctx->gyroMouseMode == GYRO_MOUSE_OFF || !live) {
        gyroMouseReset(&ctx->gyroMouse);
        ctx->gyroMouseArmed = 0;
        return;
    }
    float yaw, pitch;
    int tracked = handAimAngles(ctx, HAND_RIGHT, &yaw, &pitch);
    int dx, dy;
    gyroMouseStep(&ctx->gyroMouse, ctx->gyroMouseMode, ctx->gyroMouseSpeed, controlsNeutral(ctx), tracked, yaw, pitch,
                  ctx->padSeen[HAND_LEFT].trigger, padGyroRatchetOpen(ctx, "mouse"),
                  ctx->predictedDisplayTime, &dx, &dy);
    ctx->bindMouseDX += dx;
    ctx->bindMouseDY += dy;
    if (ctx->gyroMouse.armed && !ctx->gyroMouseArmed) {
        LOGI("gyro mouse ready: the controls have been let go");
    }
    ctx->gyroMouseArmed = ctx->gyroMouse.armed;
}

// Native (1.6.0): see xr_native.h
void xrSetGyroMouse(XrCtx* ctx, int mode, int speed) {
    static const char* const when[GYRO_MOUSE_COUNT] = { "off", "on", "on while the left trigger is held" };
    if (ctx == NULL) {
        return;
    }
    ctx->gyroMouseMode = gyroMouseClamp(mode);
    ctx->gyroMouseSpeed = gyroMouseSpeedClamp(speed);
    if (ctx->gyroMouseMode != GYRO_MOUSE_OFF) {
        LOGEV("gyro mouse %s, %d%%", when[ctx->gyroMouseMode], ctx->gyroMouseSpeed);
    }
    padGyroOrMouse(ctx);
}

// ---- Native (lane motionaim-160): motion aim (xr_motionaim.h) ---------------------------------------

// The mode on or off for the session. A trigger held as it goes off is dealt with by motionFrame, once
// the controllers are the pointer's again.
int xrMotionAimSet(XrCtx* ctx, int on, const char* from) {
    if (ctx == NULL || ctx->motion.on == (on != 0)) {
        return 0;
    }
    ctx->motion.on = on != 0;
    ctx->motion.said = 0;
    if (on) {
        ctx->padMode = 0;
    }
    else {
        noticePush(&ctx->notices, TOAST_POINTER_MODE, 0);
    }
    LOGEV("controllers: %s from %s", on ? "motion aim" : "pointer mode", from);
    return 1;
}

void xrSetMotionAim(XrCtx* ctx, int setting, int speed) {
    if (ctx == NULL) {
        return;
    }
    ctx->motion.speed = motionAimSpeedClamp(speed);
    int was = ctx->motion.setting;
    ctx->motion.setting = setting != 0;
    if (ctx->motion.setting != was) {
        xrMotionAimSet(ctx, ctx->motion.setting, "the settings");
    }
}

// Native (lane ft-aim): see xr_native.h
void xrSetMotionAimTune(XrCtx* ctx, int vertical, int accel, int deadzone) {
    if (ctx != NULL) {
        ctx->motion.tune = motionAimTune(vertical, accel, deadzone);
    }
}

// Native (lane ft-aim): see xr_native.h
void xrSetMotionAimHand(XrCtx* ctx, int hand) {
    int left = hand == MOTION_AIM_HAND_LEFT;
    if (ctx == NULL || left == ctx->motion.left) {
        return;
    }
    LOGEV("motion aim: the %s controller aims", left ? "left" : "right");
    ctx->motion.left = left;
    motionRest(ctx);   // from the other controller nothing is measured until the controls are let go
    if (ctx->bindReady) {
        bindResolve(ctx);
    }
}

// Native (lane onehand-160): see xr_native.h
void xrSetPointHand(XrCtx* ctx, int setting) {
    if (ctx == NULL) {
        return;
    }
    static const char* const names[POINT_HAND_COUNT] = { "either", "right", "left" };
    setting = setting > 0 && setting < POINT_HAND_COUNT ? setting : POINT_HAND_EITHER;
    if (setting == ctx->pointHand) {
        return;
    }
    LOGEV("pointing controller: %s", names[setting]);
    ctx->pointHand = setting;
    memset(&ctx->oneHand, 0, sizeof(ctx->oneHand));
    // Whatever keys are held go with the table, on the next frame (bindModeFrame)
    ctx->oneHandKeys = 0;
    ctx->oneHandOff = 0;
    ctx->oneHandTracked = 0;
}

static void motionRest(XrCtx* ctx) {
    motionAimLive(&ctx->motion, &(MotionAimGate){ 0 });
}

// Its frame, once the controllers are read and the mode shortcut has had its say
static void motionFrame(XrCtx* ctx, int64_t now, float* out) {
    MotionAim* m = &ctx->motion;
    const int aim = m->left ? HAND_LEFT : HAND_RIGHT;
    int was = m->live;
    if (!m->on && !was) {
        return;
    }
    const MotionAimGate gate = {
        .gamepad = ctx->padMode,
        .streaming = ctx->streaming && ctx->launcher == LAUNCHER_NONE,
        .panel = panelUp(ctx) || xrEyeCalUp(ctx) || xrSteamKbUp(ctx),
        .grab = ctx->grabMode != GRAB_NONE,
        .worn = !ctx->headsetOff,
        .controller = ctx->profileKind[aim] == PROFILE_CONTROLLER && !ctx->steam.hand[aim].on,
    };
    int live = motionAimLive(m, &gate);
    if (!live && !was) {
        return;
    }
    uint64_t down = bindControlsDown(ctx);
    if (!live) {
        bindLetGo(ctx, down, out);
        // A trigger still held is no press on what has the ray now
        for (int h = 0; h < HAND_COUNT && !ctx->padMode; h++) {
            if (ctx->profileKind[h] == PROFILE_CONTROLLER && ctx->padRead[h].trigger >= PRESS_ON) {
                ctx->triggerDown[h] = 1;
                ctx->triggerSwallowed[h] = 1;
            }
        }
        LOGI("motion aim stopped");
        return;
    }
    if (!m->said) {
        m->said = 1;
        noticePush(&ctx->notices, TOAST_MOTION_AIM, 0);
    }
    if (!ctx->bindReady) {
        bindResolve(ctx);
    }
    const XrBindTable* t = &ctx->bindRunTable[XR_BIND_MODE_MOTION];
    float dt = bindPadSeconds(ctx, now);
    // The menu button is the switch's while it is held with the left grip
    if (!ctx->padStartOk) {
        down &= ~XR_BIND_BIT(XR_BIND_SRC_LEFT_VIEW);
    }
    bindModeFrame(ctx, XR_BIND_MODE_MOTION, down, out);
    ctx->bindAppsOnly = 0;
    float yaw, pitch;
    int wasReady = m->ready;
    int tracked = handAimAngles(ctx, aim, &yaw, &pitch);
    if (!motionAimReady(m, controlsNeutral(ctx), tracked)) {
        bindLetGo(ctx, down, out);
        return;
    }
    if (!wasReady) {
        LOGI("motion aim ready: the controls have been let go");
    }
    XrBindEdges e;
    xrBindRunStep(&ctx->bindRun, t, down, &e);
    // The ray on the PC Keys sheet is not aiming either. Native (lane ft-aim): nor is the wrist the sheet is on
    // while the other hand presses it
    int hold = ctx->pcKeysPosition == PC_KEYS_WRIST ? ctx->keysWoken != 0 : (ctx->keysWoken >> aim) & 1, fine = 0;
    for (int i = 0; i < e.heldCount; i++) {
        hold |= e.held[i].kind == XR_BIND_ACT_APP && e.held[i].code == XR_BIND_APP_LOOKHOLD;
        fine |= e.held[i].kind == XR_BIND_ACT_APP && e.held[i].code == XR_BIND_APP_AIMFINE;
    }
    ctx->bindMouse = 0;
    ctx->bindPadMouse = xrBindEdgesMouse(&e);
    bindApply(ctx, &e, 0, out);
    bindPadSticks(ctx, t, dt);
    int dx, dy;
    motionAimTurn(m, hold, fine, yaw, pitch, ctx->predictedDisplayTime, &dx, &dy);
    ctx->bindMouseDX += dx;
    ctx->bindMouseDY += dy;
}
