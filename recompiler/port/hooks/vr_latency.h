// vr_latency.h - first-person VR: the head pose the game renders with is shown a few display frames later, and
// the compositor turns the image to the head of that display frame. The part of the view the image no longer
// covers is black. Predicting the head as far ahead as frames really take keeps that turn small.
// No OpenXR here: os/gx2/vk/gx2_xr.cpp feeds it, the tests check it.
#pragma once
#include "vr_body.h"
#include <algorithm>
#include <cmath>

namespace rbrew_vr {

inline Quat conjugate(Quat q) {
    return {-q.x, -q.y, -q.z, q.w};
}
inline Quat unit(Quat q) {
    const float l = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    return l > 1e-6f ? Quat{q.x / l, q.y / l, q.z / l, q.w / l} : Quat{};
}

// `q` after turning at the angular velocity `omega` (radians per second, in the reference space) for `seconds`.
inline Quat integrate(Quat q, Vec3 omega, float seconds) {
    const float speed = length(omega);
    const float angle = speed * seconds;
    if (!(std::abs(angle) > 1e-7f)) return q;
    const Vec3 axis = omega * (1.0f / speed);
    const float s = std::sin(angle * 0.5f);
    return unit(Quat{axis.x * s, axis.y * s, axis.z * s, std::cos(angle * 0.5f)} * q);
}

// Angle between two orientations (radians).
inline float angle_between(Quat a, Quat b) {
    const Quat d = conjugate(a) * b;
    return 2.0f * std::atan2(std::sqrt(d.x * d.x + d.y * d.y + d.z * d.z), std::abs(d.w));
}

// Time from a head sample to the display frames that show the image rendered with it (seconds), smoothed over
// about half a second of display frames.
class LatencyEstimate {
public:
    void add(double seconds) {
        if (!(seconds > 0.0 && seconds < 0.5)) return;
        // A stall keeps one image up for many display frames: it moves the estimate only a little.
        if (m_samples++)
            m_value += (std::min(seconds, m_value + 0.02) - m_value) * 0.02;
        else
            m_value = seconds;
    }
    double value() const { return m_value; }
    bool ready() const { return m_samples >= 30; }

private:
    double m_value = 0;
    unsigned m_samples = 0;
};

// The eye's field of view, as XrFovf: tangent angles in radians, left and down negative.
struct Fov {
    float left = 0, right = 0, up = 0, down = 0;
};

// Degrees by which the view of an eye looking with `eye` reaches outside a layer shown at `layer` with symmetric
// half angles `half_x`, `half_y` (radians): 0 while the layer covers the whole view.
inline float uncovered_degrees(Quat eye, Fov fov, Quat layer, float half_x, float half_y) {
    constexpr int kSteps = 8;
    const Quat to_layer = conjugate(layer) * eye;
    const float l = std::tan(fov.left), r = std::tan(fov.right), u = std::tan(fov.up), d = std::tan(fov.down);
    float worst = 0;
    auto check = [&](float tx, float ty) {
        const Vec3 v = rotate(to_layer, {tx, ty, -1.0f});
        if (v.z > -1e-4f) {
            worst = 90.0f;
            return;
        }
        const float ax = std::atan(std::abs(v.x / v.z)) - half_x;
        const float ay = std::atan(std::abs(v.y / v.z)) - half_y;
        worst = std::max({worst, ax * 57.2957795f, ay * 57.2957795f});
    };
    for (int i = 0; i <= kSteps; ++i) {
        const float s = float(i) / kSteps;
        check(l + (r - l) * s, u);
        check(l + (r - l) * s, d);
        check(l, d + (u - d) * s);
        check(r, d + (u - d) * s);
    }
    return worst;
}

// Benchmarks without wearing the headset: a head turn added to the real one (RBREW_VR_TEST_TURN=<degrees per
// second>), as a steady turn or, with RBREW_VR_TEST_SWING=<degrees>, a swing to either side at that peak speed.
struct TestTurn {
    float rate = 0;  // radians per second (peak, for a swing)
    float swing = 0; // radians to either side, 0 = a steady turn

    bool active() const { return rate != 0; }
    // The added yaw at `time` (seconds), and its speed.
    float yaw(double time) const {
        if (swing <= 0) return float(std::fmod(double(rate) * time, 2.0 * 3.14159265358979));
        return swing * float(std::sin(double(rate / swing) * time));
    }
    float speed(double time) const {
        if (swing <= 0) return rate;
        return rate * float(std::cos(double(rate / swing) * time));
    }
};

} // namespace rbrew_vr
