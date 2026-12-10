// First-person VR body logic (hooks/vr_body.h): squid form, jumps, swings, bomb throws, wrist map, turning.
#include "hooks/vr_body.h"
#include "hooks/vr_game_probe.h"
#include "hooks/vr_latency.h"
#include "hooks/vr_options.h"
#include "hooks/vr_presentation.h"
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <tuple>

using namespace rbrew_vr;

static void check(bool ok, const char* what) {
    if (!ok) throw std::runtime_error(what);
}

static bool near(float a, float b, float eps = 1e-4f) {
    return std::fabs(a - b) < eps;
}

static Pose at(Vec3 position, Quat orientation = {}) {
    Pose p;
    p.position = position;
    p.orientation = orientation;
    p.valid = true;
    p.velocity_valid = true;
    return p;
}

static void math() {
    const Vec3 ahead{0, 0, -1};
    check(near(yaw_of(ahead), 0), "ahead is yaw 0");
    check(near(yaw_of({1, 0, 0}), 1.5707963f), "right is +90 degrees");
    for (float yaw : {0.3f, -1.2f, 2.5f}) {
        check(near(yaw_of(turn({0.2f, 0, -1}, yaw)), wrap_angle(yaw_of({0.2f, 0, -1}) + yaw)), "turn adds yaw");
        const Vec3 rotated = rotate(yaw_rotation(yaw), {0.2f, 0.4f, -1});
        const Vec3 turned = turn({0.2f, 0.4f, -1}, yaw);
        check(near(rotated.x, turned.x) && near(rotated.y, turned.y) && near(rotated.z, turned.z),
              "yaw_rotation turns like turn()");
    }
    const Quat q = from_basis({0, 0, -1}, {0, 1, 0}, {1, 0, 0});
    const Vec3 x = rotate(q, {1, 0, 0});
    check(near(x.x, 0) && near(x.z, -1), "from_basis maps +X");
}

static void stance() {
    Settings s;
    StanceDetector c;
    double t = 0;
    auto step = [&](float y) { return c.update(y, t += 0.011, s); };
    for (int i = 0; i < 30; ++i) check(!step(0.0f).squid, "standing");
    check(!step(-0.12f).squid, "a nod is not a crouch");
    check(!step(-0.25f).squid, "below the threshold, before the dwell");
    for (int i = 0; i < 6; ++i) step(-0.25f);
    check(step(-0.25f).squid, "a light crouch is squid form");
    check(step(-0.16f).squid, "half way up stays squid (hysteresis)");
    check(!step(-0.1f).squid, "standing up is human at once");
    check(!step(0.0f).jump, "standing up from a crouch is not a jump");

    // A taller stance raises the level once the head stays there; the crouch is measured from it.
    for (int i = 0; i < 40; ++i) step(0.2f);
    check(near(c.level(), 0.2f), "the level follows the head up");
    for (int i = 0; i < 10; ++i) step(-0.05f);
    check(step(-0.05f).squid, "crouch from the new level");
    for (int i = 0; i < 40; ++i) step(0.2f);

    // A jump: the head rises fast past the level. B is pressed once, briefly.
    int pressed = 0;
    float y = 0.2f;
    for (int i = 0; i < 40; ++i) {
        const float v = 1.6f - 9.8f * float(i) * 0.011f; // ballistic head, 1.6 m/s at take-off
        y = std::max(0.2f, y + v * 0.011f);
        if (step(y).jump) ++pressed;
    }
    check(pressed > 0 && pressed <= 12, "a real jump presses B for a few frames");
    check(near(c.level(), 0.2f), "the top of a jump leaves the standing level");
    bool again = false, squid = false;
    for (int i = 0; i < 30; ++i) {
        const StanceDetector::Out out = step(0.2f);
        again = again || out.jump;
        squid = squid || out.squid;
    }
    check(!again && !squid, "landing is neither a jump nor a crouch");

    // Rising slowly onto the toes is not a jump.
    for (int i = 0; i < 20; ++i) check(!step(0.2f + 0.004f * float(i)).jump, "a slow rise is not a jump");

    Settings no_jump = s;
    no_jump.jump = false;
    StanceDetector d;
    t = 0;
    d.update(0.0f, t, no_jump);
    check(!d.update(0.15f, t += 0.011, no_jump).jump, "the jump gesture can be turned off");
}

