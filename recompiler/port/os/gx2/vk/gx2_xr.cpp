#include "gx2_xr.h"

#if defined(__ANDROID__) && defined(RBREW_OPENXR)
#include "gx2_vk.h"
#include "../../../runtime/rbrew_diagnostics.h"
#include <SDL.h>
#include <SDL_system.h>
#include <dlfcn.h>
#include <jni.h>
#include <algorithm>
#include <cstdlib>
#include <cstring>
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
    X(xrGetActionStateVector2f)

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
} s_screen;

XrActionSet s_actions = XR_NULL_HANDLE;
enum BoolAction { kA, kB, kX, kY, kMenu, kStickLClick, kStickRClick, kBoolCount };
enum FloatAction { kTriggerL, kTriggerR, kGripL, kGripR, kFloatCount };
enum StickAction { kStickL, kStickR, kStickCount };
XrAction s_bool[kBoolCount]{}, s_float[kFloatCount]{}, s_stick[kStickCount]{};
std::mutex s_pad_mutex;
Pad s_pad;
bool s_pad_valid = false;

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

XrAction make_action(XrActionType type, const char* name, const char* label) {
    XrActionCreateInfo info{XR_TYPE_ACTION_CREATE_INFO};
    info.actionType = type;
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
    };
    XrInteractionProfileSuggestedBinding suggested{XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
    suggested.interactionProfile = path("/interaction_profiles/oculus/touch_controller");
    suggested.suggestedBindings = bindings;
    suggested.countSuggestedBindings = uint32_t(std::size(bindings));
    return ok(x.xrSuggestInteractionProfileBindings(s_instance, &suggested), "xrSuggestInteractionProfileBindings");
}

void update_pad() {
    const bool focused = s_state == XR_SESSION_STATE_FOCUSED;
    Pad pad;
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
    }
    std::lock_guard lock(s_pad_mutex);
    s_pad = pad;
    s_pad_valid = focused;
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

void destroy_screen() {
    if (s_screen.handle) x.xrDestroySwapchain(s_screen.handle);
    s_screen = {};
}

// The screen swapchain matches the guest image: the copy is then a raw byte
// copy into the sRGB view of the same bytes, which the compositor decodes.
bool ensure_screen(VkFormat source, uint32_t width, uint32_t height) {
    if (s_screen.handle && s_screen.source_format == source && s_screen.width == width && s_screen.height == height)
        return true;
    destroy_screen();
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
    if (!ok(x.xrCreateSwapchain(s_session, &info, &s_screen.handle), "xrCreateSwapchain")) return false;
    x.xrEnumerateSwapchainImages(s_screen.handle, 0, &count, nullptr);
    s_screen.images.assign(count, {XR_TYPE_SWAPCHAIN_IMAGE_VULKAN2_KHR});
    x.xrEnumerateSwapchainImages(s_screen.handle, count, &count,
                                 reinterpret_cast<XrSwapchainImageBaseHeader*>(s_screen.images.data()));
    s_screen.format = wanted;
    s_screen.source_format = source;
    s_screen.width = width;
    s_screen.height = height;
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

bool copy_to_screen(VkImage source) {
    uint32_t index = 0;
    XrSwapchainImageAcquireInfo acquire{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
    if (!ok(x.xrAcquireSwapchainImage(s_screen.handle, &acquire, &index), "xrAcquireSwapchainImage")) return false;
    XrSwapchainImageWaitInfo wait{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO};
    wait.timeout = XR_INFINITE_DURATION;
    const bool waited = ok(x.xrWaitSwapchainImage(s_screen.handle, &wait), "xrWaitSwapchainImage");
    if (waited) {
        gx2vk::barrier_if_dirty(); // guest writes to the source, pending clears
        VkCommandBuffer cb = gx2vk::cmd();
        const VkImage target = s_screen.images[index].image;
        image_barrier(cb, target, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                      VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, 0, VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
                      VK_ACCESS_2_TRANSFER_WRITE_BIT);
        VkImageCopy region{};
        region.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.extent = {s_screen.width, s_screen.height, 1};
        vkCmdCopyImage(cb, source, VK_IMAGE_LAYOUT_GENERAL, target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
        image_barrier(cb, target, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                      VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT,
                      VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                      VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
        // The runtime reads the image after release, in queue order.
        gx2vk::submit(false);
    }
    XrSwapchainImageReleaseInfo release{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
    ok(x.xrReleaseSwapchainImage(s_screen.handle, &release), "xrReleaseSwapchainImage");
    return waited;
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
    }
    RBREW_LOG_INFO("xr", "OpenXR session created (theater mode)\n");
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
    update_pad();

    XrCompositionLayerQuad quad{XR_TYPE_COMPOSITION_LAYER_QUAD};
    const XrCompositionLayerBaseHeader* layers[1] = {};
    uint32_t layer_count = 0;
    if (frame.shouldRender && source && width && height && ensure_screen(format, width, height) &&
        copy_to_screen(source)) {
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
    XrFrameEndInfo end{XR_TYPE_FRAME_END_INFO};
    end.displayTime = frame.predictedDisplayTime;
    end.environmentBlendMode = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
    end.layerCount = layer_count;
    end.layers = layers;
    return ok(x.xrEndFrame(s_session, &end), "xrEndFrame");
}

bool read_pad(Pad& pad) {
    std::lock_guard lock(s_pad_mutex);
    if (!s_pad_valid) return false;
    pad = s_pad;
    return true;
}

void shutdown() {
    destroy_screen();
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
bool read_pad(Pad&) {
    return false;
}
void shutdown() {}
} // namespace gx2xr
#endif
