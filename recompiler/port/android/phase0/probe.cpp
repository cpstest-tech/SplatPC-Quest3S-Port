#include "os/gx2/vk/gx2_vk.h"
#include "os/gx2/vk/gx2_xr.h"

#include <SDL.h>
#include <android/log.h>
#include <dlfcn.h>
#include <chrono>
#include <cstdlib>
#include <string_view>

namespace {
constexpr char kTag[] = "SplatQuestPhase0";

bool run_immersive() {
    using namespace std::chrono;
    constexpr uint32_t width = 640;
    constexpr uint32_t height = 360;
    gx2vk::Image frame;
    gx2vk::ImageDesc desc;
    desc.width = width;
    desc.height = height;
    desc.usage = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (!gx2vk::create_image(frame, desc)) return false;

    gx2vk::barrier_if_dirty();
    const VkClearColorValue color{{0.80f, 0.02f, 0.35f, 1.0f}};
    const VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdClearColorImage(gx2vk::cmd(), frame.image, VK_IMAGE_LAYOUT_GENERAL, &color, 1, &range);
    gx2vk::note_gpu_write(frame);

    auto deadline = steady_clock::now() + seconds(15);
    bool presented = false;
    bool quit = false;
    while (!quit && steady_clock::now() < deadline) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) quit |= event.type == SDL_QUIT;
        if (quit) break;
        if (gx2vk::present(frame, width, height) && !presented) {
            presented = true;
            deadline = steady_clock::now() + seconds(4);
            __android_log_write(ANDROID_LOG_INFO, kTag, "XR_FRAME_READY");
        }
        SDL_Delay(16);
    }

    gx2vk::destroy_image(frame);
    return presented;
}

int test_vr() {
    __android_log_write(ANDROID_LOG_INFO, kTag, "XR_START");
    if (setenv("RBREW_XR", "1", 1) != 0) {
        __android_log_write(ANDROID_LOG_ERROR, kTag, "XR_ENV_FAILED");
        return 1;
    }
    SDL_SetHint(SDL_HINT_ANDROID_BLOCK_ON_PAUSE, "0");
    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
        __android_log_print(ANDROID_LOG_ERROR, kTag, "XR_INIT_FAILED %s", SDL_GetError());
        return 1;
    }
    const bool ready = gx2vk::init(nullptr) && gx2xr::active();
    const bool presented = ready && run_immersive();
    gx2vk::shutdown();
    SDL_Quit();
    if (!presented) __android_log_write(ANDROID_LOG_ERROR, kTag, "XR_NO_FRAME");
    return presented ? 0 : 1;
}

int test_loader(int argc, char** argv) {
    void* payload = dlopen(argv[2], RTLD_NOW | RTLD_LOCAL);
    if (!payload) {
        __android_log_print(ANDROID_LOG_ERROR, kTag, "DLOPEN_FAILED %s", dlerror());
        return 1;
    }
    __android_log_print(ANDROID_LOG_INFO, kTag, "DLOPEN_PASS %s", argv[2]);
    using Entry = int (*)(int, char**);
    const auto entry = reinterpret_cast<Entry>(dlsym(payload, "SDL_main"));
    if (!entry) __android_log_print(ANDROID_LOG_ERROR, kTag, "DLSYM_FAILED %s", dlerror());
    const int result = entry ? entry(argc, argv) : 1;
    dlclose(payload);
    return result;
}
} // namespace

extern "C" [[gnu::visibility("default")]] int SDL_main(int argc, char** argv) {
    if (argc == 2 && std::string_view(argv[1]) == "vr") return test_vr();
    if (argc == 3 && std::string_view(argv[1]) == "loader") return test_loader(argc, argv);
    __android_log_write(ANDROID_LOG_ERROR, kTag, "INVALID_PROBE_ARGUMENTS");
    return 1;
}