static void swing() {
    SwingDetector d;
    Pose hand = at({});
    hand.linear_velocity = {0, 3, 0};
    check(d.update(hand, 0.0, 2.0f, 0.12f), "a fast swing fires");
    check(!d.update(hand, 0.05, 2.0f, 0.12f), "one swing, one shot");
    hand.linear_velocity = {0, 0.5f, 0};
    d.update(hand, 0.08, 2.0f, 0.12f);
    hand.linear_velocity = {0, 3, 0};
    check(!d.update(hand, 0.1, 2.0f, 0.12f), "the minimum interval holds");
    check(d.update(hand, 0.2, 2.0f, 0.12f), "the next swing after the interval");
}

static void bomb() {
    Settings s;
    BombThrow b;
    Pose hand = at({}, {});
    hand.linear_velocity = {0, 0, 0};
    auto out = b.update(true, hand, 0.0, s);
    check(out.spawned && out.hold && !out.aim, "the grip spawns a bomb and holds the sub weapon");
    hand.linear_velocity = {0, 1.0f, -3.0f}; // overhand, forward and up
    out = b.update(true, hand, 0.05, s);
    hand.linear_velocity = {0, 0, -0.5f};
    out = b.update(false, hand, 0.1, s);
    check(out.thrown && out.aim && out.hold, "the release throws, still holding while the aim turns");
    check(out.direction.y > 0 && out.direction.z < 0, "the throw goes along the hand's motion");
    int updates = 0;
    while (out.hold && updates < 10) {
        out = b.update(false, hand, 0.1 + 0.01 * ++updates, s);
    }
    check(!out.hold && updates >= 4 && updates <= 6, "the bomb leaves about 50 ms after the hand");
    out = b.update(false, hand, 0.3, s);
    check(!out.hold && !out.aim, "idle again");

    // No throw motion: it goes where the hand points (the button alternative).
    b.update(true, hand, 1.0, s);
    hand.linear_velocity = {};
    out = b.update(false, hand, 1.5, s);
    check(out.thrown && near(out.direction.z, -1), "a still release throws along the pointer");
}

static void wrist_map() {
    Settings s;
    WristMap m;
    // Left watch pose across the chest: back (-X) towards the eyes (+Z), pinky (-Y) up (+Y), fingers (-Z) right (+X).
    const Quat left_watch = from_basis({0, 0, -1}, {0, -1, 0}, {-1, 0, 0});
    const Pose wrist = at({0, 1.4f, -0.35f}, left_watch);
    const Pose head = at({0, 1.55f, 0.0f});
    Pose pointer = at({-0.07f, 1.4f, -0.1f}); // pointing forward (-Z) at the screen's middle (shifted -0.07 along +X)
    auto out = m.update(wrist, head, pointer, false, true, s);
    check(out.visible, "the watch face turned to the eyes shows the map");
    check(out.pointed && !out.touched, "the other hand points at it");
    check(near(out.u, 0.5f, 0.05f), "pointing at the middle");
    out = m.update(wrist, head, pointer, true, true, s);
    check(out.touched, "the trigger touches");
    const Pose turned_away = at({0, 1.4f, -0.35f}, from_basis({0, 0, 1}, {0, -1, 0}, {1, 0, 0}));
    out = m.update(turned_away, head, pointer, false, true, s);
    check(!out.visible, "lowered or turned away: hidden");

    const Pose screen = WristMap::screen_pose(wrist, true);
    const Vec3 right = rotate(screen.orientation, {1, 0, 0});
    const Vec3 up = rotate(screen.orientation, {0, 1, 0});
    const Vec3 face = rotate(screen.orientation, {0, 0, 1});
    check(screen.valid && face.z > 0.99f && up.y > 0.99f && right.x > 0.99f,
          "left watch screen sits upright with fingers on the right");

    // Right watch pose across the chest: back (+X) towards the eyes (+Z), pinky (-Y) up (+Y), fingers (-Z) left (-X).
    const Quat right_watch = from_basis({0, 0, 1}, {0, -1, 0}, {1, 0, 0});
    const Pose rscreen = WristMap::screen_pose(at({0, 1.4f, -0.35f}, right_watch), false);
    const Vec3 rright = rotate(rscreen.orientation, {1, 0, 0});
    const Vec3 rup = rotate(rscreen.orientation, {0, 1, 0});
    const Vec3 rface = rotate(rscreen.orientation, {0, 0, 1});
    check(rscreen.valid && rface.z > 0.99f && rup.y > 0.99f && rright.x > 0.99f,
          "right watch screen sits upright across the forearm");

    const Pose gauge = gauge_pose(at({0, 1.2f, -0.3f}, from_basis({0, 1, 0}, {-1, 0, 0}, {0, 0, 1})), true);
    check(gauge.valid && rotate(gauge.orientation, {0, 0, 1}).y > 0.99f, "the gauge lies on the back of the hand");
}

