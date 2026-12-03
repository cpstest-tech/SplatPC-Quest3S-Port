// vr_first_person.cpp - first-person VR: tracking in, game aim and view out (vr_first_person.h).
#include "vr_first_person.h"
#include "gx2_guest_memory.h"
#include "mouse_camera.h"
#include "vr_game_probe.h"
#include "../os/gx2/vk/gx2_xr.h"
#include "rebrewu/logger.hpp"
#include <atomic>
#include <cstdio>
#include <string>
#include <vector>
#include <cstdlib>
#include <cstring>
#include <mutex>

namespace rbrew_vr {
namespace {

constexpr float kDegrees = 3.14159265f / 180.0f;

float env_float(const char* name, float fallback) {
    const char* v = std::getenv(name);
    return v && *v ? float(std::atof(v)) : fallback;
}
bool env_bool(const char* name, bool fallback) {
    const char* v = std::getenv(name);
    return v && *v ? v[0] != '0' : fallback;
}

WeaponClass weapon_from_env() {
    const char* v = std::getenv("RBREW_VR_WEAPON");
    if (!v) return WeaponClass::Shooter;
    if (!std::strcmp(v, "roller")) return WeaponClass::Roller;
    if (!std::strcmp(v, "brush")) return WeaponClass::Brush;
    if (!std::strcmp(v, "charger")) return WeaponClass::Charger;
    if (!std::strcmp(v, "splatling")) return WeaponClass::Splatling;
    return WeaponClass::Shooter;
}

// View settings that are not part of the body logic.
struct ViewSettings {
    float fovy = 95.0f;        // vertical degrees the game renders; the layer is shown with the same
    float user_eye = 1.6f;     // the player's standing eye height (metres): sets the world scale
    float eye_units = 0.0f;    // the character's eye height in game units, 0 = from the game camera's focus
    float squid_ratio = 0.35f; // squid eye height, as a share of the character's
    float lean_radius = 0.4f;  // head motion away from the play centre before it stops (metres)
    float eye_forward = 0.1f;  // view this far ahead of the head (metres), out of the character's own head
    float aim_gain = 0.6f;     // share of the aim error the game camera turns by per frame
};

struct State {
    Settings body_settings;
    ViewSettings view;
    Body body;
    bool initialised = false;

    // Game thread.
    Frame frame;
    bool frame_valid = false;
    float world_yaw = 0;   // LOCAL yaw + world_yaw = game yaw
    bool anchored = false; // world_yaw set from the game camera
    bool recenter = true;  // re-anchor at the next view
    Vec3 centre;           // the play area centre (LOCAL), at the last re-centre
    float eye_units = 12.0f, eye_now = 12.0f;
    double last_view_time = -1;
    // The game's aim at the last view, and whether the next pad read may correct it.
    float game_yaw = 0, game_pitch = 0;
    bool aim_fresh = false;
    Vec3 aim_direction;
    bool aim_valid = false;

    // The last pad read, for the probes.
    bool firing = false, squid = false, special = false;
    double now = 0;

