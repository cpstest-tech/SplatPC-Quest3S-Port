// vr_first_person.cpp - first-person VR: tracking in, game aim and view out (vr_first_person.h).
#include "vr_first_person.h"
#include "../runtime/port_settings.h"
#include "gx2_guest_memory.h"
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
#include <utility>

namespace rbrew_vr {
namespace {

constexpr float kDegrees = 3.14159265f / 180.0f;
// Frames without a first-person camera update before the frames are no longer from the head.
constexpr uint32_t kFreshFrames = 3;

struct State {
    Body body;

    // Options: written by the menu (render thread), read by every thread.
    std::mutex options_lock;
    Options options;
    std::atomic<uint32_t> generation{0};

    // Game thread.
    Frame frame;
    bool frame_valid = false;
    float world_yaw = 0;   // LOCAL yaw + world_yaw = game yaw
    bool anchored = false; // world_yaw set from the game camera
    bool recenter = true;  // re-anchor at the next view
    Vec3 centre;           // the play area centre (LOCAL), at the last re-centre
    float eye_units = 12.0f, eye_now = 12.0f;
    double last_view_time = -1;
    float squid_blend = 0; // 0 human .. 1 squid, eased like the eye height
    float game_yaw = 0, game_pitch = 0;
    float yaw_delta = 0, pitch_delta = 0;
    bool aim_valid = false, tracking = false;

    // The last pad read, for the probes.
    bool firing = false, squid = false, special = false;
    double now = 0;

