#include "gx2_xr.h"

#if defined(RBREW_OPENXR)
#include "gx2_vk.h"
#include "gx2_vk_upscale.h"
#include "gx2_imgui_overlay.h"
#include "../../../hooks/vr_first_person.h"
#include "../../../hooks/vr_latency.h"
#include "../../../hooks/vr_presentation.h"
#include "../../../runtime/host_thread_role.h"
#include "../../../runtime/rbrew_diagnostics.h"
#include <SDL.h>
#if defined(__ANDROID__)
#include <SDL_system.h>
#include <android/log.h>
#include <sys/system_properties.h>
#include <dlfcn.h>
#include <jni.h>
#include <pthread.h>
#include <unistd.h>
#elif defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#include <pthread.h>
#include <unistd.h>
#endif
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <iterator>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#define XR_NO_PROTOTYPES
#if defined(__ANDROID__)
#define XR_USE_PLATFORM_ANDROID
#endif
#define XR_USE_GRAPHICS_API_VULKAN
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>

#if defined(_WIN32) && defined(RBREW_OPENXR_STATIC_LOADER)
extern "C" XRAPI_ATTR XrResult XRAPI_CALL xrGetInstanceProcAddr(XrInstance instance, const char* name,
                                                                PFN_xrVoidFunction* function);
#endif