    // Render thread reads these.
    std::mutex shared;
    Pose gauge_pose;
    bool gauge_valid = false;
    float ink_level = -1; // -1: the ink tank is not known yet
    Pose rendered_head;
    bool rendered = false;
    Pose map_pose;
    bool map_visible = false;
};

State& state() {
    static State s;
    if (!s.initialised) {
        s.initialised = true;
        Settings& b = s.body_settings;
        b.gestures = env_bool("RBREW_VR_GESTURES", true);
        b.left_handed = env_bool("RBREW_VR_LEFT_HANDED", false);
        b.weapon = weapon_from_env();
        b.crouch_enter = env_float("RBREW_VR_CROUCH_ENTER", b.crouch_enter);
        b.crouch_exit = std::min(env_float("RBREW_VR_CROUCH_EXIT", b.crouch_exit), b.crouch_enter);
        b.crouch_dwell = env_float("RBREW_VR_CROUCH_DWELL", b.crouch_dwell);
        b.snap_turn = env_float("RBREW_VR_SNAP_TURN", b.snap_turn);
        b.smooth_turn = env_float("RBREW_VR_SMOOTH_TURN", b.smooth_turn);
        b.throw_speed = env_float("RBREW_VR_THROW_SPEED", b.throw_speed);
        b.flick_speed = env_float("RBREW_VR_FLICK_SPEED", b.flick_speed);
        b.paint_drop = env_float("RBREW_VR_PAINT_DROP", b.paint_drop);
        b.wrist_view = env_float("RBREW_VR_WRIST_VIEW", b.wrist_view);
        b.charge_seconds = env_float("RBREW_VR_CHARGE_SECONDS", b.charge_seconds);
        ViewSettings& v = s.view;
        v.fovy = std::clamp(env_float("RBREW_VR_FOVY", v.fovy), 60.0f, 110.0f);
        v.user_eye = std::max(env_float("RBREW_VR_USER_EYE", v.user_eye), 0.8f);
        v.eye_units = env_float("RBREW_VR_EYE_UNITS", v.eye_units);
        v.squid_ratio = env_float("RBREW_VR_SQUID_EYE", v.squid_ratio);
        v.lean_radius = env_float("RBREW_VR_LEAN", v.lean_radius);
        v.eye_forward = env_float("RBREW_VR_EYE_FORWARD", v.eye_forward);
        v.aim_gain = std::clamp(env_float("RBREW_VR_AIM_GAIN", v.aim_gain), 0.1f, 1.0f);
    }
    return s;
}

void vibrate(const Pulse& p) {
    if (p.amplitude > 0 && p.seconds > 0) gx2xr::vibrate(int(p.hand), p.amplitude, p.seconds);
}

Vec3 to_vec(const float v[3]) {
    return {v[0], v[1], v[2]};
}

} // namespace

bool enabled() {
    static const bool wanted = [] {
        const char* v = std::getenv("RBREW_VR_VIEW");
        return !(v && !std::strcmp(v, "theater"));
    }();
    return wanted && gx2xr::active();
}

const Settings& settings() {
    return state().body_settings;
}

float fovy() {
    return state().view.fovy;
}

bool pad_read(Intent& out) {
    if (!enabled()) return false;
    State& s = state();
    if (!gx2xr::read_frame(s.frame)) {
        s.frame_valid = false;
        return false;
    }
    s.frame_valid = true;
    out = s.body.update(s.frame, s.body_settings);
    for (int i = 0; i < out.pulse_count; ++i) vibrate(out.pulses[i]);
    if (out.recenter) s.recenter = true;
    s.world_yaw = wrap_angle(s.world_yaw + out.turn);
    s.firing = out.fire;
    s.squid = out.squid;
    s.special = out.special;
    s.now = s.frame.time;
    {
        // The gauge lies on the back of the weapon-hand wrist, along the forearm's side.
        const Hand weapon = s.body_settings.left_handed ? kLeft : kRight;
        const Pose& grip = s.frame.grip[weapon];
        std::lock_guard lock(s.shared);
        s.map_visible = out.map.visible;
        s.map_pose = out.map.pose;
        s.gauge_valid = grip.valid;
        if (grip.valid) {
            const Vec3 back = rotate(grip.orientation, {weapon == kRight ? 1.0f : -1.0f, 0, 0});
            const Vec3 along = rotate(grip.orientation, {0, 0, -1});
            const Vec3 right = cross(along, back);
            s.gauge_pose.position = grip.position + back * 0.035f + along * -0.09f;
            s.gauge_pose.orientation = from_basis(right, along, back);
            s.gauge_pose.valid = true;
        }
    }
    s.aim_valid = out.aim;
    s.aim_direction = out.aim_direction;

    // Turn the game camera towards the aim, once per view (the game reads the pad up to twice a frame).
    // Positive queue angles turn left and look down; the camera turns 8/3 degrees per queued degree.
    if (out.aim && s.anchored && s.aim_fresh) {
        s.aim_fresh = false;
        const Vec3 aim = turn(out.aim_direction, s.world_yaw);
        const float yaw_error = wrap_angle(yaw_of(aim) - s.game_yaw) / kDegrees;
        const float pitch_error = (std::clamp(pitch_of(aim), -75 * kDegrees, 60 * kDegrees) - s.game_pitch) / kDegrees;
        const float k = s.view.aim_gain / float(rbrew_mouse_camera::kCameraPerMouse);
        rbrew_mouse_camera::yaw_queue().offer(-yaw_error * k);
        rbrew_mouse_camera::pitch_queue().offer(-pitch_error * k);
    }
    return true;
}

bool view(const float player[3], const float focus[3], const float game_pos[3], const float game_at[3], float pos[3],
          float at[3], float up[3]) {
    State& s = state();
    if (!enabled() || !s.frame_valid || !s.frame.head.valid) return false;
    const Frame& f = s.frame;
    const Vec3 game_forward = normalized(to_vec(game_at) - to_vec(game_pos));
    s.game_yaw = yaw_of(game_forward);
    s.game_pitch = pitch_of(game_forward);
    s.aim_fresh = true;
    if (s.recenter || !s.anchored) {
        // The head looks where the game camera looks; the play area centre is under the head.
        s.world_yaw = wrap_angle(s.game_yaw - yaw_of(f.head.forward()));
        s.centre = f.head.position;
        s.recenter = false;
        s.anchored = true;
        RBREW_LOG_INFO("vr", "first person anchored, world yaw %.1f", s.world_yaw / kDegrees);
    }

    // The character's eye height: the game camera's focus sits at the head, unless told otherwise.
    const float measured = focus[1] - player[1];
    if (s.view.eye_units > 0)
        s.eye_units = s.view.eye_units;
    else if (s.body.form() == Body::Form::Human && measured > 2.0f && measured < 60.0f)
        s.eye_units += (measured - s.eye_units) * 0.05f;
    const float scale = s.eye_units / s.view.user_eye; // game units per metre

    // The head's motion from the centre, limited so it cannot lean far into walls.
    Vec3 lean = f.head.position - s.centre;
    lean.y = std::min(f.head.position.y - s.body.standing_level(), 0.0f);
    const float flat = std::sqrt(lean.x * lean.x + lean.z * lean.z);
    if (flat > s.view.lean_radius) {
        // Walking further moves the centre along: the view stops at the radius.
        const float pull = (flat - s.view.lean_radius) / flat;
        s.centre.x += lean.x * pull;
        s.centre.z += lean.z * pull;
        lean.x -= lean.x * pull;
        lean.z -= lean.z * pull;
    }

    // Squid form: close to the surface, eased over about 0.1 s.
    const bool squid = s.body.form() == Body::Form::Squid;
    const float eye_target =
        squid ? s.eye_units * s.view.squid_ratio : std::max(s.eye_units + lean.y * scale, s.eye_units * 0.3f);
    const double now = f.time;
    const float dt = s.last_view_time < 0 ? 1.0f : float(std::clamp(now - s.last_view_time, 0.0, 0.1));
    s.last_view_time = now;
    s.eye_now += (eye_target - s.eye_now) * std::min(dt * 15.0f, 1.0f);

    // Orientation: the head's, turned into the world. The horizon stays the head's own even on walls.
    const Quat orientation = yaw_rotation(s.world_yaw) * f.head.orientation;
    const Vec3 forward = rotate(orientation, {0, 0, -1});
    const Vec3 head_up = rotate(orientation, {0, 1, 0});
    Vec3 ahead{forward.x, 0, forward.z};
    ahead = normalized(ahead);
    const Vec3 offset = turn(Vec3{lean.x, 0, lean.z}, s.world_yaw) * scale;
    const Vec3 eye =
        to_vec(player) + Vec3{0, s.eye_now, 0} + offset + ahead * (s.view.eye_forward * scale * (squid ? 0.0f : 1.0f));
    const Vec3 target = eye + forward * 10.0f;
    pos[0] = eye.x, pos[1] = eye.y, pos[2] = eye.z;
    at[0] = target.x, at[1] = target.y, at[2] = target.z;
    up[0] = head_up.x, up[1] = head_up.y, up[2] = head_up.z;

    std::lock_guard lock(s.shared);
    s.rendered_head = f.head;
    s.rendered = true;
    return true;
}

bool rendered_head(Pose& head) {
    State& s = state();
    std::lock_guard lock(s.shared);
    if (!s.rendered) return false;
    head = s.rendered_head;
    return true;
}

bool wrist_map(Pose& pose) {
    State& s = state();
    std::lock_guard lock(s.shared);
    if (!s.map_visible) return false;
    pose = s.map_pose;
    return true;
}

bool ink_gauge(Pose& pose, float& level) {
    State& s = state();
    std::lock_guard lock(s.shared);
    if (!s.gauge_valid || s.ink_level < 0) return false;
    pose = s.gauge_pose;
    level = s.ink_level;
    return true;
}

namespace {
// The player object and the objects it points to (the first kMaxChildren distinct heap pointers), as floats.
constexpr uint32_t kPlayerBytes = 0x1000, kChildBytes = 0x200, kMaxChildren = 48;
constexpr uint32_t kPlayerFields = kPlayerBytes / 4, kChildFields = kChildBytes / 4;

struct Probes {
    uint32_t player = 0;
    std::vector<uint32_t> slots, targets; // player offsets of the pointers followed, and where they pointed
    GaugeProbe ink{{40, 5, true}}, special{{30, 10, false}};
    std::vector<float> values;
    bool low = false, ready = false;
    double last_empty_pulse = -1e9;
    int ink_field = -1, special_field = -1;
};

std::string field_name(const Probes& p, int index) {
    char text[48];
    if (index < int(kPlayerFields))
        std::snprintf(text, sizeof text, "0x%X", unsigned(index * 4));
    else
        std::snprintf(text, sizeof text, "0x%X:0x%X", unsigned(p.slots[(index - kPlayerFields) / kChildFields]),
                      unsigned((index - kPlayerFields) % kChildFields * 4));
    return text;
}

// RBREW_VR_INK_FIELD=0x1A4 (player offset) or 0x8D0:0x40 (pointer at player+0x8D0, then offset 0x40).
int field_from_env(const Probes& p, const char* name) {
    const char* v = std::getenv(name);
    if (!v || !*v) return -1;
    unsigned outer = 0, inner = 0;
    if (std::sscanf(v, "%x:%x", &outer, &inner) == 2) {
        for (size_t c = 0; c < p.slots.size(); ++c)
            if (p.slots[c] == outer && inner < kChildBytes) return int(kPlayerFields + c * kChildFields + inner / 4);
        return -1;
    }
    return std::sscanf(v, "%x", &outer) == 1 && outer < kPlayerBytes ? int(outer / 4) : -1;
}

uint32_t address_of(const Probes& p, int index) {
    if (index < int(kPlayerFields)) return p.player + uint32_t(index) * 4;
    const uint32_t child = (uint32_t(index) - kPlayerFields) / kChildFields;
    return p.targets[child] + (uint32_t(index) - kPlayerFields) % kChildFields * 4;
}

void setup(Probes& p, const uint8_t* mem, uint32_t player) {
    p.player = player;
    p.slots.clear();
    p.targets.clear();
    for (uint32_t off = 0; off < kPlayerBytes && p.slots.size() < kMaxChildren; off += 4) {
        const uint32_t target = gx2env::r32(mem, player + off);
        if (target < gx2env::kHeapBase || target >= gx2env::kHeapEnd - kChildBytes || (target & 3) || target == player)
            continue;
        bool seen = false;
        for (uint32_t t : p.targets) seen = seen || t == target;
        if (seen) continue;
        p.slots.push_back(off);
        p.targets.push_back(target);
    }
    const size_t count = kPlayerFields + p.slots.size() * kChildFields;
    p.ink.resize(count);
    p.special.resize(count);
    p.values.assign(count, 0.0f);
    p.ink.force(field_from_env(p, "RBREW_VR_INK_FIELD"));
    p.special.force(field_from_env(p, "RBREW_VR_SPECIAL_FIELD"));
    p.ink_field = p.special_field = -1;
    p.low = p.ready = false;
}
} // namespace

void player_update(uint8_t* mem, uint32_t player) {
    if (!enabled() || !mem || !rbrew_memory_accessible(mem, player, kPlayerBytes)) return;
    State& s = state();
    static Probes p;
    if (player != p.player) setup(p, mem, player);
    for (uint32_t i = 0; i < kPlayerFields; ++i) p.values[i] = gx2env::rf(mem, player + i * 4);
    for (size_t c = 0; c < p.slots.size(); ++c) {
        const uint32_t target = gx2env::r32(mem, player + p.slots[c]);
        float* out = p.values.data() + kPlayerFields + c * kChildFields;
        if (target != p.targets[c] || !rbrew_memory_accessible(mem, target, kChildBytes)) {
            // Another object now: its fields start over.
            for (uint32_t i = 0; i < kChildFields; ++i) {
                p.ink.forget(kPlayerFields + c * kChildFields + i);
                p.special.forget(kPlayerFields + c * kChildFields + i);
                out[i] = 0.0f;
            }
            p.targets[c] = rbrew_memory_accessible(mem, target, kChildBytes) ? target : 0;
            if (!p.targets[c]) continue;
        }
        for (uint32_t i = 0; i < kChildFields; ++i) out[i] = gx2env::rf(mem, target + i * 4);
    }

    // The ink tank falls while firing and refills in squid form; the special gauge rises while firing (painting)
    // and holds still otherwise, except when the special is used.
    using Expect = GaugeProbe::Expect;
    const bool firing = s.firing, squid = s.squid;
    p.ink.sample(p.values.data(), firing ? Expect::Falls : squid ? Expect::Rises : Expect::Any);
    p.special.exclude(p.ink.found());
    p.special.sample(p.values.data(), firing ? Expect::Rises : s.special ? Expect::Any : Expect::Holds);

    if (p.ink.found() >= 0 && p.ink.found() != p.ink_field) {
        p.ink_field = p.ink.found();
        RBREW_LOG_INFO("vr", "ink tank at player %s (RBREW_VR_INK_FIELD)", field_name(p, p.ink_field).c_str());
    }
    if (p.special.found() >= 0 && p.special.found() != p.special_field) {
        p.special_field = p.special.found();
        RBREW_LOG_INFO("vr", "special gauge at player %s (RBREW_VR_SPECIAL_FIELD)",
                       field_name(p, p.special_field).c_str());
    }

    float ink = -1;
    if (p.ink_field >= 0) {
        ink = std::clamp(gx2env::rf(mem, address_of(p, p.ink_field)) / p.ink.scale(p.ink_field), 0.0f, 1.0f);
        // Running low: one pulse when it crosses 20 %; an empty tank pulses while the trigger is held.
        if (ink < 0.2f && !p.low) notify(GameEvent::InkLow);
        p.low = ink < 0.2f ? true : ink > 0.3f ? false : p.low;
        if (ink < 0.05f && firing && s.now - p.last_empty_pulse > 0.5) {
            notify(GameEvent::InkLow);
            p.last_empty_pulse = s.now;
        }
    }
    if (p.special_field >= 0) {
        const float gauge = gx2env::rf(mem, address_of(p, p.special_field)) / p.special.scale(p.special_field);
        const bool ready = gauge >= 0.999f;
        if (ready && !p.ready) notify(GameEvent::SpecialReady);
        p.ready = ready;
    }
    std::lock_guard lock(s.shared);
    s.ink_level = ink;
}

void notify(GameEvent event) {
    if (enabled()) vibrate(Body::pulse_for(event, state().body_settings));
}

} // namespace rbrew_vr