static void sticks_and_triggers() {
    float x = 0.08f, y = 0.05f;
    radial_deadzone(x, y, 0.12f);
    check(x == 0 && y == 0, "drift inside the deadzone is centred");
    x = 1.0f, y = 0.0f;
    radial_deadzone(x, y, 0.12f);
    check(near(x, 1.0f), "the edge still reaches 1");
    x = 0.56f, y = 0.0f;
    radial_deadzone(x, y, 0.12f);
    check(near(x, 0.5f), "rescaled past the deadzone");

    check(!analog_button(0.5f, false) && analog_button(0.6f, false), "pressed above 0.55");
    check(analog_button(0.4f, true) && !analog_button(0.3f, true), "released below 0.35");

    DirectionFilter filter;
    Vec3 v = filter.update({0, 0, -1}, 0.0, 1.5f, 6.0f);
    check(near(v.z, -1), "the first sample passes");
    // Tremor: a 0.3 degree jitter is mostly removed.
    float worst = 0;
    for (int i = 1; i < 120; ++i) {
        const float jitter = (i & 1) ? 0.005f : -0.005f;
        v = filter.update(normalized({jitter, 0, -1}), i / 60.0, 1.5f, 6.0f);
        worst = std::fmax(worst, std::fabs(v.x));
    }
    check(worst < 0.002f, "tremor is smoothed");
    // A fast flick follows within a few frames.
    double t = 2.0;
    for (int i = 0; i < 6; ++i) v = filter.update(normalized({1, 0, -1}), t += 1 / 60.0, 1.5f, 6.0f);
    check(v.x > 0.6f, "a flick passes through");
    Vec3 off = filter.update({0, 1, 0}, t + 1 / 60.0, 0.0f, 6.0f);
    check(near(off.y, 1), "cutoff 0 turns the filter off");

    Settings s;
    Body b;
    Frame f;
    f.head = at({0, 0, 0});
    f.aim[kRight] = at({0.2f, -0.3f, -0.3f});
    f.trigger[kRight] = 0.6f;
    Intent in = b.update(f, s);
    check(in.fire, "a firm press fires");
    f.trigger[kRight] = 0.45f;
    f.time += 0.011;
    in = b.update(f, s);
    check(in.fire, "easing off half way keeps firing");
    f.trigger[kRight] = 0.2f;
    f.time += 0.011;
    in = b.update(f, s);
    check(!in.fire, "letting go stops");
    f.stick_x[kLeft] = 0.1f;
    f.time += 0.011;
    in = b.update(f, s);
    check(in.move_x == 0, "a drifting move stick stands still");
}