    // Render thread reads these.
    std::mutex shared;
    float ink_level = -1; // -1: the ink tank is not known yet
    RenderedView rendered;
    bool map_visible = false;
    std::atomic<bool> in_first_person{false};
    std::atomic<uint32_t> frames_since_view{kFreshFrames + 1}; // written by the game thread only
};

constexpr const char* kOptionsFile = "vr.ini"; // next to settings.ini

// Read by the game, render and frame threads: built once, thread-safe. vr.ini, then the set variables.
State& state() {
    static State& s = *[] {
        State* created = new State;
        if (std::FILE* file = std::fopen(kOptionsFile, "rb")) {
            std::string text;
            char chunk[512];
            for (size_t n; (n = std::fread(chunk, 1, sizeof chunk, file)) > 0;) text.append(chunk, n);
            std::fclose(file);
            decode(text, created->options);
        }
        apply_environment(created->options);
        normalize(created->options);
        rbrew_settings::g_min_anisotropy.store(created->options.anisotropy, std::memory_order_relaxed);
        return created;
    }();
    return s;
}

void vibrate(const Pulse& p) {
    if (p.amplitude > 0 && p.seconds > 0) gx2xr::vibrate(int(p.hand), p.amplitude, p.seconds);
}

Vec3 to_vec(const float v[3]) {
    return {v[0], v[1], v[2]};
}

// Benchmarks: RBREW_VR_TEST_TURN=<degrees per second> keeps turning the view, as a fast head turn does,
// with the headset still on a desk.
float test_turn_rate() {
    static const float rate = [] {
        const char* value = std::getenv("RBREW_VR_TEST_TURN");
        return value ? float(std::atof(value)) * kDegrees : 0.0f;
    }();
    return rate;
}

} // namespace

bool enabled() {
    static const bool wanted = !options().theater; // the view mode changes at the next start
    return wanted && gx2xr::active();
}

Options options() {
    State& s = state();
    std::lock_guard lock(s.options_lock);
    return s.options;
}

void set_options(const Options& options, bool save) {
    State& s = state();
    Options normalized = options;
    normalize(normalized);
    {
        std::lock_guard lock(s.options_lock);
        s.options = normalized;
    }
    rbrew_settings::g_min_anisotropy.store(normalized.anisotropy, std::memory_order_relaxed);
    s.generation.fetch_add(1, std::memory_order_release);
    if (!save) return;
    if (std::FILE* file = std::fopen(kOptionsFile, "wb")) {
        const std::string text = encode(normalized);
        std::fwrite(text.data(), 1, text.size(), file);
        std::fclose(file);
    } else {
        RBREW_LOG_ERROR("vr", "cannot write %s", kOptionsFile);
    }
}

uint32_t options_generation() {
    return state().generation.load(std::memory_order_acquire);
}

float fovy() {
    return options().fovy;
}

float render_aspect(float game_aspect) {
    return options().square_view ? 1.0f : game_aspect;
}

void begin_scene() {
    State& s = state();
    s.in_first_person.store(false, std::memory_order_release);
    s.anchored = false;
    s.body = {};
    s.last_view_time = -1;
    s.yaw_delta = s.pitch_delta = 0;
    s.aim_valid = false;
    std::lock_guard lock(s.shared);
    s.rendered = {};
    s.map_visible = false;
    s.ink_level = -1;
}

bool pad_read(Intent& out) {
    if (!enabled()) return false;
    State& s = state();
    Frame frame;
    const bool tracked = gx2xr::read_frame(frame);
    if (tracked && frame.head.valid) {
        s.frame = frame;
        s.frame_valid = true;
    }
    if (!tracked || !frame.controls) {
        s.tracking = false;
        s.aim_valid = false;
        s.firing = s.squid = s.special = false;
        s.yaw_delta = s.pitch_delta = 0;
        std::lock_guard lock(s.shared);
        s.map_visible = false;
        return false;
    }
    if (!s.tracking) {
        s.body = {};
        if (frame.head.valid) s.body.recenter(frame.head.position.y);
    }
    s.tracking = true;
    if (!view_active()) return false;
    const Options o = options();
    out = s.body.update(frame, o.body);
    for (int i = 0; i < out.pulse_count; ++i) vibrate(out.pulses[i]);
    if (out.recenter) s.recenter = true;
    s.world_yaw = wrap_angle(s.world_yaw + out.turn);
    if (frame.head.valid && s.anchored) {
        const Vec3 move = turn({out.move_x, 0, -out.move_y}, yaw_of(frame.head.forward()) + s.world_yaw - s.game_yaw);
        out.move_x = move.x;
        out.move_y = -move.z;
    }
    s.firing = out.fire;
    s.squid = out.squid;
    s.special = out.special;
    s.now = frame.time;
    {
        std::lock_guard lock(s.shared);
        s.map_visible = out.map.visible;
    }
    s.aim_valid = out.aim;
    s.yaw_delta = s.pitch_delta = 0;
    if (out.aim && s.anchored && !s.recenter) {
        const Vec3 aim = turn(out.aim_direction, s.world_yaw);
        s.yaw_delta = -wrap_angle(yaw_of(aim) - s.game_yaw) * o.aim_gain;
        s.pitch_delta = (std::clamp(pitch_of(aim), -75 * kDegrees, 60 * kDegrees) - s.game_pitch) * o.aim_gain;
    }
    return true;
}

bool aim_active() {
    return state().aim_valid;
}

float take_yaw() {
    return std::exchange(state().yaw_delta, 0.0f);
}

float take_pitch() {
    return std::exchange(state().pitch_delta, 0.0f);
}

bool view(const float player[3], const float focus[3], const float game_pos[3], const float game_at[3], float pos[3],
          float at[3], float up[3], float aspect, float fovy) {
    if (!enabled()) return false;
    State& s = state();
    if (!s.frame_valid) return false;
    const Frame& f = s.frame;
    const Options o = options();
    const Vec3 delta = to_vec(game_at) - to_vec(game_pos);
    const float distance = length(delta);
    if (!(distance > 1e-4f) || !std::isfinite(distance) || !std::isfinite(player[0]) || !std::isfinite(player[1]) ||
        !std::isfinite(player[2]))
        return false;
    const Vec3 game_forward = delta * (1.0f / distance);
    s.game_yaw = yaw_of(game_forward);
    s.game_pitch = pitch_of(game_forward);
    if (s.recenter || !s.anchored) {
        // The head looks where the game camera looks; the play area centre is under the head.
        s.world_yaw = wrap_angle(s.game_yaw - yaw_of(f.head.forward()));
        s.centre = f.head.position;
        s.body.recenter(f.head.position.y);
        s.recenter = false;
        s.anchored = true;
        RBREW_LOG_INFO("vr", "first person anchored, world yaw %.1f", s.world_yaw / kDegrees);
    }

    // The character's eye height: the game camera's focus sits at the head, unless told otherwise.
    const float measured = focus[1] - player[1];
    if (o.eye_units > 0)
        s.eye_units = o.eye_units;
    else if (s.body.form() == Body::Form::Human && measured > 2.0f && measured < 60.0f)
        s.eye_units += (measured - s.eye_units) * 0.05f;
    const float scale = s.eye_units / o.user_eye; // game units per metre

    // The head's motion from the centre, limited so it cannot lean far into walls.
    Vec3 lean = f.head.position - s.centre;
    lean.y = std::min(f.head.position.y - s.body.standing_level(), 0.0f);
    const float flat = std::sqrt(lean.x * lean.x + lean.z * lean.z);
    if (flat > o.lean_radius) {
        // Walking further moves the centre along: the view stops at the radius.
        const float pull = (flat - o.lean_radius) / flat;
        s.centre.x += lean.x * pull;
        s.centre.z += lean.z * pull;
        lean.x -= lean.x * pull;
        lean.z -= lean.z * pull;
    }

    // Squid form: close to the surface, eased over about 0.1 s.
    const bool squid = s.body.form() == Body::Form::Squid;
    const float eye_target =
        squid ? s.eye_units * o.squid_ratio : std::max(s.eye_units + lean.y * scale, s.eye_units * 0.3f);
    const double now = f.time;
    const float dt = s.last_view_time < 0 ? 1.0f : float(std::clamp(now - s.last_view_time, 0.0, 0.1));
    s.last_view_time = now;
    if (test_turn_rate() != 0) s.world_yaw = wrap_angle(s.world_yaw + test_turn_rate() * dt);
    const float ease = std::min(dt * 15.0f, 1.0f);
    s.eye_now += (eye_target - s.eye_now) * ease;
    s.squid_blend += ((squid ? 1.0f : 0.0f) - s.squid_blend) * ease;

    // Orientation: the head's, turned into the world. The horizon stays the head's own even on walls.
    const Quat orientation = yaw_rotation(s.world_yaw) * f.head.orientation;
    const Vec3 forward = rotate(orientation, {0, 0, -1});
    const Vec3 head_up = rotate(orientation, {0, 1, 0});
    Vec3 ahead{forward.x, 0, forward.z};
    ahead = normalized(ahead);
    // A squid hugs the surface it swims on: no leaning, and the eye stays off the surface (walls included).
    const Vec3 offset = turn(Vec3{lean.x, 0, lean.z}, s.world_yaw) * (scale * (1.0f - s.squid_blend));
    const Vec3 base = to_vec(player) + Vec3{0, s.eye_now, 0};
    const Vec3 clearance = surface_clearance(base, to_vec(game_pos), o.squid_clearance * scale) * s.squid_blend;
    const Vec3 eye = base + offset + clearance + ahead * (o.eye_forward * scale * (squid ? 0.0f : 1.0f));
    const Vec3 target = eye + forward * 10.0f;
    pos[0] = eye.x, pos[1] = eye.y, pos[2] = eye.z;
    at[0] = target.x, at[1] = target.y, at[2] = target.z;
    up[0] = head_up.x, up[1] = head_up.y, up[2] = head_up.z;

    std::lock_guard lock(s.shared);
    s.rendered = {f.head, turn(game_forward, -s.world_yaw), aspect, std::clamp(fovy, 20.0f, 120.0f), s.aim_valid};
    s.frames_since_view.store(0, std::memory_order_relaxed);
    s.in_first_person.store(true, std::memory_order_release);
    return true;
}

bool view_active() {
    return state().in_first_person.load(std::memory_order_acquire);
}

void end_frame() {
    State& s = state();
    const uint32_t frames = s.frames_since_view.load(std::memory_order_relaxed);
    if (frames <= kFreshFrames) s.frames_since_view.store(frames + 1, std::memory_order_relaxed);
}

bool rendered_view(RenderedView& view) {
    State& s = state();
    if (s.frames_since_view.load(std::memory_order_relaxed) > kFreshFrames) return false;
    std::lock_guard lock(s.shared);
    if (!s.rendered.head.valid) return false;
    view = s.rendered;
    return true;
}

bool wrist_map_visible() {
    State& s = state();
    std::lock_guard lock(s.shared);
    return s.map_visible;
}

bool ink_level(float& level) {
    State& s = state();
    std::lock_guard lock(s.shared);
    if (s.ink_level < 0) return false;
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
    double next_sample = 0;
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
    p.next_sample = 0;
}
} // namespace

