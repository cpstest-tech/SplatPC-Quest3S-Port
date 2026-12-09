#include <android/log.h>
#include <dlfcn.h>
#include <sys/stat.h>
#include <string_view>

extern "C" [[gnu::visibility("default")]] int SDL_main(int argc, char** argv) {
    constexpr char tag[] = "SplatPCPhase0";
    const bool direct = argc == 2 && std::string_view(argv[1]) == "direct";
    const bool loader = argc == 3 && std::string_view(argv[1]) == "loader";
    if (!direct && !loader) {
        __android_log_write(ANDROID_LOG_ERROR, tag, "PAYLOAD_ARGUMENTS_FAILED");
        return 1;
    }

    Dl_info loaded{};
    struct stat mode{};
    if (!dladdr(reinterpret_cast<const void*>(SDL_main), &loaded) || stat(loaded.dli_fname, &mode) != 0 ||
        (mode.st_mode & (S_IWUSR | S_IWGRP | S_IWOTH)) != 0 ||
        !std::string_view(loaded.dli_fname).ends_with("/files/libsplatpc_phase0_payload.so")) {
        __android_log_write(ANDROID_LOG_ERROR, tag, "PAYLOAD_PATH_OR_MODE_FAILED");
        return 1;
    }
    __android_log_print(ANDROID_LOG_INFO, tag, "%s %s", direct ? "SDL_DIRECT_PASS" : "SDL_LOADER_PASS",
                        loaded.dli_fname);
    return 0;
}