static void wrist_trigger() {
    Settings s;
    Body b;
    Frame f;
    f.head = at({0, 1.6f, -0.3f});
    f.grip[kLeft] = at({0, 1.2f, -0.3f}, from_basis({0, -1, 0}, {1, 0, 0}, {0, 0, 1}));
    const Pose at_map = at({0, 1.4f, -0.23f}, from_basis({1, 0, 0}, {0, 0, -1}, {0, 1, 0}));
    const Pose ahead = at({0, 1.4f, -0.23f});
    f.aim[kRight] = at_map;
    f.trigger[kRight] = 1.0f;
    auto intent = b.update(f, s);
    check(intent.map.touched && !intent.fire, "a press on the map touches the GamePad");
    f.aim[kRight] = ahead;
    intent = b.update(f, s);
    check(!intent.fire && !intent.map.touched, "leaving the map with the trigger held cannot fire");
    f.trigger[kRight] = 0.0f;
    b.update(f, s);
    f.trigger[kRight] = 1.0f;
    check(b.update(f, s).fire, "a fresh press aims the weapon");
    f.aim[kRight] = at_map;
    intent = b.update(f, s);
    check(intent.fire && !intent.map.touched, "firing continues across the wrist");
}

static void presentation() {
    check(square_render_size(960, 540) == 720, "540p and a 720-square image cost the same pixels");
    check(square_render_size(1280, 720) == 960, "720p and a 960-square image cost the same pixels");
    check(upscaled_size(720, 720, 4096, 4096) == std::array{1080u, 1080u}, "Quest profile upscales to 1080 square");
    check(upscaled_size(960, 540, 1024, 1024) == std::array{1024u, 576u}, "runtime limits preserve aspect");
    check(upscaled_size(1920, 1080, 4096, 4096) == std::array{1920u, 1080u}, "native high resolutions pass through");
    for (float aspect : {1.0f, kTvAspect})
        for (float fovy : {60.0f, 95.0f, 110.0f}) {
            const auto scale = hud_scale(aspect, fovy);
            check(near(scale[0] * aspect / scale[1], kTvAspect), "HUD keeps its TV proportions");
            check(scale[0] * std::tan(fovy * kDegreesToRadians * 0.5f) * aspect <= 0.782f,
                  "HUD fits in the central horizontal field of view");
        }

    // The HUD's own layer: a centred rectangle that holds the squeezed HUD, shown at the same angles.
    for (const auto& [width, height, aspect] :
         {std::tuple{720u, 720u, 1.0f}, std::tuple{1280u, 720u, kTvAspect}, std::tuple{961u, 541u, 961.0f / 541.0f}}) {
        const float fovy = 95.0f;
        const HudRect rect = hud_rect(width, height, aspect, fovy);
        const auto scale = hud_scale(aspect, fovy);
        check(rect.x + rect.width <= width && rect.y + rect.height <= height, "the HUD rectangle is inside the frame");
        check(rect.x == width - rect.x - rect.width && rect.y == height - rect.y - rect.height,
              "the HUD rectangle is centred");
        check(rect.width >= scale[0] * float(width) && rect.height >= scale[1] * float(height),
              "the HUD rectangle holds the whole HUD");
        check(rect.width <= scale[0] * float(width) + 4 && rect.height <= scale[1] * float(height) + 4,
              "the HUD rectangle is no larger than needed");
        const auto size = hud_quad_size(rect, width, height, aspect, fovy, 2.0f);
        const float tan_y = std::tan(fovy * kDegreesToRadians * 0.5f);
        check(near(size[0] * 0.5f / 2.0f, tan_y * aspect * float(rect.width) / float(width), 1e-5f) &&
                  near(size[1] * 0.5f / 2.0f, tan_y * float(rect.height) / float(height), 1e-5f),
              "the HUD quad covers the angles its pixels cover in the projection");
    }
    const auto full = hud_quad_size({0, 0, 100, 100}, 100, 100, 1.0f, 90.0f, 1.0f);
    check(near(full[0], 2.0f) && near(full[1], 2.0f), "a whole 90 degree square frame is 2 m wide at 1 m");
}