void player_update(uint8_t* mem, uint32_t player) {
    if (!view_active() || !mem || !rbrew_memory_accessible(mem, player, kPlayerBytes)) return;
    State& s = state();
    static Probes p;
    if (player != p.player) setup(p, mem, player);
    if (s.now < p.next_sample) return;
    p.next_sample = s.now + 1.0 / 30.0;
    for (uint32_t i = 0; i < kPlayerFields; ++i) p.values[i] = gx2env::rf(mem, player + i * 4);
    for (size_t c = 0; c < p.slots.size(); ++c) {
        const uint32_t target = gx2env::r32(mem, player + p.slots[c]);
        float* out = p.values.data() + kPlayerFields + c * kChildFields;
        const bool accessible = target >= gx2env::kHeapBase && target <= gx2env::kHeapEnd - kChildBytes &&
                                rbrew_memory_accessible(mem, target, kChildBytes);
        if (target != p.targets[c] || !accessible) {
            // Another object now: its fields start over.
            for (uint32_t i = 0; i < kChildFields; ++i) {
                p.ink.forget(kPlayerFields + c * kChildFields + i);
                p.special.forget(kPlayerFields + c * kChildFields + i);
                out[i] = 0.0f;
            }
            p.targets[c] = accessible ? target : 0;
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
        RBREW_LOG_INFO("vr", "ink tank at player %s (RBREW_VR_INK_FIELD)", field_name(p, p.ink.found()).c_str());
    }
    if (p.special.found() >= 0 && p.special.found() != p.special_field) {
        RBREW_LOG_INFO("vr", "special gauge at player %s (RBREW_VR_SPECIAL_FIELD)",
                       field_name(p, p.special.found()).c_str());
    }
    p.ink_field = p.ink.found();
    p.special_field = p.special.found();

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
    if (enabled()) vibrate(Body::pulse_for(event, options().body));
}

} // namespace rbrew_vr
