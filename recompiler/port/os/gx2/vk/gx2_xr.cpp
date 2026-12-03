#include "gx2_xr.h"

#if defined(__ANDROID__) && defined(RBREW_OPENXR)
#include "gx2_vk.h"
#include "../../../hooks/vr_first_person.h"
#include "../../../runtime/rbrew_diagnostics.h"
#include <SDL.h>
#include <SDL_system.h>
#include <dlfcn.h>
#include <jni.h>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <iterator>
#include <mutex>
#include <string>
#include <vector>

#define XR_NO_PROTOTYPES
#define XR_USE_PLATFORM_ANDROID
#define XR_USE_GRAPHICS_API_VULKAN
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>

namespace gx2xr {
namespace {

#define RBREW_XR_FUNCTIONS(X)                                                                                          \
    X(xrEnumerateInstanceExtensionProperties)                                                                          \
    X(xrCreateInstance)                                                                                                \
    X(xrDestroyInstance)                                                                                               \
    X(xrGetSystem)                                                                                                     \
    X(xrGetVulkanGraphicsRequirements2KHR)                                                                             \
    X(xrCreateVulkanInstanceKHR)                                                                                       \
    X(xrGetVulkanGraphicsDevice2KHR)                                                                                   \
    X(xrCreateVulkanDeviceKHR)                                                                                         \
    X(xrCreateSession)                                                                                                 \
    X(xrDestroySession)                                                                                                \
    X(xrBeginSession)                                                                                                  \
    X(xrEndSession)                                                                                                    \
    X(xrCreateReferenceSpace)                                                                                          \
    X(xrDestroySpace)                                                                                                  \
    X(xrPollEvent)                                                                                                     \
    X(xrWaitFrame)                                                                                                     \
    X(xrBeginFrame)                                                                                                    \
    X(xrEndFrame)                                                                                                      \
    X(xrEnumerateSwapchainFormats)                                                                                     \
    X(xrCreateSwapchain)                                                                                               \
    X(xrDestroySwapchain)                                                                                              \
    X(xrEnumerateSwapchainImages)                                                                                      \
    X(xrAcquireSwapchainImage)                                                                                         \
    X(xrWaitSwapchainImage)                                                                                            \
    X(xrReleaseSwapchainImage)                                                                                         \
    X(xrStringToPath)                                                                                                  \
    X(xrCreateActionSet)                                                                                               \
    X(xrCreateAction)                                                                                                  \
    X(xrSuggestInteractionProfileBindings)                                                                             \
    X(xrAttachSessionActionSets)                                                                                       \
    X(xrSyncActions)                                                                                                   \
    X(xrGetActionStateBoolean)                                                                                         \
    X(xrGetActionStateFloat)                                                                                           \
    X(xrGetActionStateVector2f)                                                                                        \
    X(xrCreateActionSpace)                                                                                             \
    X(xrLocateSpace)                                                                                                   \
    X(xrApplyHapticFeedback)

struct Api {
    void* library = nullptr;
    PFN_xrGetInstanceProcAddr xrGetInstanceProcAddr = nullptr;
    PFN_xrInitializeLoaderKHR xrInitializeLoaderKHR = nullptr;
#define RBREW_XR_DECLARE(name) PFN_##name name = nullptr;
    RBREW_XR_FUNCTIONS(RBREW_XR_DECLARE)
#undef RBREW_XR_DECLARE
    PFN_xrRequestDisplayRefreshRateFB xrRequestDisplayRefreshRateFB = nullptr;
    PFN_xrEnumerateDisplayRefreshRatesFB xrEnumerateDisplayRefreshRatesFB = nullptr;
} x;

XrInstance s_instance = XR_NULL_HANDLE;
XrSystemId s_system = XR_NULL_SYSTEM_ID;
XrSession s_session = XR_NULL_HANDLE;
XrSpace s_space = XR_NULL_HANDLE;
XrSessionState s_state = XR_SESSION_STATE_UNKNOWN;
bool s_running = false, s_refresh_ext = false;
jobject s_activity = nullptr;

struct Swapchain {
    XrSwapchain handle = XR_NULL_HANDLE;
    std::vector<XrSwapchainImageVulkan2KHR> images;
    VkFormat format = VK_FORMAT_UNDEFINED, source_format = VK_FORMAT_UNDEFINED;
    uint32_t width = 0, height = 0;
};
Swapchain s_screen, s_gamepad;
// Ink gauge: a dark back and a coloured fill, each a small solid swapchain cleared only when its colour changes.
Swapchain s_gauge_back, s_gauge_fill;
int s_gauge_back_color = -1, s_gauge_fill_color = -1;
struct SourceImage {
    VkImage image = VK_NULL_HANDLE;
    VkFormat format = VK_FORMAT_UNDEFINED;
    uint32_t width = 0, height = 0;
} s_gamepad_source;

XrActionSet s_actions = XR_NULL_HANDLE;
enum BoolAction { kA, kB, kX, kY, kMenu, kStickLClick, kStickRClick, kBoolCount };
enum FloatAction { kTriggerL, kTriggerR, kGripL, kGripR, kFloatCount };
enum StickAction { kStickL, kStickR, kStickCount };
XrAction s_bool[kBoolCount]{}, s_float[kFloatCount]{}, s_stick[kStickCount]{};
// Poses and haptics per hand (subaction paths /user/hand/left, /user/hand/right).
XrAction s_grip_pose = XR_NULL_HANDLE, s_aim_pose = XR_NULL_HANDLE, s_haptic = XR_NULL_HANDLE;
XrPath s_hand_path[2]{};
XrSpace s_view_space = XR_NULL_HANDLE, s_grip_space[2]{}, s_aim_space[2]{};
std::mutex s_pad_mutex;
Pad s_pad;
bool s_pad_valid = false;
rbrew_vr::Frame s_frame;
struct PendingPulse {
    int hand;
    float amplitude, seconds;
};
std::vector<PendingPulse> s_pulses; // under s_pad_mutex

bool ok(XrResult result, const char* what) {
    if (XR_SUCCEEDED(result)) return true;
    RBREW_LOG_ERROR("xr", "%s failed (%d)\n", what, int(result));
    return false;
}

float env_float(const char* name, float fallback) {
    const char* v = std::getenv(name);
    return v && *v ? float(std::atof(v)) : fallback;
}

bool load_loader() {
    x.library = dlopen("libopenxr_loader.so", RTLD_NOW | RTLD_LOCAL);
    if (!x.library) {
        RBREW_LOG_ERROR("xr", "libopenxr_loader.so not found: %s\n", dlerror());
        return false;
    }
    x.xrGetInstanceProcAddr = reinterpret_cast<PFN_xrGetInstanceProcAddr>(dlsym(x.library, "xrGetInstanceProcAddr"));
    if (!x.xrGetInstanceProcAddr) return false;
    x.xrGetInstanceProcAddr(XR_NULL_HANDLE, "xrInitializeLoaderKHR",
                            reinterpret_cast<PFN_xrVoidFunction*>(&x.xrInitializeLoaderKHR));
    x.xrGetInstanceProcAddr(XR_NULL_HANDLE, "xrEnumerateInstanceExtensionProperties",
                            reinterpret_cast<PFN_xrVoidFunction*>(&x.xrEnumerateInstanceExtensionProperties));
    x.xrGetInstanceProcAddr(XR_NULL_HANDLE, "xrCreateInstance",
                            reinterpret_cast<PFN_xrVoidFunction*>(&x.xrCreateInstance));
    return x.xrInitializeLoaderKHR && x.xrEnumerateInstanceExtensionProperties && x.xrCreateInstance;
}

void load_instance_functions() {
#define RBREW_XR_LOAD(name)                                                                                            \
    if (!x.name) x.xrGetInstanceProcAddr(s_instance, #name, reinterpret_cast<PFN_xrVoidFunction*>(&x.name));
    RBREW_XR_FUNCTIONS(RBREW_XR_LOAD)
#undef RBREW_XR_LOAD
    if (s_refresh_ext) {
        x.xrGetInstanceProcAddr(s_instance, "xrRequestDisplayRefreshRateFB",
                                reinterpret_cast<PFN_xrVoidFunction*>(&x.xrRequestDisplayRefreshRateFB));
        x.xrGetInstanceProcAddr(s_instance, "xrEnumerateDisplayRefreshRatesFB",
                                reinterpret_cast<PFN_xrVoidFunction*>(&x.xrEnumerateDisplayRefreshRatesFB));
    }
}

XrPath path(const char* text) {
    XrPath p = XR_NULL_PATH;
    x.xrStringToPath(s_instance, text, &p);
    return p;
}

XrAction make_action(XrActionType type, const char* name, const char* label, bool per_hand = false) {
    XrActionCreateInfo info{XR_TYPE_ACTION_CREATE_INFO};
    info.actionType = type;
    if (per_hand) {
        info.countSubactionPaths = 2;
        info.subactionPaths = s_hand_path;
    }
    std::strncpy(info.actionName, name, XR_MAX_ACTION_NAME_SIZE - 1);
    std::strncpy(info.localizedActionName, label, XR_MAX_LOCALIZED_ACTION_NAME_SIZE - 1);
    XrAction action = XR_NULL_HANDLE;
    ok(x.xrCreateAction(s_actions, &info, &action), "xrCreateAction");
    return action;
}

// Touch controllers as the GamePad: A/B/X/Y in place, triggers ZL/ZR,
// grips L/R, left menu +, stick clicks L3/R3.
bool create_actions() {
    XrActionSetCreateInfo set{XR_TYPE_ACTION_SET_CREATE_INFO};
    std::strcpy(set.actionSetName, "gamepad");
    std::strcpy(set.localizedActionSetName, "GamePad");
    if (!ok(x.xrCreateActionSet(s_instance, &set, &s_actions), "xrCreateActionSet")) return false;
    s_bool[kA] = make_action(XR_ACTION_TYPE_BOOLEAN_INPUT, "a", "A");
    s_bool[kB] = make_action(XR_ACTION_TYPE_BOOLEAN_INPUT, "b", "B");
    s_bool[kX] = make_action(XR_ACTION_TYPE_BOOLEAN_INPUT, "x", "X");
    s_bool[kY] = make_action(XR_ACTION_TYPE_BOOLEAN_INPUT, "y", "Y");
    s_bool[kMenu] = make_action(XR_ACTION_TYPE_BOOLEAN_INPUT, "plus", "Plus");
    s_bool[kStickLClick] = make_action(XR_ACTION_TYPE_BOOLEAN_INPUT, "stick_l_click", "Left stick click");
    s_bool[kStickRClick] = make_action(XR_ACTION_TYPE_BOOLEAN_INPUT, "stick_r_click", "Right stick click");
    s_float[kTriggerL] = make_action(XR_ACTION_TYPE_FLOAT_INPUT, "zl", "ZL");
    s_float[kTriggerR] = make_action(XR_ACTION_TYPE_FLOAT_INPUT, "zr", "ZR");
    s_float[kGripL] = make_action(XR_ACTION_TYPE_FLOAT_INPUT, "l", "L");
    s_float[kGripR] = make_action(XR_ACTION_TYPE_FLOAT_INPUT, "r", "R");
    s_stick[kStickL] = make_action(XR_ACTION_TYPE_VECTOR2F_INPUT, "stick_l", "Left stick");
    s_stick[kStickR] = make_action(XR_ACTION_TYPE_VECTOR2F_INPUT, "stick_r", "Right stick");
    s_hand_path[0] = path("/user/hand/left");
    s_hand_path[1] = path("/user/hand/right");
    s_grip_pose = make_action(XR_ACTION_TYPE_POSE_INPUT, "grip_pose", "Hand", true);
    s_aim_pose = make_action(XR_ACTION_TYPE_POSE_INPUT, "aim_pose", "Pointer", true);
    s_haptic = make_action(XR_ACTION_TYPE_VIBRATION_OUTPUT, "haptic", "Vibration", true);
    const XrActionSuggestedBinding bindings[] = {
        {s_bool[kA], path("/user/hand/right/input/a/click")},
        {s_bool[kB], path("/user/hand/right/input/b/click")},
        {s_bool[kX], path("/user/hand/left/input/x/click")},
        {s_bool[kY], path("/user/hand/left/input/y/click")},
        {s_bool[kMenu], path("/user/hand/left/input/menu/click")},
        {s_bool[kStickLClick], path("/user/hand/left/input/thumbstick/click")},
        {s_bool[kStickRClick], path("/user/hand/right/input/thumbstick/click")},
        {s_float[kTriggerL], path("/user/hand/left/input/trigger/value")},
        {s_float[kTriggerR], path("/user/hand/right/input/trigger/value")},
        {s_float[kGripL], path("/user/hand/left/input/squeeze/value")},
        {s_float[kGripR], path("/user/hand/right/input/squeeze/value")},
        {s_stick[kStickL], path("/user/hand/left/input/thumbstick")},
        {s_stick[kStickR], path("/user/hand/right/input/thumbstick")},
        {s_grip_pose, path("/user/hand/left/input/grip/pose")},
        {s_grip_pose, path("/user/hand/right/input/grip/pose")},
        {s_aim_pose, path("/user/hand/left/input/aim/pose")},
        {s_aim_pose, path("/user/hand/right/input/aim/pose")},
        {s_haptic, path("/user/hand/left/output/haptic")},
        {s_haptic, path("/user/hand/right/output/haptic")},
    };
    XrInteractionProfileSuggestedBinding suggested{XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
    suggested.interactionProfile = path("/interaction_profiles/oculus/touch_controller");
    suggested.suggestedBindings = bindings;
    suggested.countSuggestedBindings = uint32_t(std::size(bindings));
    return ok(x.xrSuggestInteractionProfileBindings(s_instance, &suggested), "xrSuggestInteractionProfileBindings");
}

rbrew_vr::Pose locate(XrSpace space, XrTime time) {
    rbrew_vr::Pose pose;
    if (!space) return pose;
    XrSpaceVelocity velocity{XR_TYPE_SPACE_VELOCITY};
    XrSpaceLocation location{XR_TYPE_SPACE_LOCATION};
    location.next = &velocity;
    if (!XR_SUCCEEDED(x.xrLocateSpace(space, s_space, time, &location))) return pose;
    constexpr XrSpaceLocationFlags kTracked =
        XR_SPACE_LOCATION_POSITION_VALID_BIT | XR_SPACE_LOCATION_ORIENTATION_VALID_BIT;
    pose.valid = (location.locationFlags & kTracked) == kTracked;
    const XrPosef& p = location.pose;
    pose.position = {p.position.x, p.position.y, p.position.z};
    pose.orientation = {p.orientation.x, p.orientation.y, p.orientation.z, p.orientation.w};
    pose.velocity_valid = (velocity.velocityFlags & XR_SPACE_VELOCITY_LINEAR_VALID_BIT) != 0;
    pose.linear_velocity = {velocity.linearVelocity.x, velocity.linearVelocity.y, velocity.linearVelocity.z};
    return pose;
}

XrPosef to_xr(const rbrew_vr::Pose& pose) {
    XrPosef p;
    p.position = {pose.position.x, pose.position.y, pose.position.z};
    p.orientation = {pose.orientation.x, pose.orientation.y, pose.orientation.z, pose.orientation.w};
    return p;
}

void apply_pulses() {
    std::vector<PendingPulse> pulses;
    {
        std::lock_guard lock(s_pad_mutex);
        pulses.swap(s_pulses);
    }
    if (!s_haptic || s_state != XR_SESSION_STATE_FOCUSED) return;
    for (const PendingPulse& pulse : pulses) {
        XrHapticActionInfo info{XR_TYPE_HAPTIC_ACTION_INFO};
        info.action = s_haptic;
        info.subactionPath = s_hand_path[pulse.hand & 1];
        XrHapticVibration vibration{XR_TYPE_HAPTIC_VIBRATION};
        vibration.amplitude = std::clamp(pulse.amplitude, 0.0f, 1.0f);
        vibration.duration = XrDuration(double(pulse.seconds) * 1e9);
        vibration.frequency = XR_FREQUENCY_UNSPECIFIED;
        x.xrApplyHapticFeedback(s_session, &info, reinterpret_cast<const XrHapticBaseHeader*>(&vibration));
    }
}

void update_pad(XrTime time) {
    const bool focused = s_state == XR_SESSION_STATE_FOCUSED;
    Pad pad;
    rbrew_vr::Frame frame;
    if (focused && s_actions) {
        XrActiveActionSet active{s_actions, XR_NULL_PATH};
        XrActionsSyncInfo sync{XR_TYPE_ACTIONS_SYNC_INFO};
        sync.countActiveActionSets = 1;
        sync.activeActionSets = &active;
        x.xrSyncActions(s_session, &sync);
        auto boolean = [](XrAction action) {
            XrActionStateGetInfo info{XR_TYPE_ACTION_STATE_GET_INFO};
            info.action = action;
            XrActionStateBoolean state{XR_TYPE_ACTION_STATE_BOOLEAN};
            return XR_SUCCEEDED(x.xrGetActionStateBoolean(s_session, &info, &state)) && state.isActive &&
                   state.currentState;
        };
        auto value = [](XrAction action) {
            XrActionStateGetInfo info{XR_TYPE_ACTION_STATE_GET_INFO};
            info.action = action;
            XrActionStateFloat state{XR_TYPE_ACTION_STATE_FLOAT};
            return XR_SUCCEEDED(x.xrGetActionStateFloat(s_session, &info, &state)) && state.isActive
                       ? state.currentState
                       : 0.0f;
        };
        auto stick = [](XrAction action) {
            XrActionStateGetInfo info{XR_TYPE_ACTION_STATE_GET_INFO};
            info.action = action;
            XrActionStateVector2f state{XR_TYPE_ACTION_STATE_VECTOR2F};
            return XR_SUCCEEDED(x.xrGetActionStateVector2f(s_session, &info, &state)) && state.isActive
                       ? state.currentState
                       : XrVector2f{0, 0};
        };
        pad.a = boolean(s_bool[kA]);
        pad.b = boolean(s_bool[kB]);
        pad.x = boolean(s_bool[kX]);
        pad.y = boolean(s_bool[kY]);
        pad.plus = boolean(s_bool[kMenu]);
        pad.stick_l = boolean(s_bool[kStickLClick]);
        pad.stick_r = boolean(s_bool[kStickRClick]);
        pad.zl = value(s_float[kTriggerL]) > 0.5f;
        pad.zr = value(s_float[kTriggerR]) > 0.5f;
        pad.l = value(s_float[kGripL]) > 0.5f;
        pad.r = value(s_float[kGripR]) > 0.5f;
        const XrVector2f left = stick(s_stick[kStickL]), right = stick(s_stick[kStickR]);
        pad.lx = left.x;
        pad.ly = left.y;
        pad.rx = right.x;
        pad.ry = right.y;

        frame.time = double(time) * 1e-9;
        frame.head = locate(s_view_space, time);
        for (int hand = 0; hand < 2; ++hand) {
            frame.grip[hand] = locate(s_grip_space[hand], time);
            frame.aim[hand] = locate(s_aim_space[hand], time);
        }
        frame.trigger[0] = value(s_float[kTriggerL]);
        frame.trigger[1] = value(s_float[kTriggerR]);
        frame.squeeze[0] = value(s_float[kGripL]);
        frame.squeeze[1] = value(s_float[kGripR]);
        frame.stick_x[0] = left.x;
        frame.stick_y[0] = left.y;
        frame.stick_x[1] = right.x;
        frame.stick_y[1] = right.y;
        frame.a = pad.a;
        frame.b = pad.b;
        frame.x = pad.x;
        frame.y = pad.y;
        frame.menu = pad.plus;
        frame.stick_click[0] = pad.stick_l;
        frame.stick_click[1] = pad.stick_r;
    }
    {
        std::lock_guard lock(s_pad_mutex);
        s_pad = pad;
        s_frame = frame;
        s_pad_valid = focused;
    }
    apply_pulses();
}

void request_refresh_rate() {
    if (!x.xrRequestDisplayRefreshRateFB || !x.xrEnumerateDisplayRefreshRatesFB) return;
    // 120 Hz shows a 60 FPS game at an even 2:1; RBREW_XR_REFRESH overrides.
    const float wanted = env_float("RBREW_XR_REFRESH", 120.0f);
    uint32_t count = 0;
    x.xrEnumerateDisplayRefreshRatesFB(s_session, 0, &count, nullptr);
    std::vector<float> rates(count);
    x.xrEnumerateDisplayRefreshRatesFB(s_session, count, &count, rates.data());
    float best = 0;
    for (float rate : rates)
        if (rate <= wanted + 0.5f && rate > best) best = rate;
    if (best > 0 && ok(x.xrRequestDisplayRefreshRateFB(s_session, best), "xrRequestDisplayRefreshRateFB"))
        RBREW_LOG_INFO("xr", "display refresh %.0f Hz\n", best);
}

void poll_events() {
    XrEventDataBuffer event{XR_TYPE_EVENT_DATA_BUFFER};
    while (x.xrPollEvent(s_instance, &event) == XR_SUCCESS) {
        if (event.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) {
            const auto& changed = reinterpret_cast<const XrEventDataSessionStateChanged&>(event);
            s_state = changed.state;
            if (s_state == XR_SESSION_STATE_READY && !s_running) {
                XrSessionBeginInfo begin{XR_TYPE_SESSION_BEGIN_INFO};
                begin.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
                s_running = ok(x.xrBeginSession(s_session, &begin), "xrBeginSession");
                if (s_running) request_refresh_rate();
            } else if (s_state == XR_SESSION_STATE_STOPPING && s_running) {
                x.xrEndSession(s_session);
                s_running = false;
            }
        }
        event = {XR_TYPE_EVENT_DATA_BUFFER};
    }
}

VkFormat srgb_of(VkFormat f) {
    switch (f) {
    case VK_FORMAT_R8G8B8A8_UNORM: return VK_FORMAT_R8G8B8A8_SRGB;
    case VK_FORMAT_B8G8R8A8_UNORM: return VK_FORMAT_B8G8R8A8_SRGB;
    default: return f;
    }
}

void destroy_swapchain(Swapchain& chain) {
    if (chain.handle) x.xrDestroySwapchain(chain.handle);
    chain = {};
}

// The screen swapchain matches the guest image: the copy is then a raw byte
// copy into the sRGB view of the same bytes, which the compositor decodes.
bool ensure_swapchain(Swapchain& chain, VkFormat source, uint32_t width, uint32_t height) {
    if (chain.handle && chain.source_format == source && chain.width == width && chain.height == height) return true;
    destroy_swapchain(chain);
    uint32_t count = 0;
    x.xrEnumerateSwapchainFormats(s_session, 0, &count, nullptr);
    std::vector<int64_t> formats(count);
    x.xrEnumerateSwapchainFormats(s_session, count, &count, formats.data());
    const VkFormat wanted = srgb_of(source);
    if (std::find(formats.begin(), formats.end(), int64_t(wanted)) == formats.end()) {
        RBREW_LOG_ERROR("xr", "no swapchain format for guest image format %d\n", int(source));
        return false;
    }
    XrSwapchainCreateInfo info{XR_TYPE_SWAPCHAIN_CREATE_INFO};
    info.usageFlags = XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT | XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT;
    info.format = int64_t(wanted);
    info.sampleCount = 1;
    info.width = width;
    info.height = height;
    info.faceCount = 1;
    info.arraySize = 1;
    info.mipCount = 1;
    if (!ok(x.xrCreateSwapchain(s_session, &info, &chain.handle), "xrCreateSwapchain")) return false;
    x.xrEnumerateSwapchainImages(chain.handle, 0, &count, nullptr);
    chain.images.assign(count, {XR_TYPE_SWAPCHAIN_IMAGE_VULKAN2_KHR});
    x.xrEnumerateSwapchainImages(chain.handle, count, &count,
                                 reinterpret_cast<XrSwapchainImageBaseHeader*>(chain.images.data()));
    chain.format = wanted;
    chain.source_format = source;
    chain.width = width;
    chain.height = height;
    return true;
}

void image_barrier(VkCommandBuffer cb, VkImage image, VkImageLayout from, VkImageLayout to,
                   VkPipelineStageFlags2 src_stage, VkAccessFlags2 src_access, VkPipelineStageFlags2 dst_stage,
                   VkAccessFlags2 dst_access) {
    VkImageMemoryBarrier2 barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2};
    barrier.srcStageMask = src_stage;
    barrier.srcAccessMask = src_access;
    barrier.dstStageMask = dst_stage;
    barrier.dstAccessMask = dst_access;
    barrier.oldLayout = from;
    barrier.newLayout = to;
    barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    VkDependencyInfo dependency{VK_STRUCTURE_TYPE_DEPENDENCY_INFO};
    dependency.imageMemoryBarrierCount = 1;
    dependency.pImageMemoryBarriers = &barrier;
    vkCmdPipelineBarrier2(cb, &dependency);
}

bool copy_to_swapchain(Swapchain& chain, VkImage source) {
    uint32_t index = 0;
    XrSwapchainImageAcquireInfo acquire{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
    if (!ok(x.xrAcquireSwapchainImage(chain.handle, &acquire, &index), "xrAcquireSwapchainImage")) return false;
    XrSwapchainImageWaitInfo wait{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
    wait.timeout = XR_INFINITE_DURATION;
    const bool waited = ok(x.xrWaitSwapchainImage(chain.handle, &wait), "xrWaitSwapchainImage");
    if (waited) {
        gx2vk::barrier_if_dirty(); // guest writes to the source, pending clears
        VkCommandBuffer cb = gx2vk::cmd();
        const VkImage target = chain.images[index].image;
        image_barrier(cb, target, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                      VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, 0, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
                      VK_ACCESS_2_TRANSFER_WRITE_BIT);
        VkImageCopy region{};
        region.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.extent = {chain.width, chain.height, 1};
        vkCmdCopyImage(cb, source, VK_IMAGE_LAYOUT_GENERAL, target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
        image_barrier(cb, target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                      VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                      VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                      VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
        // The runtime reads the image after release, in queue order.
        gx2vk::submit(false);
    }
    XrSwapchainImageReleaseInfo release{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
    ok(x.xrReleaseSwapchainImage(chain.handle, &release), "xrReleaseSwapchainImage");
    return waited;
}

// Clears the next image of `chain` to one colour (linear RGB; the sRGB image encodes it).
bool fill_swapchain(Swapchain& chain, float r, float g, float b) {
    uint32_t index = 0;
    XrSwapchainImageAcquireInfo acquire{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
    if (!ok(x.xrAcquireSwapchainImage(chain.handle, &acquire, &index), "xrAcquireSwapchainImage")) return false;
    XrSwapchainImageWaitInfo wait{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
    wait.timeout = XR_INFINITE_DURATION;
    const bool waited = ok(x.xrWaitSwapchainImage(chain.handle, &wait), "xrWaitSwapchainImage");
    if (waited) {
        VkCommandBuffer cb = gx2vk::cmd();
        const VkImage target = chain.images[index].image;
        image_barrier(cb, target, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                      VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, 0, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
                      VK_ACCESS_2_TRANSFER_WRITE_BIT);
        const VkClearColorValue color{{r, g, b, 1.0f}};
        const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCmdClearColorImage(cb, target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &color, 1, &range);
        image_barrier(cb, target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                      VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                      VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                      VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
        gx2vk::submit(false);
    }
    XrSwapchainImageReleaseInfo release{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
    ok(x.xrReleaseSwapchainImage(chain.handle, &release), "xrReleaseSwapchainImage");
    return waited;
}

// The gauge's colour band: white above 30 %, amber above 10 %, red below.
int gauge_color(float level) {
    return level > 0.3f ? 0 : level > 0.1f ? 1 : 2;
}

// Adds the two gauge quads (back, then fill from the left edge) to `layers`.
void add_gauge(XrCompositionLayerQuad (&quads)[2], const XrCompositionLayerBaseHeader** layers, uint32_t& count) {
    rbrew_vr::Pose pose;
    float level = 0;
    if (!rbrew_vr::ink_gauge(pose, level)) return;
    constexpr VkFormat kFormat = VK_FORMAT_R8G8B8A8_UNORM; // shown through its sRGB format
    if (!ensure_swapchain(s_gauge_back, kFormat, 4, 4) || !ensure_swapchain(s_gauge_fill, kFormat, 4, 4)) return;
    if (s_gauge_back_color != 0 && fill_swapchain(s_gauge_back, 0.02f, 0.02f, 0.03f)) s_gauge_back_color = 0;
    const int band = gauge_color(level);
    static const float kColors[3][3] = {{0.9f, 0.9f, 0.9f}, {1.0f, 0.55f, 0.05f}, {1.0f, 0.05f, 0.05f}};
    if (band != s_gauge_fill_color &&
        fill_swapchain(s_gauge_fill, kColors[band][0], kColors[band][1], kColors[band][2]))
        s_gauge_fill_color = band;
    if (s_gauge_back_color < 0 || s_gauge_fill_color < 0) return;
    const rbrew_vr::Vec3 right = rbrew_vr::rotate(pose.orientation, {1, 0, 0});
    const rbrew_vr::Vec3 out = rbrew_vr::rotate(pose.orientation, {0, 0, 1});
    for (int i = 0; i < 2; ++i) {
        XrCompositionLayerQuad& quad = quads[i];
        quad = {XR_TYPE_COMPOSITION_LAYER_QUAD};
        quad.space = s_space;
        quad.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
        quad.subImage.swapchain = (i ? s_gauge_fill : s_gauge_back).handle;
        quad.subImage.imageRect = {{0, 0}, {4, 4}};
        rbrew_vr::Pose at = pose;
        float width = rbrew_vr::kGaugeWidth;
        if (i) {
            width = std::max(rbrew_vr::kGaugeWidth * level, 0.001f);
            at.position = pose.position + right * (-(rbrew_vr::kGaugeWidth - width) * 0.5f) + out * 0.001f;
        }
        quad.pose = to_xr(at);
        quad.size = {width, rbrew_vr::kGaugeHeight};
        layers[count++] = reinterpret_cast<const XrCompositionLayerBaseHeader*>(&quad);
    }
}

} // namespace

bool requested() {
    const char* v = std::getenv("RBREW_XR");
    return v && v[0] == '1';
}

bool begin() {
    if (s_instance) return true;
    if (!requested() || !load_loader()) return false;
    JNIEnv* env = static_cast<JNIEnv*>(SDL_AndroidGetJNIEnv());
    jobject activity = static_cast<jobject>(SDL_AndroidGetActivity());
    if (!env || !activity) return false;
    JavaVM* vm = nullptr;
    env->GetJavaVM(&vm);
    s_activity = env->NewGlobalRef(activity);
    env->DeleteLocalRef(activity);

    XrLoaderInitInfoAndroidKHR loader{XR_TYPE_LOADER_INIT_INFO_ANDROID_KHR};
    loader.applicationVM = vm;
    loader.applicationContext = s_activity;
    if (!ok(x.xrInitializeLoaderKHR(reinterpret_cast<XrLoaderInitInfoBaseHeaderKHR*>(&loader)),
            "xrInitializeLoaderKHR"))
        return false;

    uint32_t count = 0;
    x.xrEnumerateInstanceExtensionProperties(nullptr, 0, &count, nullptr);
    std::vector<XrExtensionProperties> available(count, {XR_TYPE_EXTENSION_PROPERTIES});
    x.xrEnumerateInstanceExtensionProperties(nullptr, count, &count, available.data());
    auto has = [&](const char* name) {
        for (const auto& e : available)
            if (!std::strcmp(e.extensionName, name)) return true;
        return false;
    };
    if (!has(XR_KHR_VULKAN_ENABLE2_EXTENSION_NAME)) {
        RBREW_LOG_ERROR("xr", "runtime lacks %s\n", XR_KHR_VULKAN_ENABLE2_EXTENSION_NAME);
        return false;
    }
    std::vector<const char*> extensions{XR_KHR_VULKAN_ENABLE2_EXTENSION_NAME,
                                        XR_KHR_ANDROID_CREATE_INSTANCE_EXTENSION_NAME};
    s_refresh_ext = has(XR_FB_DISPLAY_REFRESH_RATE_EXTENSION_NAME);
    if (s_refresh_ext) extensions.push_back(XR_FB_DISPLAY_REFRESH_RATE_EXTENSION_NAME);

    XrInstanceCreateInfoAndroidKHR android{XR_TYPE_INSTANCE_CREATE_INFO_ANDROID_KHR};
    android.applicationVM = vm;
    android.applicationActivity = s_activity;
    XrInstanceCreateInfo info{XR_TYPE_INSTANCE_CREATE_INFO};
    info.next = &android;
    std::strcpy(info.applicationInfo.applicationName, "Splatoon");
    std::strcpy(info.applicationInfo.engineName, "RebrewU GX2");
    info.applicationInfo.apiVersion = XR_MAKE_VERSION(1, 0, 0);
    info.enabledExtensionCount = uint32_t(extensions.size());
    info.enabledExtensionNames = extensions.data();
    if (!ok(x.xrCreateInstance(&info, &s_instance), "xrCreateInstance")) return false;
    load_instance_functions();

    XrSystemGetInfo system{XR_TYPE_SYSTEM_GET_INFO};
    system.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
    if (!ok(x.xrGetSystem(s_instance, &system, &s_system), "xrGetSystem")) {
        shutdown();
        return false;
    }
    XrGraphicsRequirementsVulkan2KHR requirements{XR_TYPE_GRAPHICS_REQUIREMENTS_VULKAN2_KHR};
    if (!ok(x.xrGetVulkanGraphicsRequirements2KHR(s_instance, s_system, &requirements),
            "xrGetVulkanGraphicsRequirements2KHR")) {
        shutdown();
        return false;
    }
    create_actions();
    RBREW_LOG_INFO("xr", "OpenXR instance ready\n");
    return true;
}

bool started() {
    return s_instance != XR_NULL_HANDLE;
}

VkResult create_vulkan_instance(const VkInstanceCreateInfo& info, VkInstance* instance) {
    XrVulkanInstanceCreateInfoKHR create{XR_TYPE_VULKAN_INSTANCE_CREATE_INFO_KHR};
    create.systemId = s_system;
    create.pfnGetInstanceProcAddr = vkGetInstanceProcAddr;
    create.vulkanCreateInfo = &info;
    VkResult result = VK_ERROR_INITIALIZATION_FAILED;
    if (!ok(x.xrCreateVulkanInstanceKHR(s_instance, &create, instance, &result), "xrCreateVulkanInstanceKHR"))
        return VK_ERROR_INITIALIZATION_FAILED;
    return result;
}

VkPhysicalDevice vulkan_physical_device(VkInstance instance) {
    XrVulkanGraphicsDeviceGetInfoKHR get{XR_TYPE_VULKAN_GRAPHICS_DEVICE_GET_INFO_KHR};
    get.systemId = s_system;
    get.vulkanInstance = instance;
    VkPhysicalDevice physical = VK_NULL_HANDLE;
    ok(x.xrGetVulkanGraphicsDevice2KHR(s_instance, &get, &physical), "xrGetVulkanGraphicsDevice2KHR");
    return physical;
}

VkResult create_vulkan_device(VkPhysicalDevice physical, const VkDeviceCreateInfo& info, VkDevice* device) {
    XrVulkanDeviceCreateInfoKHR create{XR_TYPE_VULKAN_DEVICE_CREATE_INFO_KHR};
    create.systemId = s_system;
    create.pfnGetInstanceProcAddr = vkGetInstanceProcAddr;
    create.vulkanPhysicalDevice = physical;
    create.vulkanCreateInfo = &info;
    VkResult result = VK_ERROR_INITIALIZATION_FAILED;
    if (!ok(x.xrCreateVulkanDeviceKHR(s_instance, &create, device, &result), "xrCreateVulkanDeviceKHR"))
        return VK_ERROR_INITIALIZATION_FAILED;
    return result;
}

bool create_session(VkInstance instance, VkPhysicalDevice physical, VkDevice device, uint32_t queue_family) {
    if (!s_instance) return false;
    XrGraphicsBindingVulkan2KHR binding{XR_TYPE_GRAPHICS_BINDING_VULKAN2_KHR};
    binding.instance = instance;
    binding.physicalDevice = physical;
    binding.device = device;
    binding.queueFamilyIndex = queue_family;
    binding.queueIndex = 0;
    XrSessionCreateInfo info{XR_TYPE_SESSION_CREATE_INFO};
    info.next = &binding;
    info.systemId = s_system;
    if (!ok(x.xrCreateSession(s_instance, &info, &s_session), "xrCreateSession")) return false;
    XrReferenceSpaceCreateInfo space{XR_TYPE_REFERENCE_SPACE_CREATE_INFO};
    space.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
    space.poseInReferenceSpace.orientation.w = 1.0f;
    if (!ok(x.xrCreateReferenceSpace(s_session, &space, &s_space), "xrCreateReferenceSpace")) return false;
    if (s_actions) {
        XrSessionActionSetsAttachInfo attach{XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO};
        attach.countActionSets = 1;
        attach.actionSets = &s_actions;
        ok(x.xrAttachSessionActionSets(s_session, &attach), "xrAttachSessionActionSets");
        for (int hand = 0; hand < 2; ++hand) {
            XrActionSpaceCreateInfo action_space{XR_TYPE_ACTION_SPACE_CREATE_INFO};
            action_space.subactionPath = s_hand_path[hand];
            action_space.poseInActionSpace.orientation.w = 1.0f;
            action_space.action = s_grip_pose;
            ok(x.xrCreateActionSpace(s_session, &action_space, &s_grip_space[hand]), "xrCreateActionSpace");
            action_space.action = s_aim_pose;
            ok(x.xrCreateActionSpace(s_session, &action_space, &s_aim_space[hand]), "xrCreateActionSpace");
        }
    }
    space.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_VIEW;
    ok(x.xrCreateReferenceSpace(s_session, &space, &s_view_space), "xrCreateReferenceSpace(VIEW)");
    RBREW_LOG_INFO("xr", "OpenXR session created (%s)\n", rbrew_vr::enabled() ? "first person" : "theater mode");
    return true;
}

bool active() {
    return s_session != XR_NULL_HANDLE;
}

bool present(VkImage source, VkFormat format, uint32_t width, uint32_t height) {
    if (!s_session) return false;
    poll_events();
    if (!s_running) return true; // not visible: nothing to show, nothing to pace
    XrFrameWaitInfo wait_info{XR_TYPE_FRAME_WAIT_INFO};
    XrFrameState frame{XR_TYPE_FRAME_STATE};
    if (!ok(x.xrWaitFrame(s_session, &wait_info, &frame), "xrWaitFrame")) return false;
    XrFrameBeginInfo begin_info{XR_TYPE_FRAME_BEGIN_INFO};
    if (!ok(x.xrBeginFrame(s_session, &begin_info), "xrBeginFrame")) return false;
    update_pad(frame.predictedDisplayTime);

    XrCompositionLayerQuad quad{XR_TYPE_COMPOSITION_LAYER_QUAD};
    XrCompositionLayerProjection projection{XR_TYPE_COMPOSITION_LAYER_PROJECTION};
    XrCompositionLayerProjectionView views[2]{};
    XrCompositionLayerQuad wrist{XR_TYPE_COMPOSITION_LAYER_QUAD};
    XrCompositionLayerQuad gauge[2]{};
    const XrCompositionLayerBaseHeader* layers[4] = {};
    uint32_t layer_count = 0;
    rbrew_vr::Pose head;
    const bool first_person = rbrew_vr::enabled() && rbrew_vr::rendered_head(head);
    if (frame.shouldRender && source && width && height && ensure_swapchain(s_screen, format, width, height) &&
        copy_to_swapchain(s_screen, source)) {
        if (first_person) {
            // The game rendered this image from `head` with a symmetric frustum: both eyes see it at that
            // pose (no stereo depth yet), and the compositor reprojects it to the display rate.
            const float half_y = 0.5f * rbrew_vr::fovy() * 3.14159265f / 180.0f;
            const float half_x = std::atan(std::tan(half_y) * float(width) / float(height));
            for (XrCompositionLayerProjectionView& view : views) {
                view = {XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW};
                view.pose = to_xr(head);
                view.fov = {-half_x, half_x, half_y, -half_y};
                view.subImage.swapchain = s_screen.handle;
                view.subImage.imageRect = {{0, 0}, {int32_t(width), int32_t(height)}};
            }
            projection.space = s_space;
            projection.viewCount = 2;
            projection.views = views;
            layers[layer_count++] = reinterpret_cast<const XrCompositionLayerBaseHeader*>(&projection);
        } else {
            // A 16:9 screen in front of the starting head position, at eye height.
            // RBREW_XR_SCREEN_WIDTH / _DISTANCE (metres) size it.
            const float screen_width = env_float("RBREW_XR_SCREEN_WIDTH", 2.4f);
            const float distance = env_float("RBREW_XR_SCREEN_DISTANCE", 2.2f);
            quad.space = s_space;
            quad.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
            quad.subImage.swapchain = s_screen.handle;
            quad.subImage.imageRect = {{0, 0}, {int32_t(width), int32_t(height)}};
            quad.pose.orientation.w = 1.0f;
            quad.pose.position = {0.0f, 0.0f, -distance};
            quad.size = {screen_width, screen_width * float(height) / float(width)};
            layers[layer_count++] = reinterpret_cast<const XrCompositionLayerBaseHeader*>(&quad);
        }
    }
    // The GamePad screen on the wrist, while the player looks at it.
    rbrew_vr::Pose map;
    const SourceImage pad = s_gamepad_source;
    if (frame.shouldRender && first_person && layer_count && pad.image && rbrew_vr::wrist_map(map) &&
        ensure_swapchain(s_gamepad, pad.format, pad.width, pad.height) && copy_to_swapchain(s_gamepad, pad.image)) {
        wrist.space = s_space;
        wrist.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
        wrist.subImage.swapchain = s_gamepad.handle;
        wrist.subImage.imageRect = {{0, 0}, {int32_t(pad.width), int32_t(pad.height)}};
        wrist.pose = to_xr(map);
        wrist.size = {rbrew_vr::WristMap::kWidth, rbrew_vr::WristMap::kHeight};
        layers[layer_count++] = reinterpret_cast<const XrCompositionLayerBaseHeader*>(&wrist);
    }
    if (frame.shouldRender && first_person && layer_count) add_gauge(gauge, layers, layer_count);
    XrFrameEndInfo end{XR_TYPE_FRAME_END_INFO};
    end.displayTime = frame.predictedDisplayTime;
    end.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
    end.layerCount = layer_count;
    end.layers = layers;
    return ok(x.xrEndFrame(s_session, &end), "xrEndFrame");
}

void set_gamepad_image(VkImage image, VkFormat format, uint32_t width, uint32_t height) {
    s_gamepad_source = {image, format, width, height};
}

bool read_frame(rbrew_vr::Frame& frame) {
    std::lock_guard lock(s_pad_mutex);
    if (!s_pad_valid) return false;
    frame = s_frame;
    return true;
}

void vibrate(int hand, float amplitude, float seconds) {
    std::lock_guard lock(s_pad_mutex);
    if (s_session && s_pulses.size() < 16) s_pulses.push_back({hand, amplitude, seconds});
}

bool read_pad(Pad& pad) {
    std::lock_guard lock(s_pad_mutex);
    if (!s_pad_valid) return false;
    pad = s_pad;
    return true;
}

void shutdown() {
    destroy_swapchain(s_screen);
    destroy_swapchain(s_gamepad);
    destroy_swapchain(s_gauge_back);
    destroy_swapchain(s_gauge_fill);
    s_gauge_back_color = s_gauge_fill_color = -1;
    for (XrSpace* space : {&s_view_space, &s_grip_space[0], &s_grip_space[1], &s_aim_space[0], &s_aim_space[1]}) {
        if (*space) x.xrDestroySpace(*space);
        *space = XR_NULL_HANDLE;
    }
    if (s_space) x.xrDestroySpace(s_space);
    s_space = XR_NULL_HANDLE;
    if (s_session) {
        if (s_running) x.xrEndSession(s_session);
        x.xrDestroySession(s_session);
    }
    s_session = XR_NULL_HANDLE;
    s_running = false;
    if (s_instance) x.xrDestroyInstance(s_instance);
    s_instance = XR_NULL_HANDLE;
    s_actions = XR_NULL_HANDLE;
}

} // namespace gx2xr

#else // no OpenXR on this platform/build

namespace gx2xr {
bool requested() {
    return false;
}
bool begin() {
    return false;
}
bool started() {
    return false;
}
VkResult create_vulkan_instance(const VkInstanceCreateInfo&, VkInstance*) {
    return VK_ERROR_INITIALIZATION_FAILED;
}
VkPhysicalDevice vulkan_physical_device(VkInstance) {
    return VK_NULL_HANDLE;
}
VkResult create_vulkan_device(VkPhysicalDevice, const VkDeviceCreateInfo&, VkDevice*) {
    return VK_ERROR_INITIALIZATION_FAILED;
}
bool create_session(VkInstance, VkPhysicalDevice, VkDevice, uint32_t) {
    return false;
}
bool active() {
    return false;
}
bool present(VkImage, VkFormat, uint32_t, uint32_t) {
    return false;
}
void set_gamepad_image(VkImage, VkFormat, uint32_t, uint32_t) {}
bool read_pad(Pad&) {
    return false;
}
bool read_frame(rbrew_vr::Frame&) {
    return false;
}
void vibrate(int, float, float) {}
void shutdown() {}
} // namespace gx2xr
#endif
