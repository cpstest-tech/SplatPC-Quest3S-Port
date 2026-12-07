// vr_options.h - player options of VR (the VR page of the settings menu), kept in vr.ini next to settings.ini.
// A set RBREW_VR_* / RBREW_XR_* variable wins over the file at start, as in port_settings.h.
// No I/O here: hooks/vr_first_person.cpp reads and writes the file, the tests check the text form.
#pragma once
#include "vr_body.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <sstream>
#include <string>
#include <string_view>

namespace rbrew_vr {

struct Options {
    Settings body;
    bool theater = false;    // a virtual screen instead of first person (at the next start)
    float fovy = 95.0f;      // vertical degrees the game renders; the layer is shown with the same
    bool square_view = true; // use the render budget for the field of view covered by the headset
    bool upscale = true;
    bool antialias = true;
    bool hud_layer = true;        // the HUD on its own head-locked layer, drawn by the compositor at the display rate
    int anisotropy = 1;           // minimum texture anisotropy: 1 (as the game asks), 2, 4, 8 or 16
    float user_eye = 1.6f;        // the player's standing eye height (metres): sets the world scale
    float eye_units = 0.0f;       // the character's eye height in game units, 0 = from the game camera's focus
    float squid_ratio = 0.35f;    // squid eye height, as a share of the character's
    float squid_clearance = 0.4f; // squid eye kept this far off the surface it swims on (metres), towards the open side
    float lean_radius = 0.4f;     // head motion away from the play centre before it stops (metres)
    float eye_forward = 0.35f;    // view this far ahead of the head (metres), out of the character's own model
    float aim_gain = 0.85f;       // share of the aim error the game camera turns by per frame
    float predict = 1.0f;         // the head is predicted this share of the measured render delay ahead (vr_latency.h)
    float overscan = 10.0f;       // degrees past the rendered view on each side, filled with its repeated edge
    int refresh = 120;            // display refresh rate asked for (Hz)
    bool boost = true;            // highest CPU/GPU clocks; off = the level the headset holds without heating up
    float screen_width = 2.4f, screen_distance = 2.2f; // theater screen (metres)
};

inline const char* const kWeaponNames[] = {"shooter", "roller", "brush", "charger", "splatling"};

// Every plain option with its vr.ini key and its environment variable.
template <class Visit> void each_option(Options& o, Visit&& visit) {
    Settings& b = o.body;
    visit("gestures", "RBREW_VR_GESTURES", b.gestures);
    visit("left_handed", "RBREW_VR_LEFT_HANDED", b.left_handed);
    visit("crouch_enter", "RBREW_VR_CROUCH_ENTER", b.crouch_enter);
    visit("crouch_exit", "RBREW_VR_CROUCH_EXIT", b.crouch_exit);
    visit("crouch_dwell", "RBREW_VR_CROUCH_DWELL", b.crouch_dwell);
    visit("jump", "RBREW_VR_JUMP", b.jump);
    visit("jump_rise", "RBREW_VR_JUMP_RISE", b.jump_rise);
    visit("jump_speed", "RBREW_VR_JUMP_SPEED", b.jump_speed);
    visit("snap_turn", "RBREW_VR_SNAP_TURN", b.snap_turn);
    visit("smooth_turn", "RBREW_VR_SMOOTH_TURN", b.smooth_turn);
    visit("throw_speed", "RBREW_VR_THROW_SPEED", b.throw_speed);
    visit("flick_speed", "RBREW_VR_FLICK_SPEED", b.flick_speed);
    visit("paint_drop", "RBREW_VR_PAINT_DROP", b.paint_drop);
    visit("wrist_view", "RBREW_VR_WRIST_VIEW", b.wrist_view);
    visit("charge_seconds", "RBREW_VR_CHARGE_SECONDS", b.charge_seconds);
    visit("deadzone", "RBREW_VR_DEADZONE", b.stick_deadzone);
    visit("aim_smooth", "RBREW_VR_AIM_SMOOTH", b.aim_smooth);
    visit("aim_beta", "RBREW_VR_AIM_BETA", b.aim_beta);
    visit("fovy", "RBREW_VR_FOVY", o.fovy);
    visit("square_view", "RBREW_VR_SQUARE_VIEW", o.square_view);
    visit("upscale", "RBREW_VR_UPSCALE", o.upscale);
    visit("antialias", "RBREW_VR_ANTIALIAS", o.antialias);
    visit("hud_layer", "RBREW_VR_HUD_LAYER", o.hud_layer);
    visit("anisotropy", "RBREW_VR_ANISOTROPY", o.anisotropy);
    visit("user_eye", "RBREW_VR_USER_EYE", o.user_eye);
    visit("eye_units", "RBREW_VR_EYE_UNITS", o.eye_units);
    visit("squid_eye", "RBREW_VR_SQUID_EYE", o.squid_ratio);
    visit("squid_clearance", "RBREW_VR_SQUID_CLEARANCE", o.squid_clearance);
    visit("lean", "RBREW_VR_LEAN", o.lean_radius);
    visit("eye_forward", "RBREW_VR_EYE_FORWARD", o.eye_forward);
    visit("aim_gain", "RBREW_VR_AIM_GAIN", o.aim_gain);
    visit("predict", "RBREW_VR_PREDICT", o.predict);
    visit("overscan", "RBREW_VR_OVERSCAN", o.overscan);
    visit("refresh", "RBREW_XR_REFRESH", o.refresh);
    visit("screen_width", "RBREW_XR_SCREEN_WIDTH", o.screen_width);
    visit("screen_distance", "RBREW_XR_SCREEN_DISTANCE", o.screen_distance);
}

namespace detail {
inline void parse(std::string_view text, bool& out) {
    out = !text.empty() && text[0] != '0';
}
inline void parse(std::string_view text, float& out) {
    out = float(std::atof(std::string(text).c_str()));
}
inline void parse(std::string_view text, int& out) {
    out = std::atoi(std::string(text).c_str());
}
inline WeaponClass weapon_named(std::string_view name) {
    for (int i = 0; i < int(std::size(kWeaponNames)); ++i)
        if (name == kWeaponNames[i]) return WeaponClass(i);
    return WeaponClass::Shooter;
}
} // namespace detail

// Keeps every option in its useful range.
inline void normalize(Options& o) {
    Settings& b = o.body;
    b.crouch_enter = std::clamp(b.crouch_enter, 0.05f, 1.0f);
    b.crouch_exit = std::min(b.crouch_exit, b.crouch_enter);
    b.jump_rise = std::clamp(b.jump_rise, 0.02f, 0.5f);
    b.jump_speed = std::clamp(b.jump_speed, 0.3f, 5.0f);
    b.snap_turn = std::clamp(b.snap_turn, 0.0f, 90.0f);
    b.smooth_turn = std::clamp(b.smooth_turn, 10.0f, 720.0f);
    b.stick_deadzone = std::clamp(b.stick_deadzone, 0.0f, 0.5f);
    b.aim_smooth = std::max(b.aim_smooth, 0.0f);
    b.aim_beta = std::max(b.aim_beta, 0.0f);
    o.fovy = std::clamp(o.fovy, 60.0f, 110.0f);
    o.user_eye = std::max(o.user_eye, 0.8f);
    o.squid_clearance = std::clamp(o.squid_clearance, 0.0f, 1.5f);
    o.aim_gain = std::clamp(o.aim_gain, 0.1f, 1.0f);
    o.predict = std::clamp(o.predict, 0.0f, 1.5f);
    o.overscan = std::clamp(o.overscan, 0.0f, 20.0f);
    o.refresh = std::clamp(o.refresh, 60, 120);
    o.anisotropy = o.anisotropy >= 16 ? 16 : o.anisotropy >= 8 ? 8 : o.anisotropy >= 4 ? 4 : o.anisotropy >= 2 ? 2 : 1;
    o.screen_width = std::clamp(o.screen_width, 0.5f, 10.0f);
    o.screen_distance = std::clamp(o.screen_distance, 0.5f, 10.0f);
}

// vr.ini: key=value lines.
inline std::string encode(Options o) {
    std::ostringstream out;
    out << "# Splatoon VR options (VR page of the settings menu)\n";
    each_option(o, [&](const char* key, const char*, auto& value) { out << key << '=' << value << '\n'; });
    out << "weapon=" << kWeaponNames[int(o.body.weapon)] << '\n'
        << "theater=" << o.theater << '\n'
        << "boost=" << o.boost << '\n';
    return out.str();
}

inline void decode(std::string_view text, Options& o) {
    while (!text.empty()) {
        const size_t end = std::min(text.find('\n'), text.size());
        const std::string_view line = text.substr(0, end);
        text.remove_prefix(std::min(end + 1, text.size()));
        const size_t eq = line.find('=');
        if (line.empty() || line[0] == '#' || eq == std::string_view::npos) continue;
        const std::string_view key = line.substr(0, eq), value = line.substr(eq + 1);
        each_option(o, [&](const char* name, const char*, auto& field) {
            if (key == name) detail::parse(value, field);
        });
        if (key == "weapon") o.body.weapon = detail::weapon_named(value);
        if (key == "theater") detail::parse(value, o.theater);
        if (key == "boost") detail::parse(value, o.boost);
    }
    normalize(o);
}

// The variables that are set win.
inline void apply_environment(Options& o) {
    each_option(o, [](const char*, const char* variable, auto& field) {
        const char* v = std::getenv(variable);
        if (v && *v) detail::parse(v, field);
    });
    if (const char* v = std::getenv("RBREW_VR_WEAPON")) o.body.weapon = detail::weapon_named(v);
    if (const char* v = std::getenv("RBREW_VR_VIEW")) o.theater = !std::strcmp(v, "theater");
    if (const char* v = std::getenv("RBREW_XR_PERF")) o.boost = std::strcmp(v, "sustained") != 0;
    normalize(o);
}

} // namespace rbrew_vr
