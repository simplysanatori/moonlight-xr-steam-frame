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

#include "mouse_pointer.h"

#include <algorithm>
#include <cmath>

namespace mlxr {

namespace {

constexpr float kPi = 3.14159265f;
constexpr float kRad = kPi / 180.0f;

float Dot(const Vec3f& a, const Vec3f& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
Vec3f Sub(const Vec3f& a, const Vec3f& b) {
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}
float Length(const Vec3f& v) {
    return std::sqrt(Dot(v, v));
}
float AngleBetween(const Vec3f& a, const Vec3f& b) {
    return std::acos(std::clamp(Dot(a, b), -1.0f, 1.0f));
}

// -Z of an orientation
Vec3f Forward(const Quatf& q) {
    return {-2.0f * (q.x * q.z + q.w * q.y), -2.0f * (q.y * q.z - q.w * q.x),
            -(1.0f - 2.0f * (q.x * q.x + q.y * q.y))};
}

float YawOf(const Vec3f& d) {
    return std::atan2(-d.x, -d.z) / kRad;
}
float PitchOf(const Vec3f& d) {
    return std::asin(std::clamp(d.y, -1.0f, 1.0f)) / kRad;
}

Vec3f DirectionOf(float yaw_deg, float pitch_deg) {
    const float y = yaw_deg * kRad, p = pitch_deg * kRad;
    return {-std::sin(y) * std::cos(p), std::sin(p), -std::cos(y) * std::cos(p)};
}

// The yaw about the upright, then the pitch about the turned right: its X stays level
Quatf AimOrientation(float yaw_deg, float pitch_deg) {
    const float y = yaw_deg * kRad * 0.5f, p = pitch_deg * kRad * 0.5f;
    return {std::cos(y) * std::sin(p), std::sin(y) * std::cos(p), -std::sin(y) * std::sin(p),
            std::cos(y) * std::cos(p)};
}

} // namespace

void MousePointer::Wake(const Input& in) {
    // Out of use a while: where it was may be out of view, or the ray come from where the head was
    if (anchored_ && in.head_valid && (!active_ || in.now - last_used_ > kResumePauseNs)) {
        const float off = AngleBetween(DirectionOf(yaw_, pitch_), Forward(in.head.orientation));
        if (off > kKeepViewDeg * kRad || Length(Sub(in.head.position, anchor_)) > kKeepAnchorM) {
            recentre_ = true;
        }
    }
    if (!anchored_) {
        recentre_ = true;
    }
    active_ = true;
    last_used_ = in.now;
}

bool MousePointer::PickedUp(const Input& in) {
    bool picked = false;
    const bool timed = prev_ns_ != 0 && in.now > prev_ns_;
    const float dt = timed ? static_cast<float>(in.now - prev_ns_) * 1e-9f : 0.0f;
    for (int h = 0; h < 2; h++) {
        bool moving = false;
        if (timed && in.controller[h] && prev_valid_[h]) {
            const float speed = Length(Sub(in.controller_aim[h].position, prev_[h].position)) / dt;
            const float spin = AngleBetween(Forward(prev_[h].orientation),
                                            Forward(in.controller_aim[h].orientation)) / dt;
            moving = in.now - last_used_ > kPickupQuietNs && (speed > 0.35f || spin > 2.0f);
        }
        if (!moving) {
            moving_since_[h] = 0;
        } else if (moving_since_[h] == 0) {
            moving_since_[h] = in.now;
        } else if (in.now - moving_since_[h] >= kPickupForNs) {
            picked = true;
        }
        prev_valid_[h] = in.controller[h];
        prev_[h] = in.controller_aim[h];
    }
    prev_ns_ = in.now;
    return picked;
}

MousePointer::Result MousePointer::Update(const Input& in) {
    Result out;
    const bool picked = PickedUp(in);
    if (!in.present) {
        Reset();
        return out;
    }
    const bool was_active = active_;
    // Waking, and taking the ray back after a pause, needs deliberate movement, so a mouse
    // resting on a desk cannot steal the ray from a controller; a press wakes it at once.
    bool moves = in.dx != 0.0f || in.dy != 0.0f;
    const bool dormant = !active_ || (in.now - last_used_ > kResumePauseNs && !in.held);
    if (moves && dormant) {
        if (in.now - pending_since_ > kWakeWindowNs) {
            pending_ = 0;
            pending_since_ = in.now;
        }
        pending_ += static_cast<int64_t>(std::fabs(in.dx) + std::fabs(in.dy));
        if (pending_ < kWakeCounts) {
            moves = false; // not yet deliberate
        } else {
            pending_ = 0;
        }
    }
    if (in.wake) {
        recentre_ = true;
    }
    if (in.wake || moves || in.used) {
        Wake(in);
    } else if (active_ && in.held) {
        last_used_ = in.now;
    }

    if (active_ && recentre_ && in.head_valid) {
        anchor_ = in.head.position;
        const Vec3f f = Forward(in.head.orientation);
        yaw_ = YawOf(f);
        pitch_ = std::clamp(PitchOf(f), -kPitchClampDeg, kPitchClampDeg);
        anchored_ = true;
        recentre_ = false;
        moves = moves && was_active; // what woke it is not also a turn
    }
    if (active_ && moves && anchored_) {
        // Mouse right turns the ray right (yaw down); mouse down tilts it down.
        yaw_ -= in.dx * kDegPerCount;
        while (yaw_ > 180.0f) {
            yaw_ -= 360.0f;
        }
        while (yaw_ < -180.0f) {
            yaw_ += 360.0f;
        }
        pitch_ = std::clamp(pitch_ - in.dy * kDegPerCount, -kPitchClampDeg, kPitchClampDeg);
    }

    // Last used wins.
    if (active_ && !in.held && (picked || in.other || in.now - last_used_ > in.idle_ns)) {
        active_ = false;
        pending_ = 0;
    }
    if (!active_ || !anchored_) {
        return out;
    }
    out.active = true;
    out.took = !was_active;
    out.aim = {AimOrientation(yaw_, pitch_), anchor_};
    return out;
}

void MousePointer::Reset() {
    active_ = false;
    recentre_ = false;
    anchored_ = false;
    pending_ = 0;
}

} // namespace mlxr
