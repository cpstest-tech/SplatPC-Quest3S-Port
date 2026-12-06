// gx2_xr.h - OpenXR presentation for standalone headsets (Quest).
//
// First person (hooks/vr_first_person.h, the default): the game renders from
// the head, and its TV image is shown as a projection layer at the head pose
// it was rendered from, so the compositor reprojects it to the display rate.
// The HUD, taken out of that image (os/gx2/gx2_vr_hud.h), is a head-locked
// quad, so it follows the head at the display rate too.
// The GamePad image is a quad on the off-hand wrist (the map).
// Theater mode (RBREW_VR_VIEW=theater), and first-person frames the game did
// not render from the head (results, cutscenes): the TV image on a virtual
// screen, a quad layer the compositor draws. The Vulkan
// instance and device are created through XR_KHR_vulkan_enable2, and the
// Touch controllers feed the GamePad.
//
// Threads: the session's frame loop (wait, begin, input, layers, end) runs on
// its own thread at the display rate, so the game is never held by the
// headset's frame timing and the wrist layers follow the hands at the display
// rate. The render thread only copies each guest frame into the swapchains.
// Both hold gx2vk::queue_mutex() around anything that may use the queue.
//
// Built only on Android with OpenXR headers (RBREW_OPENXR). Requested with
// RBREW_XR=1, which the VR APK's activity sets; anything that fails falls
// back to the flat Android surface.
#pragma once
#include <volk.h>
#include <cstdint>

namespace rbrew_vr {
struct Frame;
}
namespace gx2vk {
struct Image;
}

namespace gx2xr {

// RBREW_XR=1 and OpenXR compiled in.
bool requested();
// Loads the OpenXR loader, creates the instance and finds the headset.
// False: run flat (everything below then reports inactive).
bool begin();
bool started();

// Vulkan creation through the runtime (requires begin()).
VkResult create_vulkan_instance(const VkInstanceCreateInfo& info, VkInstance* instance);
VkPhysicalDevice vulkan_physical_device(VkInstance instance);
VkResult create_vulkan_device(VkPhysicalDevice physical, const VkDeviceCreateInfo& info, VkDevice* device);
// After the device and queue exist.
bool create_session(VkInstance instance, VkPhysicalDevice physical, VkDevice device, uint32_t queue_family);

// A session exists: the game presents to the headset, not to a surface.
bool active();

// Render thread, once per presented guest frame: copies [0, width) x
// [0, height) of `source` (sRGB-encoded bytes in GENERAL
// layout) into the screen swapchain; the frame thread shows it from its
// next display frame on.
bool present(gx2vk::Image& source, uint32_t width, uint32_t height);
// Render thread, before present(): the GamePad image (same layout and byte
// rules as `source`) for the wrist map; a null image hides it.
void set_gamepad_image(VkImage image, VkFormat format, uint32_t width, uint32_t height);
// Render thread, before present(): the frame without its HUD, in the size and
// format of the next present()'s `source`; null when the frame has none. The
// HUD then goes on its own head-locked layer.
void set_scene_image(gx2vk::Image* scene);

// Render thread, before present(): the settings menu image (same byte rules), shown as a panel in front of the
// player while it is open; a null image hides it. While the menu is open the controllers drive it: hold the left
// menu button to open or close it (a tap is +), point with either hand, the trigger clicks, the stick scrolls.
void set_menu_image(VkImage image, VkFormat format, uint32_t width, uint32_t height);
struct MenuPointer {
    bool inside = false; // a controller points at the panel
    float u = 0, v = 0;  // 0..1 from the top left
    bool down = false;   // its trigger
    float wheel = 0;     // lines scrolled since the last call (up > 0)
};
// Render thread: the pointer on the menu panel.
MenuPointer menu_pointer();

// The GamePad screen as a panel in front of the player: both stick clicks open or close it, the same pointer
// touches it (the trigger is the touch). While the clicks are held as a combination neither reaches the game.
struct PadScreen {
    bool open = false, combo = false, touched = false;
    float u = 0, v = 0; // 0..1 from the top left
};
PadScreen pad_screen_state(); // any thread

struct Pad {
    bool a = false, b = false, x = false, y = false;
    bool zl = false, zr = false, l = false, r = false;
    bool plus = false, minus = false, stick_l = false, stick_r = false;
    float lx = 0, ly = 0, rx = 0, ry = 0; // y > 0 = up
};
// Touch controller state (any thread). False when no session is focused or the menu is open.
bool read_pad(Pad& pad);
// The frame thread's latest predicted poses and raw controller values. The head can remain tracked
// while the session or settings menu suppresses game controls.
bool read_frame(rbrew_vr::Frame& frame);
// A haptic pulse on a controller (0 left, 1 right), amplitude 0..1 (any thread).
void vibrate(int hand, float amplitude, float seconds);

// The calling thread's part in a frame, for the runtime's scheduling
// (XR_KHR_android_thread_settings): kept until a session exists.
enum class ThreadKind { ApplicationMain, ApplicationWorker, RendererMain, RendererWorker };
void register_thread(ThreadKind kind);

void shutdown();

} // namespace gx2xr
