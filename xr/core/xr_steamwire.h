// Native (lane steam-controller): what "mlxr-frame-tools steam-controller" writes to the client's pipe
// (tools/native/steamctl.cpp to xr/xr_steamtrack.c), one of these per sample, both built from this file.
// Poses are SteamVR's standing space, metres; a quaternion is x y z w. GPLv3.
#ifndef MLXR_XR_STEAMWIRE_H
#define MLXR_XR_STEAMWIRE_H

#include <stdint.h>

#define SC_WIRE_MAGIC 0x32435353u   // "SSC2"

#define SC_WIRE_LIVE 1u             // the controller is tracked this sample: the poses and inputs are its
#define SC_WIRE_HEAD 2u             // head is valid
#define SC_WIRE_LEFT 4u             // it has the left hand's role, else the right's
#define SC_WIRE_BUMPER 0x100u       // the bumper, or the cursor pad pressed
#define SC_WIRE_BACK 0x200u
#define SC_WIRE_STICK 0x400u        // the thumbstick pressed
#define SC_WIRE_PAD 0x800u          // a finger on the scroll pad

typedef struct {
    uint32_t magic;
    uint32_t flags;
    int64_t ns;         // CLOCK_MONOTONIC as it was read
    float head[7];      // position, quaternion
    float body[7];      // the controller itself
    float cursor[7];    // Controller Utils' pointing pose
    float trigger, grip;
    float stick[2];
    float pad[2];       // the scroll pad, a position that goes on past its edge
} ScWire;

#ifdef __cplusplus
static_assert(sizeof(ScWire) == 128, "ScWire is under PIPE_BUF and the same on both sides");
#else
_Static_assert(sizeof(ScWire) == 128, "ScWire is under PIPE_BUF and the same on both sides");
#endif

#endif
