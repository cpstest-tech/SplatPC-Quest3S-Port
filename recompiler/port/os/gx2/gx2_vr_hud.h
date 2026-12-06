// gx2_vr_hud.h - first-person VR: the frame as it was before its HUD, so the headset can show the HUD on a
// head-locked layer of its own (gx2_xr.h) while the scene stays where it was rendered from.
#pragma once

namespace gx2vk {
struct Image;
}

namespace gx2vrhud {

// Render thread, before each guest draw: the frame's first HUD draw (gx2_weather.h vr_hud_active) first copies the
// TV image, the scene without the HUD.
void before_draw();

// Render thread, when the game copies the TV image `tv` for scan-out as `shown`: this frame's scene without the
// HUD in the same format as `shown`, or null when there is none.
gx2vk::Image* scene_for(gx2vk::Image& tv, gx2vk::Image& shown);

} // namespace gx2vrhud