static void squid_clearance() {
    // A squid swimming up the wall x = 0; the game camera is out in the room (+x), lower down.
    const Vec3 eye{0, 40, 0};
    const Vec3 off = surface_clearance(eye, {30, 20, 5}, 3.0f);
    check(off.x > 0 && near(off.y, 0) && near(length(off), 3.0f), "the eye moves off the wall, towards the room");
    check(near(length(surface_clearance(eye, {4, 0, 0}, 3.0f)), 2.0f), "at most half way to the game camera");
    const Vec3 none = surface_clearance(eye, {0, 80, 0}, 3.0f);
    check(near(length(none), 0), "a camera straight above or below gives no direction");
    check(near(length(surface_clearance(eye, {30, 20, 5}, 0.0f)), 0), "the clearance can be turned off");
}

static void body() {
    Settings s;
    Body b;
    Frame f;
    f.head = at({0, 0, 0});
    f.aim[kRight] = at({0.2f, -0.3f, -0.3f});
    f.aim[kLeft] = at({-0.2f, -0.3f, -0.3f});
    f.grip[kLeft] = f.aim[kLeft];
    f.time = 0;
    Intent in = b.update(f, s);
    check(!in.squid && in.aim && near(in.aim_direction.z, -1), "standing, aiming with the right hand");

    f.trigger[kRight] = 1.0f;
    f.time += 0.011;
    in = b.update(f, s);
    check(in.fire && in.pulse_count > 0, "the trigger fires, with a pulse");

    f.trigger[kLeft] = 1.0f;
    f.time += 0.011;
    in = b.update(f, s);
    check(in.squid && !in.fire, "the left trigger is the squid button; a squid does not shoot");
    f.trigger[kLeft] = 0.0f;

    f.stick_x[kRight] = 1.0f;
    f.time += 0.011;
    in = b.update(f, s);
    check(near(in.turn, 30.0f * 3.14159265f / 180.0f), "the right stick snaps 30 degrees");
    f.time += 0.011;
    in = b.update(f, s);
    check(in.turn == 0, "one snap per push");
    f.stick_x[kRight] = 0.0f;

    f.head = at({0, 0.1f, 0});
    f.time += 0.011;
    check(b.update(f, s).b, "a real jump presses B");
    f.head = at({0, 0, 0});
    for (int i = 0; i < 20; ++i) {
        f.time += 0.011;
        in = b.update(f, s);
    }
    check(!in.b && !in.squid, "B lets go after the jump");

    // Holding Y re-centres; a tap stays the game's Y.
    f.y = true;
    f.time += 0.1;
    in = b.update(f, s);
    check(in.y && !in.recenter, "a tap of Y");
    f.time += 0.5;
    in = b.update(f, s);
    check(in.recenter, "a held Y re-centres");

    Settings buttons_only = s;
    buttons_only.gestures = false;
    Body plain;
    f = {};
    f.head = at({0, 0, 0});
    plain.update(f, buttons_only);
    f.head = at({0, -0.6f, 0});
    for (int i = 0; i < 20; ++i) {
        f.time += 0.011;
        in = plain.update(f, buttons_only);
    }
    check(!in.squid, "without gestures a crouch does nothing");
    f.head = at({0, 0.1f, 0});
    f.time += 0.011;
    check(!plain.update(f, buttons_only).b, "without gestures a jump does nothing");
    f.squeeze[kLeft] = 1.0f;
    in = plain.update(f, buttons_only);
    check(in.sub, "without gestures the left grip is the sub weapon button");
}

