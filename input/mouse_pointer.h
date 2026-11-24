// Adapted from Frametop's pointer helper (pointer/helper/ft-pointer.cpp, pointer/common/vec3.h,
// screens/posemath.h; https://github.com/Frametop/frametop), by way of Azahar for Frame's
// (src/frame_xr/input/mouse_pointer.*), for Moonlight XR for Frame: the 3D mouse's cursor model.
//
// MIT License
//
// Copyright (c) 2026 DeeJanuz
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
// copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in all
// copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
// FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
// AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
// LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
// OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
// SOFTWARE.

#pragma once

#include <cstdint>

// The free pointer's ray. The mouse turns it about you, fixed in the screen's frame (the room, or the
// head while the screen is locked to it): yaw and pitch from where it starts (the eye as it wakes), so
// moving your head leaves it where it is.
//   - Waking: the mode switched on, a deliberate move (kWakeCounts within a second; a mouse resting on a
//     desk jitters less) or a press. It starts where you look; one that wakes again stays where it was,
//     unless that is out of view or the head has gone elsewhere.
//   - Last used wins: a controller moved on purpose (faster than 0.35 m/s or 2 rad/s for 100 ms, half a
//     second after the mouse was last used) or pressed has the pointer back; so does everything else
//     after the idle time without the mouse. Never while one of the mouse's buttons is held.
namespace mlxr {

struct Vec3f {
    float x = 0.0f, y = 0.0f, z = 0.0f;
};
struct Quatf {
    float x = 0.0f, y = 0.0f, z = 0.0f, w = 1.0f;
};
struct Posef {
    Quatf orientation;
    Vec3f position;
};

class MousePointer {
public:
    static constexpr float kDegPerCount = 0.03f;
    static constexpr float kPitchClampDeg = 85.0f;
    static constexpr int kWakeCounts = 40;
    static constexpr int64_t kWakeWindowNs = 1'000'000'000;
    static constexpr int64_t kResumePauseNs = 1'500'000'000;
    static constexpr int64_t kPickupQuietNs = 500'000'000;
    static constexpr int64_t kPickupForNs = 100'000'000;
    static constexpr float kKeepViewDeg = 45.0f;
    static constexpr float kKeepAnchorM = 0.3f;

    struct Input {
        bool present = false; ///< free mode, with a mouse and the stream having the input
        bool wake = false;    ///< the mode was switched on
        float dx = 0.0f, dy = 0.0f; ///< counts, right and down
        bool used = false;    ///< a press or the wheel
        bool held = false;    ///< a button of its own held
        bool other = false;   ///< something else that points was pressed
        bool controller[2] = {false, false}; ///< live this frame
        Posef controller_aim[2];
        bool head_valid = false;
        Posef head;
        int64_t idle_ns = 30'000'000'000;
        int64_t now = 0;
    };
    struct Result {
        bool active = false;
        bool took = false; ///< woke this frame: what woke it lands on nothing
        Posef aim;         ///< the ray: from the anchor, -Z along it
    };

    Result Update(const Input& in);
    /// The frame it is in changed: it starts again where you look.
    void Recentre() {
        recentre_ = true;
    }
    void Reset();

private:
    void Wake(const Input& in);
    bool PickedUp(const Input& in);

    bool active_ = false;
    bool recentre_ = false;
    bool anchored_ = false;
    Vec3f anchor_;
    float yaw_ = 0.0f;   ///< degrees, 0 along -Z, left positive
    float pitch_ = 0.0f; ///< degrees, up positive
    int64_t last_used_ = 0;
    int64_t pending_ = 0;
    int64_t pending_since_ = 0;
    // The controllers, for last used wins.
    bool prev_valid_[2] = {false, false};
    Posef prev_[2];
    int64_t prev_ns_ = 0;
    int64_t moving_since_[2] = {0, 0};
};

} // namespace mlxr
