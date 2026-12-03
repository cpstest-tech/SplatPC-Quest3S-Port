// gx2_xr.h - OpenXR presentation for standalone headsets (Quest).
//
// First person (hooks/vr_first_person.h, the default): the game renders from
// the head, and its TV image is shown as a projection layer at the head pose
// it was rendered from, so the compositor reprojects it to the display rate.
// The GamePad image is a quad on the off-hand wrist (the map).
// Theater mode (RBREW_VR_VIEW=theater): the TV image on a virtual screen, a
// quad layer the compositor draws. The Vulkan
// instance and device are created through XR_KHR_vulkan_enable2, the session
// runs on the render thread (the only thread that submits), and the Touch
// controllers feed the GamePad.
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
// [0, height) of `source` (sRGB-encoded bytes in a UNORM image, GENERAL
// layout) onto the virtual screen and submits the frame.
bool present(VkImage source, VkFormat format, uint32_t width, uint32_t height);
// Render thread, before present(): the GamePad image (same layout and byte
// rules as `source`) for the wrist map; a null image hides it.
void set_gamepad_image(VkImage image, VkFormat format, uint32_t width, uint32_t height);

struct Pad {
    bool a = false, b = false, x = false, y = false;
    bool zl = false, zr = false, l = false, r = false;
    bool plus = false, minus = false, stick_l = false, stick_r = false;
    float lx = 0, ly = 0, rx = 0, ry = 0; // y > 0 = up
};
// Touch controller state (any thread). False when no session is focused.
bool read_pad(Pad& pad);
// Head and hand poses with velocities (LOCAL space) and the raw controller
// values of the last displayed frame (any thread). False when not focused.
bool read_frame(rbrew_vr::Frame& frame);
// A haptic pulse on a controller (0 left, 1 right), amplitude 0..1 (any thread).
void vibrate(int hand, float amplitude, float seconds);

void shutdown();

} // namespace gx2xr