static void gauge_probe() {
    // Field 0: the ink tank. Field 1: a timer that only falls. Field 2: a position. Field 3: the special gauge.
    GaugeProbe ink({10, 5, true}), special({8, 10, false});
    ink.resize(4);
    special.resize(4);
    float v[4] = {100, 50, 3, 0};
    using E = GaugeProbe::Expect;
    for (int round = 0; round < 6 && ink.found() < 0; ++round) {
        for (int i = 0; i < 5; ++i) { // firing: ink falls, the timer falls, the gauge rises
            v[0] -= 4;
            v[1] -= 1;
            v[2] += 0.5f;
            v[3] = std::fmin(v[3] + 3, 100);
            ink.sample(v, E::Falls);
            special.exclude(ink.found());
            special.sample(v, E::Rises);
        }
        for (int i = 0; i < 5; ++i) { // squid: ink refills, the timer still falls, the position moves
            v[0] += 4;
            v[1] -= 1;
            v[2] -= 0.7f;
            ink.sample(v, E::Rises);
            special.sample(v, E::Holds);
        }
    }
    check(ink.found() == 0, "the ink tank is the field that falls firing and refills as a squid");
    check(ink.scale(0) == 100.0f, "a 0..100 tank");
    for (int i = 0; i < 10 && special.found() < 0; ++i) {
        v[3] = std::fmin(v[3] + 3, 100);
        special.sample(v, E::Rises);
    }
    check(special.found() == 3, "the special gauge rises while firing and holds otherwise");

    GaugeProbe out_of_range;
    out_of_range.resize(1);
    float big = 500;
    for (int i = 0; i < 100; ++i, big -= 1) out_of_range.sample(&big, E::Falls);
    check(out_of_range.found() < 0, "values beyond 100 are no gauge");
}

static void options() {
    Options o;
    o.fovy = 100;
    o.square_view = true;
    o.upscale = false;
    o.antialias = false;
    o.anisotropy = 8;
    o.body.weapon = WeaponClass::Charger;
    o.body.left_handed = true;
    o.refresh = 90;
    o.boost = false;
    o.theater = true;
    o.hud_layer = false;
    o.squid_clearance = 0.7f;
    Options back;
    decode(encode(o), back);
    check(back.fovy == 100 && back.square_view && back.body.weapon == WeaponClass::Charger, "vr.ini round trip");
    check(!back.upscale, "spatial upscaling preference round trips");
    check(!back.antialias, "edge smoothing preference round trips");
    check(back.anisotropy == 8, "texture filtering preference round trips");
    check(!back.hud_layer && near(back.squid_clearance, 0.7f), "HUD layer and squid clearance round trip");
    Options rounded;
    decode("anisotropy=5\n", rounded);
    check(rounded.anisotropy == 4, "anisotropy rounds down to a supported ratio");
    check(back.body.left_handed && back.refresh == 90 && !back.boost && back.theater, "vr.ini round trip (flags)");

    Options odd;
    decode("# comment\nfovy=300\nrefresh=10\nunknown=1\naim_gain=5\nweapon=bucket\n", odd);
    check(odd.fovy == 110 && odd.refresh == 60 && odd.aim_gain == 1.0f, "out of range values are clamped");
    check(odd.body.weapon == WeaponClass::Shooter, "an unknown weapon is a shooter");

#if !defined(_WIN32)
    setenv("RBREW_VR_FOVY", "80", 1);
    setenv("RBREW_XR_PERF", "sustained", 1);
    Options env = back;
    apply_environment(env);
    unsetenv("RBREW_VR_FOVY");
    unsetenv("RBREW_XR_PERF");
    check(env.fovy == 80 && !env.boost && env.square_view, "a set variable wins, the rest stays");
#endif
}

