// vr_body.h - first-person VR: the player's body, read from the headset and the Touch controllers, turned into
// what the game should do (squid form, fire, sub weapon, aim direction, turn) and into haptic pulses.
// No OpenXR and no game memory here: hooks/vr_first_person.cpp feeds it and applies the result.
//
// Space: the OpenXR LOCAL space, in metres, +Y up, -Z ahead. Yaw follows the game's convention
// (yaw_of(v) = atan2(x, -z), turning right increases it).
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace rbrew_vr {

struct Vec3 {
    float x = 0, y = 0, z = 0;
};
inline Vec3 operator+(Vec3 a, Vec3 b) {
    return {a.x + b.x, a.y + b.y, a.z + b.z};
}
inline Vec3 operator-(Vec3 a, Vec3 b) {
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}
inline Vec3 operator*(Vec3 a, float s) {
    return {a.x * s, a.y * s, a.z * s};
}
inline float dot(Vec3 a, Vec3 b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
inline Vec3 cross(Vec3 a, Vec3 b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline float length(Vec3 a) {
    return std::sqrt(dot(a, a));
}
inline Vec3 normalized(Vec3 a) {
    const float l = length(a);
    return l > 1e-6f ? a * (1.0f / l) : Vec3{0, 0, -1};
}

struct Quat {
    float x = 0, y = 0, z = 0, w = 1;
};
inline Quat operator*(Quat a, Quat b) {
    return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}
inline Vec3 rotate(Quat q, Vec3 v) {
    const Vec3 u{q.x, q.y, q.z};
    const Vec3 t = cross(u, v) * 2.0f;
    return v + t * q.w + cross(u, t);
}
// The rotation that adds `yaw` to yaw_of() of every vector (a turn about +Y by -yaw).
inline Quat yaw_rotation(float yaw) {
    return {0, std::sin(-yaw * 0.5f), 0, std::cos(-yaw * 0.5f)};
}
// Orientation whose +X, +Y, +Z axes are the given orthonormal vectors.
inline Quat from_basis(Vec3 x, Vec3 y, Vec3 z) {
    const float trace = x.x + y.y + z.z;
    Quat q;
    if (trace > 0) {
        const float s = std::sqrt(trace + 1.0f) * 2.0f;
        q = {(y.z - z.y) / s, (z.x - x.z) / s, (x.y - y.x) / s, 0.25f * s};
    } else if (x.x > y.y && x.x > z.z) {
        const float s = std::sqrt(1.0f + x.x - y.y - z.z) * 2.0f;
        q = {0.25f * s, (y.x + x.y) / s, (z.x + x.z) / s, (y.z - z.y) / s};
    } else if (y.y > z.z) {
        const float s = std::sqrt(1.0f + y.y - x.x - z.z) * 2.0f;
        q = {(y.x + x.y) / s, 0.25f * s, (z.y + y.z) / s, (z.x - x.z) / s};
    } else {
        const float s = std::sqrt(1.0f + z.z - x.x - y.y) * 2.0f;
        q = {(z.x + x.z) / s, (z.y + y.z) / s, 0.25f * s, (x.y - y.x) / s};
    }
    return q;
}

inline float yaw_of(Vec3 v) {
    return std::atan2(v.x, -v.z);
}
inline float pitch_of(Vec3 v) {
    return std::atan2(v.y, std::sqrt(v.x * v.x + v.z * v.z));
}
inline Vec3 turn(Vec3 v, float yaw) {
    const float c = std::cos(yaw), s = std::sin(yaw);
    return {v.x * c - v.z * s, v.y, v.x * s + v.z * c};
}
inline float wrap_angle(float a) {
    constexpr float kPi = 3.14159265f;
    while (a > kPi) a -= 2 * kPi;
    while (a < -kPi) a += 2 * kPi;
    return a;
}

// Stick values inside `deadzone` (a radius) read as 0; the rest is rescaled so the edge still reaches 1.
inline void radial_deadzone(float& x, float& y, float deadzone) {
    const float m = std::sqrt(x * x + y * y);
    if (m <= deadzone) {
        x = y = 0;
        return;
    }
    const float scale = std::min((m - deadzone) / (1.0f - deadzone), 1.0f) / m;
    x *= scale;
    y *= scale;
}

// An analog trigger read as a button: pressed above 0.55, released below 0.35, so a half press cannot chatter.
inline bool analog_button(float value, bool was_down) {
    return value > (was_down ? 0.35f : 0.55f);
}

struct Pose {
    Vec3 position;
    Quat orientation;
    Vec3 linear_velocity;
    Vec3 angular_velocity; // radians per second, in the reference space
    bool valid = false;
    bool velocity_valid = false;
    bool angular_valid = false;
    Vec3 forward() const { return rotate(orientation, {0, 0, -1}); }
};

enum Hand { kLeft = 0, kRight = 1 };

// One sample of the headset and the controllers.
struct Frame {
    double time = 0; // seconds, monotonic: the display time the poses are predicted for
    Pose head, grip[2], aim[2];
    float trigger[2] = {}, squeeze[2] = {}, stick_x[2] = {}, stick_y[2] = {};
    bool a = false, b = false, x = false, y = false, menu = false, stick_click[2] = {};
    bool controls = true;
};

enum class WeaponClass { Shooter, Roller, Brush, Charger, Splatling };

// Every threshold of the body logic; vr_first_person.cpp reads them from RBREW_VR_* variables.
struct Settings {
    bool gestures = true;     // false: buttons only (crouch, jump, swings and throws ignored)
    bool left_handed = false; // weapon in the left hand, bombs in the right
    WeaponClass weapon = WeaponClass::Shooter;
    // Squid form: the head drops this far below the standing level (metres), for this long.
    float crouch_enter = 0.19f, crouch_exit = 0.12f, crouch_dwell = 0.06f;
    // Jump (B): the head rises this far above the standing level (metres), this fast (m/s).
    bool jump = true;
    float jump_rise = 0.05f, jump_speed = 0.8f;
    // Turning with the right stick: degrees per snap, 0 = smooth at smooth_turn degrees per second.
    float snap_turn = 30.0f, smooth_turn = 120.0f;
    float throw_speed = 1.2f;     // a bomb is thrown when the hand moves this fast at the release (m/s)
    float flick_speed = 2.0f;     // roller flick / brush swing speed (m/s)
    float swing_interval = 0.12f; // shortest time between two swings (s); the game limits the rate too
    float paint_drop = 0.95f;     // roller/brush hand this far below the standing head paints (m)
    float wrist_view = 0.55f;     // cosine of the angle between the watch face and the eyes to show the map
    float charge_seconds = 1.0f;  // haptic ramp length while a charger or splatling charges
    float stick_deadzone = 0.12f; // stick radius read as centred (Touch sticks drift)
    // Aim smoothing (One Euro filter): cutoff in Hz while the hand is still (0 = off), and how fast it opens
    // up with the hand's angular speed (Hz per radian per second). Still hands lose their tremor, fast
    // flicks pass through.
    float aim_smooth = 1.5f, aim_beta = 6.0f;
};

// One Euro filter on a direction (Casiez et al. 2012): low-pass whose cutoff rises with the speed.
class DirectionFilter {
public:
    Vec3 update(Vec3 v, double time, float min_cutoff, float beta) {
        const float dt = float(time - m_time);
        if (min_cutoff <= 0 || !m_has || dt > 0.25f) {
            m_value = v;
            m_speed = {};
            m_time = time;
            m_has = true;
            return v;
        }
        if (dt <= 0) return m_value;
        m_time = time;
        const Vec3 speed = (v - m_value) * (1.0f / dt);
        m_speed = m_speed + (speed - m_speed) * alpha(dt, 1.0f);
        m_value = normalized(m_value + (v - m_value) * alpha(dt, min_cutoff + beta * length(m_speed)));
        return m_value;
    }

private:
    static float alpha(float dt, float cutoff) {
        const float tau = 1.0f / (2.0f * 3.14159265f * cutoff);
        return 1.0f / (1.0f + tau / dt);
    }
    Vec3 m_value, m_speed;
    double m_time = 0;
    bool m_has = false;
};

// Squid form and jumps from the head height. The standing level follows the head while the player stands,
// so a seated or tall player needs no calibration: dropping below it for a short dwell is a crouch, rising
// above it fast is a jump. The level only rises once the head stays there, so the top of a jump leaves it.
// The buttons (left trigger, B) are the alternatives and are OR'ed.
class StanceDetector {
public:
    struct Out {
        bool squid = false, jump = false;
    };

    Out update(float head_y, double time, const Settings& s) {
        const float dt = m_last_time < 0 ? 0.0f : float(time - m_last_time);
        m_last_time = time;
        if (!m_has_level) recenter(head_y);
        if (dt > 0) m_speed += ((head_y - m_last_y) / dt - m_speed) * std::min(dt / kSpeedTau, 1.0f);
        m_last_y = head_y;

        if (head_y > m_level) {
            m_still = std::fabs(m_speed) < kStillSpeed ? m_still + dt : 0.0f;
            if (m_still >= kSettle) m_level = head_y;
        } else {
            m_still = 0;
            // Standing: follow slow drifts (a step back, a slouch) at 5 cm per second.
            if (!m_squid && m_level - head_y < s.crouch_exit) m_level = std::max(head_y, m_level - 0.05f * dt);
        }

        const float drop = m_level - head_y;
        if (m_squid) {
            if (drop < s.crouch_exit) m_squid = false; // standing up answers at once
            m_below = 0;
        } else if (drop > s.crouch_enter) {
            m_below += dt;
            if (m_below >= s.crouch_dwell) m_squid = true;
        } else {
            m_below = 0;
        }

        // A jump is one press of B; the next needs the head back near the standing level.
        m_jump_held = std::max(m_jump_held - dt, 0.0f);
        if (-drop < s.jump_rise * 0.5f) m_jump_armed = true;
        if (s.jump && m_jump_armed && -drop > s.jump_rise && m_speed > s.jump_speed) {
            m_jump_armed = false;
            m_jump_held = kJumpPress;
        }
        return {m_squid, m_jump_held > 0};
    }
    float level() const { return m_level; }
    void recenter(float head_y) {
        m_level = m_last_y = head_y;
        m_has_level = true;
        m_squid = false;
        m_below = m_still = m_speed = m_jump_held = 0;
    }

private:
    static constexpr float kSpeedTau = 0.03f;  // head speed smoothing (s)
    static constexpr float kStillSpeed = 0.3f; // below this the head is still (m/s)
    static constexpr float kSettle = 0.25f;    // still this long above the level raises it (s)
    static constexpr float kJumpPress = 0.12f; // B held this long, a few game frames (s)
    float m_level = 0, m_last_y = 0, m_speed = 0, m_below = 0, m_still = 0, m_jump_held = 0;
    double m_last_time = -1;
    bool m_has_level = false, m_squid = false, m_jump_armed = true;
};

// A deliberate swing: the hand speed rises past the threshold. One swing per rise; the next needs the
// speed to fall below half the threshold and the minimum interval to pass.
class SwingDetector {
public:
    bool update(const Pose& hand, double time, float threshold, float interval) {
        if (!hand.velocity_valid) return false;
        const float speed = length(hand.linear_velocity);
        if (!m_armed && speed < threshold * 0.5f) m_armed = true;
        if (m_armed && speed >= threshold && time - m_last >= interval) {
            m_armed = false;
            m_last = time;
            return true;
        }
        return false;
    }

private:
    double m_last = -1e9;
    bool m_armed = true;
};

// Bomb in the off hand: the grip spawns it, the throw sets the direction from the hand's motion and
// the release lets it go. The game keeps its own throw strength and range; only the aim changes.
// A release without a throw motion throws where the hand points (button alternative).
class BombThrow {
public:
    struct Out {
        bool hold = false;    // keep the sub weapon button down
        bool aim = false;     // aim along `direction` instead of the weapon hand
        Vec3 direction;       // LOCAL space
        bool spawned = false; // this update: the bomb appeared in the hand
        bool thrown = false;  // this update: the hand let go
    };
    Out update(bool grip, const Pose& hand, double time, const Settings& s) {
        Out out;
        if (hand.velocity_valid) {
            const float speed = length(hand.linear_velocity);
            if (time - m_peak_time > kWindow || speed >= m_peak_speed) {
                m_peak_speed = speed;
                m_peak_time = time;
                m_peak_direction = normalized(hand.linear_velocity);
            }
        }
        switch (m_state) {
        case State::Idle:
            if (grip) {
                m_state = State::Holding;
                out.spawned = true;
            }
            break;
        case State::Holding:
            if (!grip) {
                const bool motion = m_peak_speed >= s.throw_speed && time - m_peak_time <= kWindow;
                m_direction = motion ? m_peak_direction : hand.forward();
                m_release_time = time;
                m_state = State::Releasing;
                out.thrown = true;
            }
            break;
        case State::Releasing:
            if (time - m_release_time >= kReleaseDelay + kAimAfter) m_state = State::Idle;
            break;
        }
        out.hold = m_state != State::Idle;
        out.aim = m_state == State::Releasing;
        out.direction = m_direction;
        // The bomb is released after the hand, once the game camera has turned to the throw, and the aim
        // holds a little longer while the game lets it go. Timed, whatever the pad read rate.
        if (m_state == State::Releasing && time - m_release_time >= kReleaseDelay) out.hold = false;
        return out;
    }
    bool holding() const { return m_state == State::Holding; }

private:
    enum class State { Idle, Holding, Releasing };
    static constexpr double kWindow = 0.15; // the throw speed is the peak of the last 150 ms
    static constexpr double kReleaseDelay = 0.05, kAimAfter = 0.03;
    State m_state = State::Idle;
    float m_peak_speed = 0;
    double m_peak_time = -1e9, m_release_time = 0;
    Vec3 m_peak_direction, m_direction;
};

// GamePad screen on the off-hand wrist, like a watch: shown while its face turns to the eyes, with
// hysteresis. The other hand's pointer touches it.
class WristMap {
public:
    static constexpr float kWidth = 0.16f, kHeight = 0.09f; // metres, the GamePad's 16:9
    struct Out {
        bool visible = false;
        Pose pose; // centre of the screen, +Z out of the face
        bool pointed = false, touched = false;
        float u = 0, v = 0; // 0..1 from the top left
    };
    // The screen on the back of the wrist: centre, +X along the forearm, +Y towards the pinky side (watch upright),
    // +Z out of the face.
    static Pose screen_pose(const Pose& wrist, bool wrist_is_left) {
        // OpenXR grip: +X leaves the left palm and enters the right palm; +Y points out of the thumb face; -Z is fingers.
        const Vec3 face = rotate(wrist.orientation, {wrist_is_left ? -1.0f : 1.0f, 0, 0});
        const Vec3 along = rotate(wrist.orientation, {0, 0, -1});  // towards the fingers
        const Vec3 top = rotate(wrist.orientation, {0, -1.0f, 0}); // 12 o'clock when turning the wrist like a watch
        const Vec3 up = normalized(top - face * dot(top, face));
        Pose pose;
        pose.position = wrist.position + face * 0.035f + along * -0.07f;
        pose.orientation = from_basis(cross(up, face), up, face);
        pose.valid = wrist.valid;
        return pose;
    }

    Out update(const Pose& wrist, const Pose& head, const Pose& pointer, bool pointer_trigger, bool wrist_is_left,
               const Settings& s) {
        Out out;
        if (!wrist.valid || !head.valid) {
            m_visible = false;
            return out;
        }
        const Pose screen = screen_pose(wrist, wrist_is_left);
        const Vec3 centre = screen.position;
        const Vec3 face = rotate(screen.orientation, {0, 0, 1});
        const float facing = dot(face, normalized(head.position - centre));
        const float threshold = m_visible ? s.wrist_view - 0.15f : s.wrist_view;
        m_visible = facing > threshold && length(head.position - centre) < 0.7f;
        out.visible = m_visible;
        if (!m_visible) return out;
        const Vec3 up = rotate(screen.orientation, {0, 1, 0});
        const Vec3 right = rotate(screen.orientation, {1, 0, 0});
        out.pose = screen;
        if (pointer.valid) {
            const Vec3 origin = pointer.position, direction = pointer.forward();
            const float denom = dot(direction, face);
            if (denom < -1e-3f) {
                const float t = dot(centre - origin, face) / denom;
                const Vec3 hit = origin + direction * t;
                const float x = dot(hit - centre, right) / kWidth + 0.5f;
                const float y = 0.5f - dot(hit - centre, up) / kHeight;
                if (t > 0 && t < 0.6f && x >= 0 && x <= 1 && y >= 0 && y <= 1) {
                    out.pointed = true;
                    out.u = x;
                    out.v = y;
                    out.touched = pointer_trigger;
                }
            }
        }
        return out;
    }

private:
    bool m_visible = false;
};

// The ink gauge on the back of the weapon-hand wrist, along the forearm's side: +X along the gauge, +Z out.
inline Pose gauge_pose(const Pose& grip, bool right_hand) {
    const Vec3 back = rotate(grip.orientation, {right_hand ? 1.0f : -1.0f, 0, 0});
    const Vec3 along = rotate(grip.orientation, {0, 0, -1});
    Pose pose;
    pose.position = grip.position + back * 0.035f + along * -0.09f;
    pose.orientation = from_basis(cross(along, back), along, back);
    pose.valid = grip.valid;
    return pose;
}

// Squid form: an eye on the surface the squid swims on sees through it, walls included. The game's own camera stays
// on the open side, so the eye moves horizontally towards it, by `wanted` and at most half the way there.
inline Vec3 surface_clearance(Vec3 eye, Vec3 game_camera, float wanted) {
    const Vec3 away{game_camera.x - eye.x, 0, game_camera.z - eye.z};
    const float distance = length(away);
    if (!(distance > 1e-4f) || !(wanted > 0)) return {};
    return away * (std::min(wanted, distance * 0.5f) / distance);
}

struct Pulse {
    Hand hand = kRight;
    float amplitude = 0, seconds = 0;
};

// Game events the body logic cannot see; hooks call notify() once they find them in the game.
enum class GameEvent { InkLow, InkHit, SpecialReady, WeaponBump };

// What the game should do this pad read.
struct Intent {
    bool fire = false, squid = false, sub = false, special = false;
    bool a = false, b = false, x = false, y = false, plus = false, stick_l = false;
    float move_x = 0, move_y = 0;
    float turn = 0;     // radians to add to the world yaw
    bool aim = false;   // aim the game along aim_direction
    Vec3 aim_direction; // LOCAL space
    bool recenter = false;
    WristMap::Out map;
    std::array<Pulse, 6> pulses{};
    int pulse_count = 0;
    void pulse(Hand hand, float amplitude, float seconds) {
        if (pulse_count < int(pulses.size())) pulses[pulse_count++] = {hand, amplitude, seconds};
    }
};

// The body state machine: Human <-> Squid (crouch or button), jumps, the weapon gestures of the current class,
// the off-hand bomb, the wrist map, turning and the haptic feedback of each.
class Body {
public:
    enum class Form { Human, Squid };

    void recenter(float height) { m_stance.recenter(height); }

    Intent update(const Frame& f, const Settings& s) {
        Intent in;
        const Hand weapon = s.left_handed ? kLeft : kRight, off = s.left_handed ? kRight : kLeft;
        const double dt = m_time < 0 ? 0.0 : std::max(f.time - m_time, 0.0);
        m_time = f.time;
        const bool weapon_was_down = m_trigger[weapon];
        for (int h = 0; h < 2; ++h) {
            m_trigger[h] = analog_button(f.trigger[h], m_trigger[h]);
            m_squeeze[h] = analog_button(f.squeeze[h], m_squeeze[h]);
        }

        // Y re-centres the view and the standing level (held for half a second, so a tap stays the game's Y).
        m_recenter_held = f.y ? m_recenter_held + dt : 0.0;
        if (m_recenter_held >= 0.5 && !m_recentered) {
            in.recenter = true;
            m_recentered = true;
            if (f.head.valid) m_stance.recenter(f.head.position.y);
        }
        if (!f.y) m_recentered = false;

        // Form: crouch (gesture) or the off-hand trigger (button). A real jump presses B.
        StanceDetector::Out stance;
        if (s.gestures && f.head.valid) stance = m_stance.update(f.head.position.y, f.time, s);
        const bool squid_button = m_trigger[off];
        const Form form = stance.squid || squid_button ? Form::Squid : Form::Human;
        if (form != m_form) {
            in.pulse(kLeft, 0.35f, 0.05f);
            in.pulse(kRight, 0.35f, 0.05f);
            m_form = form;
        }
        in.squid = form == Form::Squid;

        // Wrist map on the off hand; while the weapon hand points at it, its trigger touches the map.
        in.map = m_map.update(f.grip[off], f.head, f.aim[weapon], m_trigger[weapon], off == kLeft, s);
        if (m_trigger[weapon] && !weapon_was_down) m_map_press = in.map.pointed;
        in.map.touched = in.map.touched && m_map_press;
        if (in.map.touched && !m_touching) in.pulse(weapon, 0.1f, 0.01f);
        m_touching = in.map.touched;
        const bool trigger_free = !m_map_press || !m_trigger[weapon];

        // Weapon.
        const Pose& hand = f.aim[weapon];
        const bool low = f.head.valid && hand.valid && hand.position.y < m_stance.level() - s.paint_drop;
        bool fire = trigger_free && m_trigger[weapon];
        switch (s.weapon) {
        case WeaponClass::Roller:
            // Lowered to the floor: roll. A swing upwards: flick.
            if (s.gestures) fire = fire || low || flicked(hand, f.time, s, /*upward=*/true);
            break;
        case WeaponClass::Brush:
            if (s.gestures) fire = fire || low || flicked(hand, f.time, s, /*upward=*/false);
            break;
        case WeaponClass::Charger:
        case WeaponClass::Splatling: {
            m_charge = fire ? m_charge + float(dt) : 0.0f;
            if (fire && f.time - m_last_pulse >= 0.05) {
                const float ramp = std::min(m_charge / std::max(s.charge_seconds, 0.1f), 1.0f);
                in.pulse(weapon, 0.1f + 0.5f * ramp, 0.03f);
                m_last_pulse = f.time;
            }
            if (!fire && m_firing) in.pulse(weapon, 0.6f, 0.05f); // the shot
            break;
        }
        case WeaponClass::Shooter: break;
        }
        if (fire && s.weapon != WeaponClass::Charger && s.weapon != WeaponClass::Splatling &&
            f.time - m_last_pulse >= 0.1) {
            in.pulse(weapon, 0.15f, 0.02f);
            m_last_pulse = f.time;
        }
        m_firing = fire;
        in.fire = fire && form == Form::Human;

        // Sub weapon: the off-hand grip with the throw gesture, or the weapon-hand grip as a plain button.
        if (s.gestures) {
            const BombThrow::Out bomb = m_bomb.update(m_squeeze[off], f.aim[off], f.time, s);
            if (bomb.spawned) in.pulse(off, 0.3f, 0.04f);
            if (bomb.thrown) in.pulse(off, 0.5f, 0.06f);
            in.sub = bomb.hold;
            if (bomb.aim) {
                in.aim = true;
                in.aim_direction = bomb.direction;
            }
        }
        in.sub = in.sub || m_squeeze[weapon] || (!s.gestures && m_squeeze[off]);
        if (!in.aim && hand.valid) {
            in.aim = true;
            in.aim_direction = m_aim_filter.update(hand.forward(), f.time, s.aim_smooth, s.aim_beta);
        }

        in.special = f.stick_click[weapon];
        in.stick_l = f.stick_click[off];
        in.a = f.a;
        in.b = f.b || stance.jump;
        in.x = f.x;
        in.y = f.y && m_recenter_held < 0.5;
        in.plus = f.menu;
        in.move_x = f.stick_x[off];
        in.move_y = f.stick_y[off];
        radial_deadzone(in.move_x, in.move_y, s.stick_deadzone);

        // Turning with the weapon-hand stick: snaps, or smooth (squared, for fine control near the centre).
        const float stick = f.stick_x[weapon];
        constexpr float kDegrees = 3.14159265f / 180.0f;
        if (s.snap_turn > 0) {
            if (std::fabs(stick) < 0.3f) m_snap_armed = true;
            if (m_snap_armed && std::fabs(stick) > 0.7f) {
                in.turn = (stick > 0 ? 1.0f : -1.0f) * s.snap_turn * kDegrees;
                m_snap_armed = false;
            }
        } else {
            float turn_x = stick, turn_y = f.stick_y[weapon];
            radial_deadzone(turn_x, turn_y, s.stick_deadzone);
            in.turn = turn_x * std::fabs(turn_x) * s.smooth_turn * kDegrees * float(dt);
        }
        return in;
    }

    Form form() const { return m_form; }
    float standing_level() const { return m_stance.level(); }

    static Pulse pulse_for(GameEvent event, const Settings& s) {
        const Hand weapon = s.left_handed ? kLeft : kRight;
        switch (event) {
        case GameEvent::InkLow: return {weapon, 0.25f, 0.08f};
        case GameEvent::InkHit: return {weapon == kLeft ? kRight : kLeft, 0.4f, 0.04f};
        case GameEvent::SpecialReady: return {weapon, 0.6f, 0.15f};
        case GameEvent::WeaponBump: return {weapon, 0.2f, 0.02f};
        }
        return {};
    }

private:
    bool flicked(const Pose& hand, double time, const Settings& s, bool upward) {
        if (upward && !(hand.velocity_valid && hand.linear_velocity.y > 0)) return false;
        return m_swing.update(hand, time, s.flick_speed, s.swing_interval);
    }

    StanceDetector m_stance;
    SwingDetector m_swing;
    BombThrow m_bomb;
    WristMap m_map;
    DirectionFilter m_aim_filter;
    Form m_form = Form::Human;
    double m_time = -1, m_last_pulse = -1e9, m_recenter_held = 0;
    float m_charge = 0;
    bool m_firing = false, m_touching = false, m_map_press = false, m_snap_armed = true, m_recentered = false;
    bool m_trigger[2] = {}, m_squeeze[2] = {};
};

} // namespace rbrew_vr
