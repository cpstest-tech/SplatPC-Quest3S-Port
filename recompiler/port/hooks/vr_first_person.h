// vr_first_person.h - first-person VR on Quest: the head is the game's view, the weapon hand aims the game.
//
// The game keeps its own third-person camera, which decides where the character aims and shoots. Every pad
// read turns that camera towards the weapon hand (through the mouse aim hooks); the camera hook then replaces
// the rendered view with the head, at the character's eye height. Looking and aiming are independent.
// The body logic (squid form, gestures, bombs, wrist map, haptics) is in vr_body.h.
//
// On with an OpenXR session unless RBREW_VR_VIEW=theater. Settings: docs/android-runtime.md.
#pragma once
#include "vr_options.h"
#include <cstdint>

namespace rbrew_vr {

bool enabled();

// The player's options (vr_options.h), any thread. set_options() applies them at once (the view mode at the next
// start); `save` also writes vr.ini. The generation changes with every set_options().
Options options();
void set_options(const Options& options, bool save);
uint32_t options_generation();

// Game thread, each pad read: the body on the latest tracking sample. False: no tracking this read.
bool pad_read(Intent& out);

// Camera hook (game thread), main camera only. `player` is the character's position, `focus` the point the
// game camera orbits, `game_pos`/`game_at` the game's own view this frame. Writes the head's view.
bool view(const float player[3], const float focus[3], const float game_pos[3], const float game_at[3], float pos[3],
          float at[3], float up[3]);

// Vertical field of view the game renders with in first person (degrees).
float fovy();
// Camera hook (game thread): the aspect to give the game's projection (the square view, or the game's own), and
// the aspect it holds this frame, shown with the next view.
float render_aspect(float game_aspect);
void note_render_aspect(float aspect);

// Render thread: the head pose (OpenXR LOCAL space) the last view was built from, for the projection layer,
// when it was read (Frame::sampled), and the projection aspect it was rendered with (0 = not known).
bool rendered_head(Pose& head, double& sampled, float& aspect);
// Render thread: the wrist map is shown (the frame thread places it on the off-hand grip, vr_body.h WristMap).
bool wrist_map_visible();
// Render thread: the ink tank level (0..1) once found; the frame thread places the gauge (vr_body.h gauge_pose).
inline constexpr float kGaugeWidth = 0.06f, kGaugeHeight = 0.008f;
bool ink_level(float& level);

// Game thread, after the local player's update (guest 0264FF04): learns the ink tank and the special gauge
// (vr_game_probe.h) and drives their haptics and the gauge.
void player_update(uint8_t* mem, uint32_t player);

// A game event for the haptics (vr_body.h GameEvent); any thread.
void notify(GameEvent event);

} // namespace rbrew_vr