namespace gx2xr {
namespace {

#define RBREW_XR_FUNCTIONS(X)                                                                                          \
    X(xrEnumerateInstanceExtensionProperties)                                                                          \
    X(xrCreateInstance)                                                                                                \
    X(xrDestroyInstance)                                                                                               \
    X(xrGetSystem)                                                                                                     \
    X(xrGetSystemProperties)                                                                                           \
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
    X(xrLocateViews)                                                                                                   \
    X(xrApplyHapticFeedback)

struct Api {
    void* library = nullptr;
    PFN_xrGetInstanceProcAddr xrGetInstanceProcAddr = nullptr;
#if defined(__ANDROID__)
    PFN_xrInitializeLoaderKHR xrInitializeLoaderKHR = nullptr;
    PFN_xrSetAndroidApplicationThreadKHR xrSetAndroidApplicationThreadKHR = nullptr;
#endif
#define RBREW_XR_DECLARE(name) PFN_##name name = nullptr;
    RBREW_XR_FUNCTIONS(RBREW_XR_DECLARE)
#undef RBREW_XR_DECLARE
    // Optional extensions: null when the runtime lacks them.
    PFN_xrRequestDisplayRefreshRateFB xrRequestDisplayRefreshRateFB = nullptr;
    PFN_xrEnumerateDisplayRefreshRatesFB xrEnumerateDisplayRefreshRatesFB = nullptr;
    PFN_xrPerfSettingsSetPerformanceLevelEXT xrPerfSettingsSetPerformanceLevelEXT = nullptr;
} x;

struct Extensions {
    bool refresh = false, perf = false, threads = false, layer_settings = false, auto_layer_filter = false;
} s_ext;

XrInstance s_instance = XR_NULL_HANDLE;
XrSystemId s_system = XR_NULL_SYSTEM_ID;
VkExtent2D s_swapchain_limit{UINT32_MAX, UINT32_MAX};
XrSession s_session = XR_NULL_HANDLE;
XrSpace s_space = XR_NULL_HANDLE;
XrSessionState s_state = XR_SESSION_STATE_UNKNOWN; // frame thread
std::atomic<bool> s_running{false}, s_stop{false};
std::thread s_frame_thread;
#if defined(__ANDROID__)
jobject s_activity = nullptr;
#endif

// Swapchains are written by the render thread and shown by the frame thread, both under gx2vk::queue_mutex().
struct Swapchain {
    XrSwapchain handle = XR_NULL_HANDLE;
    std::vector<XrSwapchainImageVulkan2KHR> images;
    std::vector<VkImageView> views;
    VkFormat format = VK_FORMAT_UNDEFINED, source_format = VK_FORMAT_UNDEFINED;
    uint32_t width = 0, height = 0;
    uint32_t pending = UINT32_MAX;
    uint64_t last_write = 0;
    uint64_t source_generation = 0;
    bool released = false; // an image was written: layers may show it
    bool ready() const { return handle && released; }
};
Swapchain s_screen, s_gamepad, s_reticle;
gx2vk::SpatialUpscale s_upscale;
bool s_upscale_rejected = false;
// The HUD on its own: a head-locked quad this far ahead (metres). Only the stereo depth depends on the distance.
Swapchain s_hud;
gx2vk::HudExtract s_hud_extract;
gx2vk::Image* s_scene_source = nullptr; // render thread
constexpr float kHudDistance = 1.5f;
// Ink gauge: a dark back and a coloured fill, each a small solid swapchain cleared only when its colour changes.
Swapchain s_gauge_back, s_gauge_fill;
int s_gauge_back_color = -1, s_gauge_fill_color = -1;
struct SourceImage {
    VkImage image = VK_NULL_HANDLE;
    VkFormat format = VK_FORMAT_UNDEFINED;
    uint32_t width = 0, height = 0;
    uint64_t generation = 0;
} s_gamepad_source;

// What the render thread last put in the swapchains, for the frame thread's layers (under gx2vk::queue_mutex()).
struct Content {
    bool first_person = false;
#if defined(XR_FB_composition_layer_settings)
    XrCompositionLayerSettingsFlagsFB projection_filters = 0;
#else
    uint64_t projection_filters = 0;
#endif
    rbrew_vr::RenderedView view;
    uint32_t sequence = 0;                     // counts the first-person images
    float layer_half_x = 0, layer_half_y = 0;  // projection FOV including the repeated edge
    bool hud = false;                          // the HUD is on its own layer (s_hud), not in the projection
    std::array<float, 2> hud_size{};           // metres, at kHudDistance
    bool wrist = false;                        // the wrist map is shown
    bool gauge = false;
    float ink = 0;
    bool menu = false;       // the settings menu panel has an image
    bool pad_screen = false; // the GamePad panel has an image
} s_content;

// The settings menu: drawn by the render thread (gx2vk), placed and pointed at by the frame thread.
Swapchain s_menu;
Swapchain s_pointer_tex;                // solid colour of the menu pointer's ray and dot
SourceImage s_menu_source;              // render thread
std::atomic<bool> s_menu_open{false};   // the menu (or the login dialog) is up: the game gets no Touch input
constexpr float kMenuWidth = 0.8f;      // metres; the height follows the image
constexpr float kPointerReach = 1.5f;   // metres of ray shown when it misses the panel
constexpr float kPadScreenWidth = 0.9f; // metres, the GamePad panel (both stick clicks)
constexpr double kMenuHold = 0.6;       // seconds on the left menu button to open or close it; a tap is +
std::mutex s_pointer_mutex;
MenuPointer s_pointer; // under s_pointer_mutex
std::atomic<bool> s_rendering{false};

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
void queue_pulse(int hand, float amplitude, float seconds) {
    std::lock_guard lock(s_pad_mutex);
    if (s_pulses.size() < 16) s_pulses.push_back({hand, amplitude, seconds});
}

#if defined(__ANDROID__)
struct RegisteredThread {
    pid_t tid;
    ThreadKind kind;
    bool applied;
};
std::mutex s_threads_mutex;
std::vector<RegisteredThread> s_threads;
#endif
std::atomic<bool> s_session_ready{false};

bool ok(XrResult result, const char* what) {
    if (XR_SUCCEEDED(result)) return true;
    RBREW_LOG_ERROR("xr", "%s failed (%d)\n", what, int(result));
    return false;
}

bool load_loader() {
    if (x.xrGetInstanceProcAddr) {
        return x.xrEnumerateInstanceExtensionProperties && x.xrCreateInstance;
    }
    const char* override_path = std::getenv("RBREW_OPENXR_LOADER");
#if defined(__ANDROID__)
    const char* path = (override_path && *override_path) ? override_path : "libopenxr_loader.so";
    x.library = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (!x.library) {
        RBREW_LOG_ERROR("xr", "%s not found: %s\n", path, dlerror());
        return false;
    }
    x.xrGetInstanceProcAddr = reinterpret_cast<PFN_xrGetInstanceProcAddr>(dlsym(x.library, "xrGetInstanceProcAddr"));
    if (!x.xrGetInstanceProcAddr) return false;
    x.xrGetInstanceProcAddr(XR_NULL_HANDLE, "xrInitializeLoaderKHR",
                            reinterpret_cast<PFN_xrVoidFunction*>(&x.xrInitializeLoaderKHR));
    if (!x.xrInitializeLoaderKHR) return false;
#elif defined(_WIN32)
    if (override_path && *override_path) {
        x.library = LoadLibraryA(override_path);
        if (!x.library) {
            RBREW_LOG_ERROR("xr", "%s not found (Win32 error %lu)\n", override_path, GetLastError());
            return false;
        }
    } else {
#if defined(RBREW_OPENXR_STATIC_LOADER)
        x.xrGetInstanceProcAddr = &::xrGetInstanceProcAddr;
#else
        x.library = LoadLibraryA("openxr_loader.dll");
        if (!x.library) {
            RBREW_LOG_ERROR("xr", "openxr_loader.dll not found (Win32 error %lu)\n", GetLastError());
            return false;
        }
#endif
    }
    if (x.library) {
        x.xrGetInstanceProcAddr = reinterpret_cast<PFN_xrGetInstanceProcAddr>(
            reinterpret_cast<void*>(GetProcAddress(static_cast<HMODULE>(x.library), "xrGetInstanceProcAddr")));
    }
    if (!x.xrGetInstanceProcAddr) return false;
#else
    if (override_path && *override_path) {
        x.library = dlopen(override_path, RTLD_NOW | RTLD_LOCAL);
    } else {
        x.library = dlopen("libopenxr_loader.so.1", RTLD_NOW | RTLD_LOCAL);
        if (!x.library) x.library = dlopen("libopenxr_loader.so", RTLD_NOW | RTLD_LOCAL);
    }
    if (!x.library) {
        RBREW_LOG_ERROR("xr", "libopenxr_loader.so.1 not found: %s\n", dlerror());
        return false;
    }
    x.xrGetInstanceProcAddr = reinterpret_cast<PFN_xrGetInstanceProcAddr>(dlsym(x.library, "xrGetInstanceProcAddr"));
    if (!x.xrGetInstanceProcAddr) return false;
#endif
    x.xrGetInstanceProcAddr(XR_NULL_HANDLE, "xrEnumerateInstanceExtensionProperties",
                            reinterpret_cast<PFN_xrVoidFunction*>(&x.xrEnumerateInstanceExtensionProperties));
    x.xrGetInstanceProcAddr(XR_NULL_HANDLE, "xrCreateInstance",
                            reinterpret_cast<PFN_xrVoidFunction*>(&x.xrCreateInstance));
    return x.xrEnumerateInstanceExtensionProperties && x.xrCreateInstance;
}

template <class Function> void load_optional(bool enabled, const char* name, Function& function) {
    if (enabled) x.xrGetInstanceProcAddr(s_instance, name, reinterpret_cast<PFN_xrVoidFunction*>(&function));
}

void load_instance_functions() {
#define RBREW_XR_LOAD(name)                                                                                            \
    if (!x.name) x.xrGetInstanceProcAddr(s_instance, #name, reinterpret_cast<PFN_xrVoidFunction*>(&x.name));
    RBREW_XR_FUNCTIONS(RBREW_XR_LOAD)
#undef RBREW_XR_LOAD
    load_optional(s_ext.refresh, "xrRequestDisplayRefreshRateFB", x.xrRequestDisplayRefreshRateFB);
    load_optional(s_ext.refresh, "xrEnumerateDisplayRefreshRatesFB", x.xrEnumerateDisplayRefreshRatesFB);
    load_optional(s_ext.perf, "xrPerfSettingsSetPerformanceLevelEXT", x.xrPerfSettingsSetPerformanceLevelEXT);
#if defined(__ANDROID__)
    load_optional(s_ext.threads, "xrSetAndroidApplicationThreadKHR", x.xrSetAndroidApplicationThreadKHR);
#endif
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
    pose.angular_valid = (velocity.velocityFlags & XR_SPACE_VELOCITY_ANGULAR_VALID_BIT) != 0;
    pose.angular_velocity = {velocity.angularVelocity.x, velocity.angularVelocity.y, velocity.angularVelocity.z};
    return pose;
}

const rbrew_vr::TestTurn& test_turn() {
    static const rbrew_vr::TestTurn turn = [] {
        constexpr float kDegrees = rbrew_vr::kDegreesToRadians;
        const char* rate = std::getenv("RBREW_VR_TEST_TURN");
        const char* swing = std::getenv("RBREW_VR_TEST_SWING");
        return rbrew_vr::TestTurn{rate ? float(std::atof(rate)) * kDegrees : 0.0f,
                                  swing ? float(std::atof(swing)) * kDegrees : 0.0f};
    }();
    return turn;
}

// Frame thread: how late the game's images reach the display (vr_latency.h).
rbrew_vr::LatencyEstimate s_latency;

// The head for the game: with the test turn added, and turned ahead by the share of the render delay the options
// ask for, so the image shown later was rendered close to the head that sees it.
rbrew_vr::Pose game_head(XrTime time) {
    rbrew_vr::Pose head = locate(s_view_space, time);
    if (!head.valid) return head;
    const double seconds = double(time) * 1e-9;
    const rbrew_vr::TestTurn& test = test_turn();
    if (test.active()) {
        head.orientation = rbrew_vr::yaw_rotation(test.yaw(seconds)) * head.orientation;
        head.angular_velocity = head.angular_velocity + rbrew_vr::Vec3{0, -test.speed(seconds), 0};
        head.angular_valid = true;
    }
    const float lead = float(s_latency.value()) * rbrew_vr::options().predict;
    if (head.angular_valid && s_latency.ready() && lead > 0 && rbrew_vr::enabled())
        head.orientation = rbrew_vr::integrate(head.orientation, head.angular_velocity, std::min(lead, 0.15f));
    return head;
}

// Display frames with a first-person layer: how far the layer is from the head that sees it, and how much of the
// eyes' view it leaves black, logged every 2 s with `adb shell setprop log.tag.SplatQuestPerf D`.
struct TurnStats {
    double start = 0;
    uint32_t frames = 0, uncovered_frames = 0, images = 0;
    double offset = 0, offset_max = 0, uncovered = 0, uncovered_max = 0, age = 0;
    std::array<rbrew_vr::Fov, 2> eyes{};
    // The frame loop: waiting for the queue lock, and in xrEndFrame (seconds).
    uint32_t loops = 0;
    double lock_wait = 0, lock_wait_max = 0, end = 0, end_max = 0;
};
TurnStats s_turn_stats;

struct ScanoutStats {
    std::chrono::steady_clock::time_point start{};
    uint32_t frames = 0, screen_copies = 0, screen_timeouts = 0, pad_copies = 0, pad_reused = 0;
};
ScanoutStats s_scanout_stats; // render thread

bool perf_log_enabled() {
    static const bool enabled = [] {
#if defined(__ANDROID__)
        char level[PROP_VALUE_MAX]{};
        __system_property_get("log.tag.SplatQuestPerf", level);
        return level[0] == 'D' || level[0] == 'V';
#else
        const char* v = std::getenv("RBREW_VR_PERF");
        return v && v[0] == '1';
#endif
    }();
    return enabled;
}

void report_scanout() {
    auto& stats = s_scanout_stats;
    const auto now = std::chrono::steady_clock::now();
    if (!stats.frames) stats.start = now;
    if (now - stats.start < std::chrono::seconds(2)) return;
    RBREW_LOG_INFO("xr_perf", "scanout: frames %u screen copies %u timeouts %u | gamepad copies %u reused %u\n",
                   stats.frames, stats.screen_copies, stats.screen_timeouts, stats.pad_copies, stats.pad_reused);
    stats = {now};
}

double deg(float radians) {
    return radians / rbrew_vr::kDegreesToRadians;
}

void report_turn(TurnStats& t, double now) {
    if (t.start == 0) t.start = now;
    if (now - t.start < 2.0) return;
#if defined(__ANDROID__)
    if (t.frames) {
        __android_log_print(ANDROID_LOG_DEBUG, "SplatQuestPerf",
                            "vr turn: frames %u images %u age %.1f ms lead %.1f ms | offset %.2f max %.2f deg | "
                            "uncovered %.2f max %.2f deg, frames %.1f%% | eye fov %.1f %.1f %.1f %.1f / %.1f %.1f "
                            "%.1f %.1f | loop %u lock %.2f max %.2f ms end %.2f max %.2f ms",
                            t.frames, t.images, t.images ? t.age / t.images * 1e3 : 0.0, s_latency.value() * 1e3,
                            t.offset / t.frames, t.offset_max, t.uncovered / t.frames, t.uncovered_max,
                            100.0 * t.uncovered_frames / t.frames, deg(t.eyes[0].left), deg(t.eyes[0].right),
                            deg(t.eyes[0].up), deg(t.eyes[0].down), deg(t.eyes[1].left), deg(t.eyes[1].right),
                            deg(t.eyes[1].up), deg(t.eyes[1].down), t.loops,
                            t.loops ? t.lock_wait / t.loops * 1e3 : 0.0, t.lock_wait_max * 1e3,
                            t.loops ? t.end / t.loops * 1e3 : 0.0, t.end_max * 1e3);
    }
#else
    if (t.loops) {
        RBREW_LOG_INFO("xr_perf",
                       "vr turn: frames %u images %u age %.1f ms lead %.1f ms | offset %.2f max %.2f deg | "
                       "uncovered %.2f max %.2f deg, frames %.1f%% | eye fov %.1f %.1f %.1f %.1f / %.1f %.1f "
                       "%.1f %.1f | loop %u lock %.2f max %.2f ms end %.2f max %.2f ms\n",
                       t.frames, t.images, t.images ? t.age / t.images * 1e3 : 0.0, s_latency.value() * 1e3,
                       t.frames ? t.offset / t.frames : 0.0, t.offset_max, t.frames ? t.uncovered / t.frames : 0.0,
                       t.uncovered_max, t.frames ? 100.0 * t.uncovered_frames / t.frames : 0.0, deg(t.eyes[0].left),
                       deg(t.eyes[0].right), deg(t.eyes[0].up), deg(t.eyes[0].down), deg(t.eyes[1].left),
                       deg(t.eyes[1].right), deg(t.eyes[1].up), deg(t.eyes[1].down), t.loops,
                       t.loops ? t.lock_wait / t.loops * 1e3 : 0.0, t.lock_wait_max * 1e3, t.end / t.loops * 1e3,
                       t.end_max * 1e3);
    }
#endif
    t = {};
    t.start = now;
}

void measure_turn(const XrFrameState& state, rbrew_vr::Quat layer, float half_x, float half_y) {
    XrViewLocateInfo info{XR_TYPE_VIEW_LOCATE_INFO};
    info.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
    info.displayTime = state.predictedDisplayTime;
    info.space = s_space;
    XrViewState view_state{XR_TYPE_VIEW_STATE};
    std::array<XrView, 2> views{XrView{XR_TYPE_VIEW}, XrView{XR_TYPE_VIEW}};
    uint32_t count = 0;
    if (!XR_SUCCEEDED(x.xrLocateViews(s_session, &info, &view_state, uint32_t(views.size()), &count, views.data())) ||
        count != views.size() || !(view_state.viewStateFlags & XR_VIEW_STATE_ORIENTATION_VALID_BIT))
        return;
    float uncovered = 0, offset = 0;
    TurnStats& t = s_turn_stats;
    for (size_t i = 0; i < views.size(); ++i) {
        const XrView& v = views[i];
        const XrQuaternionf& q = v.pose.orientation;
        const rbrew_vr::Quat eye{q.x, q.y, q.z, q.w};
        const rbrew_vr::Fov fov{v.fov.angleLeft, v.fov.angleRight, v.fov.angleUp, v.fov.angleDown};
        t.eyes[i] = fov;
        uncovered = std::max(uncovered, rbrew_vr::uncovered_degrees(eye, fov, layer, half_x, half_y));
        offset = std::max(offset, rbrew_vr::angle_between(eye, layer) / rbrew_vr::kDegreesToRadians);
    }
    ++t.frames;
    t.offset += offset;
    t.offset_max = std::max<double>(t.offset_max, offset);
    t.uncovered += uncovered;
    t.uncovered_max = std::max<double>(t.uncovered_max, uncovered);
    t.uncovered_frames += uncovered > 0.1f;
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

// The left menu button: held, it opens or closes the settings menu; tapped, it is + for the game (a short press
// sent on release, so holding never reaches the game). Returns the + state.
bool menu_button(bool down, double now, bool focused = true) {
    static double held_since = -1, plus_until = -1;
    static bool toggled = false;
    if (!focused) {
        held_since = plus_until = -1;
        toggled = false;
        return false;
    }
    if (down) {
        if (held_since < 0) held_since = now;
        if (!toggled && now - held_since >= kMenuHold) {
            toggled = true;
            gx2_imgui::set_menu_open(!gx2_imgui::menu_open());
            queue_pulse(0, 0.3f, 0.04f);
            queue_pulse(1, 0.3f, 0.04f);
        }
    } else {
        if (held_since >= 0 && !toggled) plus_until = now + 0.1;
        held_since = -1;
        toggled = false;
    }
    return now < plus_until;
}

// Frame thread, once per display frame.
void update_pad(XrTime time) {
    bool focused = s_state == XR_SESSION_STATE_FOCUSED && s_actions;
    static Pad previous; // the theater pad's analog buttons, for their hysteresis
    Pad pad;
    rbrew_vr::Frame frame;
    frame.time = double(time) * 1e-9;
    frame.head = game_head(time);
    if (focused) {
        XrActiveActionSet active{s_actions, XR_NULL_PATH};
        XrActionsSyncInfo sync{XR_TYPE_ACTIONS_SYNC_INFO};
        sync.countActiveActionSets = 1;
        sync.activeActionSets = &active;
        focused = x.xrSyncActions(s_session, &sync) == XR_SUCCESS;
    }
    frame.controls = focused;
    if (focused) {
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
        frame.trigger[0] = value(s_float[kTriggerL]);
        frame.trigger[1] = value(s_float[kTriggerR]);
        frame.squeeze[0] = value(s_float[kGripL]);
        frame.squeeze[1] = value(s_float[kGripR]);
        const XrVector2f left = stick(s_stick[kStickL]), right = stick(s_stick[kStickR]);
        frame.stick_x[0] = left.x;
        frame.stick_y[0] = left.y;
        frame.stick_x[1] = right.x;
        frame.stick_y[1] = right.y;
        frame.a = pad.a = boolean(s_bool[kA]);
        frame.b = pad.b = boolean(s_bool[kB]);
        frame.x = pad.x = boolean(s_bool[kX]);
        frame.y = pad.y = boolean(s_bool[kY]);
        frame.menu = pad.plus = menu_button(boolean(s_bool[kMenu]), double(time) * 1e-9);
        frame.stick_click[0] = pad.stick_l = boolean(s_bool[kStickLClick]);
        frame.stick_click[1] = pad.stick_r = boolean(s_bool[kStickRClick]);
        pad.zl = rbrew_vr::analog_button(frame.trigger[0], previous.zl);
        pad.zr = rbrew_vr::analog_button(frame.trigger[1], previous.zr);
        pad.l = rbrew_vr::analog_button(frame.squeeze[0], previous.l);
        pad.r = rbrew_vr::analog_button(frame.squeeze[1], previous.r);
        const float deadzone = rbrew_vr::options().body.stick_deadzone;
        pad.lx = left.x, pad.ly = left.y, pad.rx = right.x, pad.ry = right.y;
        rbrew_vr::radial_deadzone(pad.lx, pad.ly, deadzone);
        rbrew_vr::radial_deadzone(pad.rx, pad.ry, deadzone);

        for (int hand = 0; hand < 2; ++hand) {
            frame.grip[hand] = locate(s_grip_space[hand], time);
            frame.aim[hand] = locate(s_aim_space[hand], time);
        }
    }
    previous = pad;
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
    // 120 Hz shows a 60 FPS game at an even 2:1 (the VR menu, or RBREW_XR_REFRESH, chooses).
    const float wanted = float(rbrew_vr::options().refresh);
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

// The highest CPU and GPU clocks the headset grants: the recompiled game is bound by the CPU. Without the
// boost option (or with RBREW_XR_PERF=sustained), the level the headset can hold without heating up.
void request_performance() {
    if (!x.xrPerfSettingsSetPerformanceLevelEXT) return;
    const bool sustained = !rbrew_vr::options().boost;
    const XrPerfSettingsLevelEXT level =
        sustained ? XR_PERF_SETTINGS_LEVEL_SUSTAINED_HIGH_EXT : XR_PERF_SETTINGS_LEVEL_BOOST_EXT;
    const bool cpu = ok(x.xrPerfSettingsSetPerformanceLevelEXT(s_session, XR_PERF_SETTINGS_DOMAIN_CPU_EXT, level),
                        "xrPerfSettingsSetPerformanceLevelEXT(CPU)");
    const bool gpu = ok(x.xrPerfSettingsSetPerformanceLevelEXT(s_session, XR_PERF_SETTINGS_DOMAIN_GPU_EXT, level),
                        "xrPerfSettingsSetPerformanceLevelEXT(GPU)");
    if (cpu || gpu) RBREW_LOG_INFO("xr", "performance level %s\n", sustained ? "sustained high" : "boost");
}

#if defined(__ANDROID__)
XrAndroidThreadTypeKHR android_thread_type(ThreadKind kind) {
    switch (kind) {
    case ThreadKind::ApplicationMain: return XR_ANDROID_THREAD_TYPE_APPLICATION_MAIN_KHR;
    case ThreadKind::ApplicationWorker: return XR_ANDROID_THREAD_TYPE_APPLICATION_WORKER_KHR;
    case ThreadKind::RendererMain: return XR_ANDROID_THREAD_TYPE_RENDERER_MAIN_KHR;
    case ThreadKind::RendererWorker: return XR_ANDROID_THREAD_TYPE_RENDERER_WORKER_KHR;
    }
    return XR_ANDROID_THREAD_TYPE_APPLICATION_WORKER_KHR;
}

// Hands the registered threads to the runtime, which schedules them on the fast cores.
void apply_threads() {
    if (!s_session_ready.load() || !x.xrSetAndroidApplicationThreadKHR) return;
    std::lock_guard lock(s_threads_mutex);
    for (RegisteredThread& thread : s_threads) {
        if (thread.applied) continue;
        thread.applied = true; // a refusal is not retried
        ok(x.xrSetAndroidApplicationThreadKHR(s_session, android_thread_type(thread.kind), uint32_t(thread.tid)),
           "xrSetAndroidApplicationThreadKHR");
    }
}
#else
void apply_threads() {}
#endif

void poll_events() {
    XrEventDataBuffer event{XR_TYPE_EVENT_DATA_BUFFER};
    while (x.xrPollEvent(s_instance, &event) == XR_SUCCESS) {
        if (event.type == XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED) {
            const auto& changed = reinterpret_cast<const XrEventDataSessionStateChanged&>(event);
            s_state = changed.state;
            RBREW_LOG_DEBUG("xr", "session state %d", int(s_state));
            if (s_state != XR_SESSION_STATE_FOCUSED) {
                menu_button(false, 0, false);
                std::lock_guard lock(s_pad_mutex);
                s_pad_valid = false;
                s_frame = {};
                s_pulses.clear();
            }
            if (s_state == XR_SESSION_STATE_READY && !s_running) {
                XrSessionBeginInfo begin{XR_TYPE_SESSION_BEGIN_INFO};
                begin.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
                bool begun = false;
                {
                    std::lock_guard lock(gx2vk::queue_mutex());
                    begun = ok(x.xrBeginSession(s_session, &begin), "xrBeginSession");
                }
                if (begun) {
                    request_refresh_rate();
                    request_performance();
                    s_running = true;
                }
            } else if (s_state == XR_SESSION_STATE_STOPPING && s_running) {
                s_rendering = false;
                s_running = false;
                std::lock_guard lock(gx2vk::queue_mutex());
                ok(x.xrEndSession(s_session), "xrEndSession");
            } else if (s_state == XR_SESSION_STATE_LOSS_PENDING || s_state == XR_SESSION_STATE_EXITING) {
                s_rendering = false;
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
    if (chain.last_write) gx2vk::wait_serial(chain.last_write);
    for (VkImageView view : chain.views) vkDestroyImageView(gx2vk::device(), view, nullptr);
    if (chain.handle) x.xrDestroySwapchain(chain.handle);
    chain = {};
}

bool ensure_swapchain(Swapchain& chain, VkFormat source, uint32_t width, uint32_t height, bool render = false) {
    if (chain.handle && chain.source_format == source && chain.width == width && chain.height == height &&
        render == !chain.views.empty())
        return true;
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
    Swapchain replacement;
    if (!ok(x.xrCreateSwapchain(s_session, &info, &replacement.handle), "xrCreateSwapchain")) return false;
    if (!ok(x.xrEnumerateSwapchainImages(replacement.handle, 0, &count, nullptr), "xrEnumerateSwapchainImages") ||
        !count) {
        destroy_swapchain(replacement);
        return false;
    }
    replacement.images.assign(count, {XR_TYPE_SWAPCHAIN_IMAGE_VULKAN2_KHR});
    if (!ok(x.xrEnumerateSwapchainImages(replacement.handle, count, &count,
                                         reinterpret_cast<XrSwapchainImageBaseHeader*>(replacement.images.data())),
            "xrEnumerateSwapchainImages")) {
        destroy_swapchain(replacement);
        return false;
    }
    if (render) {
        for (const auto& image : replacement.images) {
            VkImageViewCreateInfo view{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
            view.image = image.image;
            view.viewType = VK_IMAGE_VIEW_TYPE_2D;
            view.format = wanted;
            view.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            VkImageView handle = VK_NULL_HANDLE;
            if (vkCreateImageView(gx2vk::device(), &view, nullptr, &handle) != VK_SUCCESS) {
                destroy_swapchain(replacement);
                return false;
            }
            replacement.views.push_back(handle);
        }
    }
    replacement.format = wanted;
    replacement.source_format = source;
    replacement.width = width;
    replacement.height = height;
    destroy_swapchain(chain);
    chain = std::move(replacement);
    if (&chain == &s_screen) RBREW_LOG_INFO("xr", "screen swapchain %ux%u, spatial upscale %d", width, height, render);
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

void to_transfer(VkCommandBuffer cb, VkImage target) {
    image_barrier(cb, target, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                  VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, 0, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
                  VK_ACCESS_2_TRANSFER_WRITE_BIT);
}

// Swapchain images go back to the layout the runtime expects.
void to_attachment(VkCommandBuffer cb, VkImage target) {
    image_barrier(cb, target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                  VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                  VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                  VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
}

// The swapchain images written for one guest frame: recorded into one command buffer, one submission,
// then released together (the runtime reads them after release, in queue order).
class Batch {
public:
    Batch() = default;
    Batch(const Batch&) = delete;
    Batch& operator=(const Batch&) = delete;
    ~Batch() { finish(); }

    // The next image of `chain`, ready to be written; null when it cannot be had.
    VkImage acquire(Swapchain& chain) {
        if (m_count == kMax) return VK_NULL_HANDLE;
        if (chain.pending == UINT32_MAX) {
            uint32_t index = 0;
            XrSwapchainImageAcquireInfo acquire{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
            if (!ok(x.xrAcquireSwapchainImage(chain.handle, &acquire, &index), "xrAcquireSwapchainImage"))
                return VK_NULL_HANDLE;
            chain.pending = index;
        }
        XrSwapchainImageWaitInfo wait{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
        wait.timeout = 0;
        const XrResult result = x.xrWaitSwapchainImage(chain.handle, &wait);
        // A timed-out image remains acquired. Try it on the next guest frame while the compositor uses
        // the most recently released image.
        if (result == XR_TIMEOUT_EXPIRED) {
            if (&chain == &s_screen && perf_log_enabled()) ++s_scanout_stats.screen_timeouts;
            return VK_NULL_HANDLE;
        }
        if (!ok(result, "xrWaitSwapchainImage")) return VK_NULL_HANDLE;
        m_chains[m_count++] = &chain;
        return chain.images[chain.pending].image;
    }
    VkCommandBuffer cmd() {
        if (!m_cb) {
            gx2vk::barrier_if_dirty(); // guest writes to the sources, pending clears
            m_cb = gx2vk::cmd();
        }
        return m_cb;
    }
    void finish() {
        if (!m_count) return;
        const uint64_t serial = m_cb ? gx2vk::submit(false) : 0;
        gx2vk::complete_recording(); // the runtime orders its reads after work already on the queue
        for (int i = 0; i < m_count; ++i) release(*m_chains[i], serial);
        m_count = 0;
        m_cb = VK_NULL_HANDLE;
    }

private:
    static void release(Swapchain& chain, uint64_t serial) {
        chain.last_write = std::max(chain.last_write, serial);
        XrSwapchainImageReleaseInfo info{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
        if (ok(x.xrReleaseSwapchainImage(chain.handle, &info), "xrReleaseSwapchainImage")) {
            chain.pending = UINT32_MAX;
            chain.released = chain.released || serial != 0;
        }
    }
    static constexpr int kMax = 8;
    Swapchain* m_chains[kMax]{};
    int m_count = 0;
    VkCommandBuffer m_cb = VK_NULL_HANDLE;
};

void record_copy(VkCommandBuffer cb, VkImage source, VkImage target, uint32_t width, uint32_t height) {
    to_transfer(cb, target);
    VkImageCopy region{};
    region.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.extent = {width, height, 1};
    vkCmdCopyImage(cb, source, VK_IMAGE_LAYOUT_GENERAL, target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
    to_attachment(cb, target);
}

// One colour (linear RGB; the sRGB image encodes it).
void record_fill(VkCommandBuffer cb, VkImage target, const float (&rgb)[3]) {
    to_transfer(cb, target);
    const VkClearColorValue color{{rgb[0], rgb[1], rgb[2], 1.0f}};
    const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdClearColorImage(cb, target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &color, 1, &range);
    to_attachment(cb, target);
}

// The gauge's colour band: white above 30 %, amber above 10 %, red below.
int gauge_color(float level) {
    return level > 0.3f ? 0 : level > 0.1f ? 1 : 2;
}

// Render thread, under the queue lock: the gauge swapchains in their colours. False until both are ready.
bool update_gauge(Batch& batch, float level) {
    constexpr VkFormat kFormat = VK_FORMAT_R8G8B8A8_UNORM; // shown through its sRGB format
    if (!ensure_swapchain(s_gauge_back, kFormat, 4, 4) || !ensure_swapchain(s_gauge_fill, kFormat, 4, 4)) return false;
    static const float kBack[3] = {0.02f, 0.02f, 0.03f};
    static const float kColors[3][3] = {{0.9f, 0.9f, 0.9f}, {1.0f, 0.55f, 0.05f}, {1.0f, 0.05f, 0.05f}};
    if (s_gauge_back_color != 0)
        if (const VkImage target = batch.acquire(s_gauge_back)) {
            record_fill(batch.cmd(), target, kBack);
            s_gauge_back_color = 0;
        }
    const int band = gauge_color(level);
    if (band != s_gauge_fill_color)
        if (const VkImage target = batch.acquire(s_gauge_fill)) {
            record_fill(batch.cmd(), target, kColors[band]);
            s_gauge_fill_color = band;
        }
    return s_gauge_back_color >= 0 && s_gauge_fill_color >= 0;
}

// --- Frame thread -----------------------------------------------------------------------------------------------

#if defined(XR_FB_composition_layer_settings)
// Sharpened and supersampled by the compositor: text on the virtual screen and the map stays readable.
XrCompositionLayerSettingsFB s_sharpen{XR_TYPE_COMPOSITION_LAYER_SETTINGS_FB, nullptr,
                                       XR_COMPOSITION_LAYER_SETTINGS_NORMAL_SUPER_SAMPLING_BIT_FB |
                                           XR_COMPOSITION_LAYER_SETTINGS_NORMAL_SHARPENING_BIT_FB};

const void* quad_settings() {
    return s_ext.layer_settings ? &s_sharpen : nullptr;
}

XrCompositionLayerSettingsFlagsFB projection_filters(bool upscaled, bool antialias) {
    if (!s_ext.layer_settings) return 0;
    XrCompositionLayerSettingsFlagsFB flags = upscaled ? 0 : XR_COMPOSITION_LAYER_SETTINGS_NORMAL_SHARPENING_BIT_FB;
    if (antialias) {
        flags |= XR_COMPOSITION_LAYER_SETTINGS_NORMAL_SUPER_SAMPLING_BIT_FB;
#if defined(XR_META_automatic_layer_filter)
        if (s_ext.auto_layer_filter) flags |= XR_COMPOSITION_LAYER_SETTINGS_AUTO_LAYER_FILTER_BIT_META;
#endif
    }
    return flags;
}
#else
const void* quad_settings() {
    return nullptr;
}

uint64_t projection_filters(bool, bool) {
    return 0;
}
#endif

struct Layers {
    XrCompositionLayerQuad quad{XR_TYPE_COMPOSITION_LAYER_QUAD};
    XrCompositionLayerProjection projection{XR_TYPE_COMPOSITION_LAYER_PROJECTION};
#if defined(XR_FB_composition_layer_settings)
    XrCompositionLayerSettingsFB projection_settings{XR_TYPE_COMPOSITION_LAYER_SETTINGS_FB};
#endif
    XrCompositionLayerProjectionView views[2]{};
    XrCompositionLayerQuad hud{XR_TYPE_COMPOSITION_LAYER_QUAD};
    XrCompositionLayerQuad wrist{XR_TYPE_COMPOSITION_LAYER_QUAD};
    XrCompositionLayerQuad gauge[2]{};
    XrCompositionLayerQuad menu{XR_TYPE_COMPOSITION_LAYER_QUAD};
    XrCompositionLayerQuad reticle{XR_TYPE_COMPOSITION_LAYER_QUAD};
    XrCompositionLayerQuad pad{XR_TYPE_COMPOSITION_LAYER_QUAD};
    XrCompositionLayerQuad ray{XR_TYPE_COMPOSITION_LAYER_QUAD};
    XrCompositionLayerQuad dot{XR_TYPE_COMPOSITION_LAYER_QUAD};
    const XrCompositionLayerBaseHeader* list[10] = {};
    uint32_t count = 0;
    void add(const void* layer) { list[count++] = static_cast<const XrCompositionLayerBaseHeader*>(layer); }
};

// The two gauge quads (back, then fill from the left edge) on the weapon-hand grip.
void add_gauge(Layers& layers, const rbrew_vr::Pose& grip, bool right_hand, float level) {
    if (!grip.valid || !s_gauge_back.ready() || !s_gauge_fill.ready()) return;
    const rbrew_vr::Pose pose = rbrew_vr::gauge_pose(grip, right_hand);
    const rbrew_vr::Vec3 right = rbrew_vr::rotate(pose.orientation, {1, 0, 0});
    const rbrew_vr::Vec3 out = rbrew_vr::rotate(pose.orientation, {0, 0, 1});
    for (int i = 0; i < 2; ++i) {
        XrCompositionLayerQuad& quad = layers.gauge[i];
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
        layers.add(&quad);
    }
}

// Where the virtual screen was placed (frame thread): invalid while the frames are shown from the head.
rbrew_vr::Pose s_screen_anchor;

// Under the queue lock: the layers of the latest guest frame, with the wrist ones on this display frame's hands.
void build_layers(Layers& layers, const XrFrameState& state, const rbrew_vr::Frame& hands) {
    if (!state.shouldRender || !s_screen.ready()) return;
    const Content& c = s_content;
    const int32_t width = int32_t(s_screen.width), height = int32_t(s_screen.height);
    if (c.first_person) {
        // The game rendered this image from `head` with a symmetric frustum: both eyes see it at that
        // pose (no stereo depth yet), and the compositor reprojects it to each display frame.
        const float layer_x = c.layer_half_x, layer_y = c.layer_half_y;
        const double display = double(state.predictedDisplayTime) * 1e-9;
        static uint32_t shown = 0;
        // The head moves on while an image stays up for several display frames: every one of them counts.
        s_latency.add(display - c.view.time);
        if (perf_log_enabled() && std::exchange(shown, c.sequence) != c.sequence) {
            s_turn_stats.age += display - c.view.time;
            ++s_turn_stats.images;
        }
        rbrew_vr::Pose head = c.view.head;
        // The test turn moves no real head: the layer goes where a head turning that way would see it.
        if (test_turn().active())
            head.orientation = rbrew_vr::yaw_rotation(-test_turn().yaw(display)) * head.orientation;
        for (XrCompositionLayerProjectionView& view : layers.views) {
            view = {XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW};
            view.pose = to_xr(head);
            view.fov = {-layer_x, layer_x, layer_y, -layer_y};
            view.subImage.swapchain = s_screen.handle;
            view.subImage.imageRect = {{0, 0}, {width, height}};
        }
        layers.projection.space = s_space;
#if defined(XR_FB_composition_layer_settings)
        if (c.projection_filters) {
            layers.projection_settings.layerFlags = c.projection_filters;
            layers.projection.next = &layers.projection_settings;
        }
#endif
        layers.projection.viewCount = 2;
        layers.projection.views = layers.views;
        layers.add(&layers.projection);
        s_screen_anchor.valid = false;
        if (c.hud && s_hud.ready()) {
            XrCompositionLayerQuad& quad = layers.hud;
            quad.next = quad_settings();
            quad.layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;
            quad.space = s_view_space;
            quad.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
            quad.subImage.swapchain = s_hud.handle;
            quad.subImage.imageRect = {{0, 0}, {int32_t(s_hud.width), int32_t(s_hud.height)}};
            quad.pose.orientation.w = 1.0f;
            quad.pose.position = {0.0f, 0.0f, -kHudDistance};
            quad.size = {c.hud_size[0], c.hud_size[1]};
            layers.add(&quad);
        }
    } else {
        // A 16:9 screen, sized by the VR options, ahead of the head where it was when the screen appeared, at eye
        // height: in theater mode from the start, in first person while the game shows frames not rendered from
        // the head (results, cutscenes).
        if (!s_screen_anchor.valid && hands.head.valid) {
            const rbrew_vr::Vec3 forward = hands.head.forward();
            s_screen_anchor.position = hands.head.position;
            s_screen_anchor.orientation = rbrew_vr::yaw_rotation(rbrew_vr::yaw_of({forward.x, 0, forward.z}));
            s_screen_anchor.valid = true;
        }
        const rbrew_vr::Options options = rbrew_vr::options();
        const float screen_width = options.screen_width, distance = options.screen_distance;
        rbrew_vr::Pose screen;
        screen.orientation = s_screen_anchor.orientation;
        screen.position =
            s_screen_anchor.position + rbrew_vr::rotate(s_screen_anchor.orientation, {0.0f, 0.0f, -distance});
        XrCompositionLayerQuad& quad = layers.quad;
        quad.next = quad_settings();
        quad.space = s_space;
        quad.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
        quad.subImage.swapchain = s_screen.handle;
        quad.subImage.imageRect = {{0, 0}, {width, height}};
        quad.pose = to_xr(screen);
        quad.size = {screen_width, screen_width / rbrew_vr::kTvAspect};
        layers.add(&quad);
        return;
    }
    if (hands.controls && c.view.aim_valid && s_reticle.ready() && !s_menu_open.load()) {
        rbrew_vr::Pose marker = c.view.head;
        marker.position = marker.position + c.view.aim * 3.0f;
        auto& quad = layers.reticle;
        quad.space = s_space;
        quad.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
        quad.pose = to_xr(marker);
        quad.size = {0.016f, 0.016f};
        quad.subImage.swapchain = s_reticle.handle;
        quad.subImage.imageRect = {{0, 0}, {4, 4}};
        layers.add(&quad);
    }
    const bool left_handed = rbrew_vr::options().body.left_handed;
    const rbrew_vr::Hand weapon = left_handed ? rbrew_vr::kLeft : rbrew_vr::kRight;
    const rbrew_vr::Hand off = left_handed ? rbrew_vr::kRight : rbrew_vr::kLeft;
    // The GamePad screen on the wrist, while the player looks at it.
    const rbrew_vr::Pose& wrist = hands.grip[off];
    if (c.wrist && wrist.valid && s_gamepad.ready()) {
        XrCompositionLayerQuad& quad = layers.wrist;
        quad.next = quad_settings();
        quad.space = s_space;
        quad.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
        quad.subImage.swapchain = s_gamepad.handle;
        quad.subImage.imageRect = {{0, 0}, {int32_t(s_gamepad.width), int32_t(s_gamepad.height)}};
        quad.pose = to_xr(rbrew_vr::WristMap::screen_pose(wrist, off == rbrew_vr::kLeft));
        quad.size = {rbrew_vr::WristMap::kWidth, rbrew_vr::WristMap::kHeight};
        layers.add(&quad);
    }
    if (c.gauge) add_gauge(layers, hands.grip[weapon], weapon == rbrew_vr::kRight, c.ink);
}

// --- Settings menu and GamePad panels (frame thread) ---------------------------------------------------------------

struct Panel {
    bool placed = false;
    rbrew_vr::Pose pose;       // centre, +Z towards the player
    float width = kMenuWidth;  // metres
    float height = kMenuWidth; // metres, from the panel's image (set under the queue lock)
    bool down[2] = {};         // trigger per hand, as a mouse button
    // The pointer as drawn: a ray from the pointing hand, ending in a dot where it meets the panel.
    bool ray = false, hit = false;
    rbrew_vr::Vec3 ray_from, ray_to, eye;
};
Panel s_panel, s_pad_panel;
PadScreen s_pad_screen; // under s_pointer_mutex

// Placed in front of the head when it opens (level, at the head's yaw) and pointed at by the controllers' aim rays.
// Returns where a controller points on it; its trigger is the button and its stick scrolls.
MenuPointer point_at(Panel& panel, const rbrew_vr::Frame& f, double dt, float distance) {
    if (!panel.placed && f.head.valid) {
        const rbrew_vr::Vec3 forward = f.head.forward();
        const rbrew_vr::Vec3 ahead = rbrew_vr::normalized({forward.x, 0, forward.z});
        panel.pose.position = f.head.position + ahead * distance + rbrew_vr::Vec3{0, -0.1f, 0};
        panel.pose.orientation = rbrew_vr::yaw_rotation(rbrew_vr::yaw_of(ahead));
        panel.pose.valid = panel.placed = true;
    }
    MenuPointer pointer;
    if (!panel.placed) return pointer;
    const rbrew_vr::Vec3 centre = panel.pose.position;
    const rbrew_vr::Vec3 normal = rbrew_vr::rotate(panel.pose.orientation, {0, 0, 1});
    const rbrew_vr::Vec3 right = rbrew_vr::rotate(panel.pose.orientation, {1, 0, 0});
    const rbrew_vr::Vec3 up = rbrew_vr::rotate(panel.pose.orientation, {0, 1, 0});
    const int weapon = rbrew_vr::options().body.left_handed ? 0 : 1;
    panel.ray = panel.hit = false;
    panel.eye = f.head.position;
    if (f.aim[weapon].valid) { // no hit: the weapon hand still shows where it points
        panel.ray = true;
        panel.ray_from = f.aim[weapon].position;
        panel.ray_to = f.aim[weapon].position + f.aim[weapon].forward() * kPointerReach;
    }
    for (int hand : {weapon, 1 - weapon}) {
        const rbrew_vr::Pose& aim = f.aim[hand];
        const bool was_down = panel.down[hand];
        panel.down[hand] = rbrew_vr::analog_button(f.trigger[hand], was_down);
        if (pointer.inside || !aim.valid) continue;
        const rbrew_vr::Vec3 direction = aim.forward();
        const float denom = rbrew_vr::dot(direction, normal);
        if (denom > -1e-3f) continue;
        const float t = rbrew_vr::dot(centre - aim.position, normal) / denom;
        const rbrew_vr::Vec3 hit = aim.position + direction * t;
        const float u = rbrew_vr::dot(hit - centre, right) / panel.width + 0.5f;
        const float v = 0.5f - rbrew_vr::dot(hit - centre, up) / panel.height;
        if (t <= 0 || u < 0 || u > 1 || v < 0 || v > 1) continue;
        pointer = {true, u, v, panel.down[hand], float(f.stick_y[hand] * 12.0 * dt)};
        panel.ray = panel.hit = true;
        panel.ray_from = aim.position;
        panel.ray_to = hit;
        if (panel.down[hand] && !was_down) queue_pulse(hand, 0.15f, 0.015f);
    }
    return pointer;
}

// Both stick clicks together open or close the GamePad panel. The combination stays held until both are released,
// so neither click reaches the game meanwhile.
void update_pad_toggle(const rbrew_vr::Frame& f) {
    static bool combo = false;
    const bool both = f.controls && f.stick_click[0] && f.stick_click[1];
    std::lock_guard lock(s_pointer_mutex);
    if (both && !combo && !s_menu_open.load()) {
        s_pad_screen.open = !s_pad_screen.open;
        queue_pulse(0, 0.3f, 0.04f);
        queue_pulse(1, 0.3f, 0.04f);
    }
    combo = both || (combo && (f.stick_click[0] || f.stick_click[1]));
    s_pad_screen.combo = combo;
}

void update_panels(const rbrew_vr::Frame& f, double dt) {
    const bool open = gx2_imgui::menu_open() || gx2_imgui::startup_login_active();
    s_menu_open = open;
    update_pad_toggle(f);
    MenuPointer menu;
    if (open)
        menu = point_at(s_panel, f, dt, 0.9f);
    else
        s_panel = {};
    std::lock_guard lock(s_pointer_mutex);
    const float wheel = open ? s_pointer.wheel + menu.wheel : 0.0f;
    s_pointer = menu;
    s_pointer.wheel = wheel;
    s_pad_screen.touched = false;
    if (!s_pad_screen.open || open) {
        if (!s_pad_screen.open) s_pad_panel = {};
        return;
    }
    s_pad_panel.width = kPadScreenWidth;
    s_pad_panel.height = kPadScreenWidth / rbrew_vr::kTvAspect;
    const MenuPointer pad = point_at(s_pad_panel, f, dt, 0.75f);
    s_pad_screen.touched = pad.inside && pad.down;
    s_pad_screen.u = pad.u;
    s_pad_screen.v = pad.v;
}

// The ray is a thin quad along the aim, turned about its axis to face the eyes; the dot lies on the panel.
void add_pointer(Layers& layers, const Panel& panel) {
    if (!panel.ray || !s_pointer_tex.ready()) return;
    const rbrew_vr::Vec3 along = panel.ray_to - panel.ray_from;
    const float length = rbrew_vr::length(along);
    if (length < 1e-3f) return;
    const rbrew_vr::Vec3 y = along * (1.0f / length);
    const rbrew_vr::Vec3 centre = panel.ray_from + along * 0.5f;
    const rbrew_vr::Vec3 x = rbrew_vr::normalized(rbrew_vr::cross(y, panel.eye - centre));
    rbrew_vr::Pose ray;
    ray.position = centre;
    ray.orientation = rbrew_vr::from_basis(x, y, rbrew_vr::cross(x, y));
    ray.valid = true;
    auto solid = [](XrCompositionLayerQuad& quad, const rbrew_vr::Pose& pose, float width, float height) {
        quad.space = s_space;
        quad.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
        quad.subImage.swapchain = s_pointer_tex.handle;
        quad.subImage.imageRect = {{0, 0}, {4, 4}};
        quad.pose = to_xr(pose);
        quad.size = {width, height};
    };
    solid(layers.ray, ray, 0.003f, length);
    layers.add(&layers.ray);
    if (!panel.hit) return;
    rbrew_vr::Pose dot = panel.pose;
    dot.position = panel.ray_to + rbrew_vr::rotate(panel.pose.orientation, {0, 0, 1}) * 0.004f;
    solid(layers.dot, dot, 0.014f, 0.014f);
    layers.add(&layers.dot);
}

void add_panel(Layers& layers, XrCompositionLayerQuad& quad, const Panel& panel, const Swapchain& image) {
    quad.next = quad_settings();
    quad.space = s_space;
    quad.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
    quad.subImage.swapchain = image.handle;
    quad.subImage.imageRect = {{0, 0}, {int32_t(image.width), int32_t(image.height)}};
    quad.pose = to_xr(panel.pose);
    quad.size = {panel.width, panel.height};
    layers.add(&quad);
    add_pointer(layers, panel);
}

void add_panels(Layers& layers) {
    if (s_content.menu && s_menu.ready() && s_panel.placed) {
        s_panel.height = kMenuWidth * float(s_menu.height) / float(s_menu.width);
        add_panel(layers, layers.menu, s_panel, s_menu);
        return;
    }
    if (s_content.pad_screen && s_gamepad.ready() && s_pad_panel.placed)
        add_panel(layers, layers.pad, s_pad_panel, s_gamepad);
}

// A change in the VR menu that the session must be told about.
void apply_options() {
    static uint32_t applied = 0;
    const uint32_t generation = rbrew_vr::options_generation();
    if (generation == applied) return;
    applied = generation;
    request_refresh_rate();
    request_performance();
}

void frame_loop() {
#if defined(__linux__) || defined(__ANDROID__)
    pthread_setname_np(pthread_self(), "xr-frame");
#endif
    rbrew_set_thread_role(RbrewThreadRole::Frame);
    register_thread(ThreadKind::RendererMain);
    const bool perf = perf_log_enabled();
    while (!s_stop.load()) {
        poll_events();
        if (!s_running.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            continue;
        }
        XrFrameWaitInfo wait_info{XR_TYPE_FRAME_WAIT_INFO};
        XrFrameState state{XR_TYPE_FRAME_STATE};
        if (!ok(x.xrWaitFrame(s_session, &wait_info, &state), "xrWaitFrame")) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            continue;
        }
        using Clock = std::chrono::steady_clock;
        auto seconds = [](Clock::time_point from) {
            return std::chrono::duration<double>(Clock::now() - from).count();
        };
        TurnStats& t = s_turn_stats;
        XrFrameBeginInfo begin_info{XR_TYPE_FRAME_BEGIN_INFO};
        {
            const auto asked = perf ? Clock::now() : Clock::time_point{};
            std::lock_guard lock(gx2vk::queue_mutex());
            if (perf) {
                const double waited = seconds(asked);
                t.lock_wait += waited;
                t.lock_wait_max = std::max(t.lock_wait_max, waited);
            }
            if (!ok(x.xrBeginFrame(s_session, &begin_info), "xrBeginFrame")) continue;
        }
        s_rendering = bool(state.shouldRender);
        apply_options();
        update_pad(state.predictedDisplayTime);
        rbrew_vr::Frame hands;
        {
            std::lock_guard lock(s_pad_mutex);
            hands = s_frame;
        }
        update_panels(hands, double(state.predictedDisplayPeriod) * 1e-9);
        Layers layers;
        {
            const auto asked = perf ? Clock::now() : Clock::time_point{};
            std::lock_guard lock(gx2vk::queue_mutex());
            if (perf) {
                const double waited = seconds(asked);
                t.lock_wait += waited;
                t.lock_wait_max = std::max(t.lock_wait_max, waited);
            }
            build_layers(layers, state, hands);
            if (state.shouldRender) add_panels(layers);
            XrFrameEndInfo end{XR_TYPE_FRAME_END_INFO};
            end.displayTime = state.predictedDisplayTime;
            end.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
            end.layerCount = layers.count;
            end.layers = layers.list;
            const auto ending = perf ? Clock::now() : Clock::time_point{};
            ok(x.xrEndFrame(s_session, &end), "xrEndFrame");
            if (perf) {
                const double ended = seconds(ending);
                t.end += ended;
                t.end_max = std::max(t.end_max, ended);
                ++t.loops;
            }
        }
        if (perf) {
            if (layers.projection.viewCount) {
                const auto& eye = layers.views[0];
                const auto& q = eye.pose.orientation;
                measure_turn(state, {q.x, q.y, q.z, q.w}, eye.fov.angleRight, eye.fov.angleUp);
            }
            report_turn(t, double(state.predictedDisplayTime) * 1e-9);
        }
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
#if defined(__ANDROID__)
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
#endif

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
    std::vector<const char*> extensions{XR_KHR_VULKAN_ENABLE2_EXTENSION_NAME};
#if defined(__ANDROID__)
    extensions.push_back(XR_KHR_ANDROID_CREATE_INSTANCE_EXTENSION_NAME);
#endif
    auto optional = [&](const char* name, bool& enabled) {
        enabled = has(name);
        if (enabled) extensions.push_back(name);
    };
    optional(XR_FB_DISPLAY_REFRESH_RATE_EXTENSION_NAME, s_ext.refresh);
    optional(XR_EXT_PERFORMANCE_SETTINGS_EXTENSION_NAME, s_ext.perf);
#if defined(__ANDROID__)
    optional(XR_KHR_ANDROID_THREAD_SETTINGS_EXTENSION_NAME, s_ext.threads);
#endif
#if defined(XR_FB_composition_layer_settings)
    optional(XR_FB_COMPOSITION_LAYER_SETTINGS_EXTENSION_NAME, s_ext.layer_settings);
#if defined(XR_META_automatic_layer_filter)
    if (s_ext.layer_settings) optional(XR_META_AUTOMATIC_LAYER_FILTER_EXTENSION_NAME, s_ext.auto_layer_filter);
#endif
#endif
    RBREW_LOG_INFO("xr", "extensions: refresh %d, performance %d, threads %d, layer settings %d, auto layer filter %d",
                   int(s_ext.refresh), int(s_ext.perf), int(s_ext.threads), int(s_ext.layer_settings),
                   int(s_ext.auto_layer_filter));

    XrInstanceCreateInfo info{XR_TYPE_INSTANCE_CREATE_INFO};
#if defined(__ANDROID__)
    XrInstanceCreateInfoAndroidKHR android{XR_TYPE_INSTANCE_CREATE_INFO_ANDROID_KHR};
    android.applicationVM = vm;
    android.applicationActivity = s_activity;
    info.next = &android;
#endif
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
    XrSystemProperties properties{XR_TYPE_SYSTEM_PROPERTIES};
    if (ok(x.xrGetSystemProperties(s_instance, s_system, &properties), "xrGetSystemProperties"))
        s_swapchain_limit = {properties.graphicsProperties.maxSwapchainImageWidth,
                             properties.graphicsProperties.maxSwapchainImageHeight};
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
    s_session_ready = true;
    apply_threads();
    s_stop = false;
    s_frame_thread = std::thread(frame_loop);
    RBREW_LOG_INFO("xr", "OpenXR session created (%s)\n", rbrew_vr::enabled() ? "first person" : "theater mode");
    return true;
}

bool active() {
    return s_session != XR_NULL_HANDLE;
}

bool present(gx2vk::Image& source, uint32_t width, uint32_t height) {
    gx2vk::Image* const scene = std::exchange(s_scene_source, nullptr);
    if (!s_running.load() || !s_rendering.load()) return false;
    rbrew_vr::RenderedView view;
    const bool first_person = rbrew_vr::enabled() && rbrew_vr::rendered_view(view);
    const SourceImage pad = s_gamepad_source;
    const bool wrist = first_person && pad.image && rbrew_vr::wrist_map_visible();
    const bool pad_screen = pad.image && pad_screen_state().open;
    float ink = 0;
    const bool gauge = first_person && rbrew_vr::ink_level(ink);
    const VkFormat format = source.desc.format;
    VkImageView input = VK_NULL_HANDLE;
    const uint32_t device_limit = gx2vk::caps().limits.maxImageDimension2D;
    const auto output = rbrew_vr::upscaled_size(width, height, std::min(s_swapchain_limit.width, device_limit),
                                                std::min(s_swapchain_limit.height, device_limit));
    const auto options = rbrew_vr::options();
    // The HUD on its own layer: the projection shows the scene without it.
    const bool split = first_person && options.hud_layer && scene && scene->image && scene->desc.format == format &&
                       s_hud_extract.prepare(source, *scene, srgb_of(format));
    gx2vk::Image& world = split ? *scene : source;
    const bool upscale = output != std::array{width, height} && rbrew_vr::enabled() && options.upscale;
    const std::array<uint32_t, 2> frame = upscale ? output : std::array{width, height};
    const auto border = first_person
                            ? rbrew_vr::overscan_border(frame[0], frame[1], view.aspect, view.fovy, options.overscan)
                            : std::array<uint32_t, 2>{};
    const std::array<uint32_t, 2> padded{frame[0] + 2 * border[0], frame[1] + 2 * border[1]};
    if (world && (upscale || border[0] || border[1]) && !s_upscale_rejected)
        input = s_upscale.prepare(world, srgb_of(format));

    const bool perf = perf_log_enabled();
    if (perf) report_scanout();
    std::lock_guard lock(gx2vk::queue_mutex());
    if (!s_running.load() || !s_rendering.load()) return false;
    Batch batch;
    bool copied = false;
    if (input && !ensure_swapchain(s_screen, format, padded[0], padded[1], true)) {
        s_upscale_rejected = true;
        input = VK_NULL_HANDLE;
    }
    if (world && width && height && (input || ensure_swapchain(s_screen, format, width, height)))
        if (const VkImage target = batch.acquire(s_screen)) {
            if (input) {
                const gx2vk::UpscaleArea area{
                    {padded[0], padded[1]}, {int32_t(border[0]), int32_t(border[1])}, {frame[0], frame[1]}};
                s_upscale.record(batch.cmd(), input, {width, height}, s_screen.views[s_screen.pending], s_screen.format,
                                 area, options.antialias);
            } else {
                record_copy(batch.cmd(), world.image, target, width, height);
            }
            copied = true;
        }
    const rbrew_vr::HudRect hud =
        split ? rbrew_vr::hud_rect(width, height, view.aspect, view.fovy) : rbrew_vr::HudRect{};
    if (copied && hud.width && hud.height && ensure_swapchain(s_hud, format, hud.width, hud.height, true))
        if (batch.acquire(s_hud))
            s_hud_extract.record(batch.cmd(), {int32_t(hud.x), int32_t(hud.y)}, {hud.width, hud.height},
                                 s_hud.views[s_hud.pending], s_hud.format);
    // The map at half the frame rate, and at once when it appears.
    static bool wrist_shown = false;
    static uint32_t wrist_frames = 0;
    bool pad_copied = false;
    if ((pad_screen || (wrist && (!wrist_shown || ++wrist_frames % 2 == 0))) &&
        ensure_swapchain(s_gamepad, pad.format, pad.width, pad.height)) {
        if (s_gamepad.ready() && s_gamepad.source_generation == pad.generation) {
            if (perf) ++s_scanout_stats.pad_reused;
        } else if (const VkImage target = batch.acquire(s_gamepad)) {
            record_copy(batch.cmd(), pad.image, target, pad.width, pad.height);
            pad_copied = true;
        }
    }
    wrist_shown = wrist;
    const bool gauge_ready = gauge && update_gauge(batch, ink);
    if (first_person && view.aim_valid && !s_reticle.ready() &&
        ensure_swapchain(s_reticle, VK_FORMAT_R8G8B8A8_UNORM, 4, 4))
        if (const VkImage target = batch.acquire(s_reticle)) record_fill(batch.cmd(), target, {1.0f, 1.0f, 1.0f});
    const SourceImage menu = s_menu_source;
    if (menu.image && !s_pointer_tex.ready() && ensure_swapchain(s_pointer_tex, VK_FORMAT_R8G8B8A8_UNORM, 4, 4))
        if (const VkImage target = batch.acquire(s_pointer_tex)) record_fill(batch.cmd(), target, {0.35f, 0.85f, 1.0f});
    if (menu.image && ensure_swapchain(s_menu, menu.format, menu.width, menu.height))
        if (const VkImage target = batch.acquire(s_menu))
            record_copy(batch.cmd(), menu.image, target, menu.width, menu.height);
    batch.finish();
    pad_copied = pad_copied && s_gamepad.pending == UINT32_MAX && s_gamepad.released;
    if (pad_copied) s_gamepad.source_generation = pad.generation;

    Content& c = s_content;
    copied = copied && s_screen.pending == UINT32_MAX && s_screen.released;
    if (perf) {
        ++s_scanout_stats.frames;
        s_scanout_stats.screen_copies += copied;
        s_scanout_stats.pad_copies += pad_copied;
    }
    if (copied) {
        const bool upscaled = input && upscale;
        const auto filters = projection_filters(upscaled, options.antialias);
        if (first_person && (!c.first_person || c.projection_filters != filters))
            RBREW_LOG_INFO("xr", "first-person scanout %ux%u -> %ux%u, spatial AA %d, compositor flags 0x%llx", width,
                           height, s_screen.width, s_screen.height, int(upscaled && options.antialias),
                           static_cast<unsigned long long>(filters));
        if (first_person) {
            const float tan_y = std::tan(0.5f * view.fovy * rbrew_vr::kDegreesToRadians);
            const float scale_x = input ? float(padded[0]) / float(frame[0]) : 1.0f;
            const float scale_y = input ? float(padded[1]) / float(frame[1]) : 1.0f;
            c.layer_half_x = std::atan(tan_y * view.aspect * scale_x);
            c.layer_half_y = std::atan(tan_y * scale_y);
        }
        c.first_person = first_person;
        c.projection_filters = filters;
        c.view = view;
        c.sequence += first_person;
        // A HUD image that missed this frame still matches its layout; a frame with the HUD inside has none.
        c.hud = split && s_hud.ready() && s_hud.width == hud.width && s_hud.height == hud.height;
        if (c.hud) c.hud_size = rbrew_vr::hud_quad_size(hud, width, height, view.aspect, view.fovy, kHudDistance);
    }
    c.menu = menu.image != VK_NULL_HANDLE;
    c.wrist = wrist;
    c.pad_screen = pad_screen;
    c.gauge = gauge_ready;
    c.ink = ink;
    return copied;
}

void set_gamepad_image(const gx2vk::Image* image, uint32_t width, uint32_t height) {
    s_gamepad_source = image ? SourceImage{image->image, image->desc.format, std::min(width, image->desc.width),
                                           std::min(height, image->desc.height), image->content_generation}
                             : SourceImage{};
}

void set_scene_image(gx2vk::Image* scene) {
    s_scene_source = scene;
}

void set_menu_image(VkImage image, VkFormat format, uint32_t width, uint32_t height) {
    s_menu_source = {image, format, width, height};
}

PadScreen pad_screen_state() {
    std::lock_guard lock(s_pointer_mutex);
    return s_pad_screen;
}

MenuPointer menu_pointer() {
    std::lock_guard lock(s_pointer_mutex);
    const MenuPointer pointer = s_pointer;
    s_pointer.wheel = 0;
    return pointer;
}

bool read_frame(rbrew_vr::Frame& frame) {
    {
        std::lock_guard lock(s_pad_mutex);
        if (!s_pad_valid && !s_frame.head.valid) return false;
        frame = s_frame;
    }
    if (s_menu_open.load()) {
        // The controllers drive the menu: the head still looks around, the game gets no buttons.
        frame.controls = false;
    }
    return true;
}

void vibrate(int hand, float amplitude, float seconds) {
    if (s_session_ready.load()) queue_pulse(hand, amplitude, seconds);
}

bool read_pad(Pad& pad) {
    if (s_menu_open.load()) return false;
    std::lock_guard lock(s_pad_mutex);
    if (!s_pad_valid) return false;
    pad = s_pad;
    return true;
}

void register_thread(ThreadKind kind) {
#if defined(__ANDROID__)
    {
        std::lock_guard lock(s_threads_mutex);
        s_threads.push_back({gettid(), kind, false});
    }
    apply_threads();
#else
    (void)kind;
#endif
}

void shutdown() {
    s_stop = true;
    if (s_frame_thread.joinable()) s_frame_thread.join();
    s_session_ready = false;
    destroy_swapchain(s_screen);
    destroy_swapchain(s_hud);
    destroy_swapchain(s_gamepad);
    destroy_swapchain(s_reticle);
    destroy_swapchain(s_pointer_tex);
    destroy_swapchain(s_gauge_back);
    destroy_swapchain(s_gauge_fill);
    destroy_swapchain(s_menu);
    s_upscale.shutdown();
    s_hud_extract.shutdown();
    s_scene_source = nullptr;
    s_gamepad_source = {};
    s_menu_source = {};
    s_upscale_rejected = false;
    s_gauge_back_color = s_gauge_fill_color = -1;
    s_content = {};
    s_turn_stats = {};
    s_scanout_stats = {};
    s_rendering = false;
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
bool present(gx2vk::Image&, uint32_t, uint32_t) {
    return false;
}
void set_gamepad_image(const gx2vk::Image*, uint32_t, uint32_t) {}
void set_scene_image(gx2vk::Image*) {}
bool read_pad(Pad&) {
    return false;
}
bool read_frame(rbrew_vr::Frame&) {
    return false;
}
void vibrate(int, float, float) {}
void set_menu_image(VkImage, VkFormat, uint32_t, uint32_t) {}
MenuPointer menu_pointer() {
    return {};
}
PadScreen pad_screen_state() {
    return {};
}
void register_thread(ThreadKind) {}
void shutdown() {}
} // namespace gx2xr
#endif