static void latency() {
    constexpr float kDeg = 3.14159265f / 180.0f;
    // A steady yaw turn integrated ahead matches the turn applied directly.
    const Quat start = yaw_rotation(0.2f);
    const Quat ahead = integrate(start, {0, -1.5f, 0}, 0.08f); // yaw_rotation turns about +Y by -yaw
    check(near(yaw_of(rotate(ahead, {0, 0, -1})), 0.2f + 1.5f * 0.08f), "integrate turns by speed x time");
    check(near(angle_between(start, ahead), 0.12f), "angle between two orientations");
    check(near(angle_between(start, integrate(start, {}, 1.0f)), 0), "no velocity, no turn");

    LatencyEstimate estimate;
    check(!estimate.ready(), "no estimate before samples");
    for (int i = 0; i < 600; ++i) estimate.add(i % 2 ? 0.07 : 0.09);
    estimate.add(3.0); // a stall is not a latency
    check(estimate.ready() && std::abs(estimate.value() - 0.08) < 0.002, "estimate settles on the mean");
    for (int i = 0; i < 20; ++i) estimate.add(0.08 + i * 0.01); // one image up for 20 display frames
    check(estimate.value() < 0.09, "a stall moves the estimate a little");
    for (int i = 0; i < 600; ++i) estimate.add(0.05);
    check(std::abs(estimate.value() - 0.05) < 0.002, "a faster game lowers it");
    for (int i = 0; i < 600; ++i) estimate.add(0.07);
    check(std::abs(estimate.value() - 0.07) < 0.002, "a slower game raises it");

    // A 95 degree layer seen by an eye with a narrower view: covered until the head turns past the margin.
    const Fov eye{-45 * kDeg, 45 * kDeg, 45 * kDeg, -45 * kDeg};
    const float half = 47.5f * kDeg;
    check(uncovered_degrees({}, eye, {}, half, half) == 0, "a wider layer covers the view");
    check(uncovered_degrees(yaw_rotation(2 * kDeg), eye, {}, half, half) == 0, "a small turn stays covered");
    check(near(uncovered_degrees(yaw_rotation(10 * kDeg), eye, {}, half, half), 7.5f, 0.05f),
          "past the margin the edge shows");
    check(near(uncovered_degrees(yaw_rotation(-10 * kDeg), eye, {}, half, half), 7.5f, 0.05f), "either side");
    check(uncovered_degrees(yaw_rotation(10 * kDeg), eye, yaw_rotation(10 * kDeg), half, half) == 0,
          "a layer that turned with the head covers it");

    // Overscan: the border makes the layer reach the asked degrees further out.
    check(overscan_border(1440, 1440, 1.0f, 95.0f, 0)[0] == 0, "no overscan, no border");
    const auto border = overscan_border(1440, 1440, 1.0f, 95.0f, 5.0f);
    const float reach = std::atan(std::tan(47.5f * kDeg) * (1440 + 2 * border[1]) / 1440.0f) / kDeg;
    check(border[0] == border[1] && near(reach, 52.5f, 0.05f), "the layer reaches 5 degrees further");
    const auto wide = overscan_border(1600, 900, 16.0f / 9.0f, 60.0f, 5.0f);
    check(wide[0] > wide[1] && wide[1] > 0, "a wide frame grows on both axes");

    TestTurn steady{1.0f, 0};
    check(near(steady.yaw(0.5), 0.5f) && near(steady.speed(3.0), 1.0f), "steady test turn");
    TestTurn swing{3.0f, 0.5f};
    check(near(swing.speed(0), 3.0f) && std::abs(swing.yaw(10.0)) <= 0.5f, "a swing stays within its amplitude");
    check(near((swing.yaw(1.0005) - swing.yaw(0.9995)) / 0.001f, swing.speed(1.0), 2e-3f), "swing speed");
}

int main() {
    try {
        math();
        stance();
        swing();
        bomb();
        wrist_map();
        sticks_and_triggers();
        wrist_trigger();
        presentation();
        squid_clearance();
        body();
        gauge_probe();
        options();
        latency();
    } catch (const std::exception& e) {
        std::fprintf(stderr, "vr body: %s\n", e.what());
        return 1;
    }
    std::printf("vr body: ok\n");
    return 0;
}
