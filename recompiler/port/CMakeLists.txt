cmake_minimum_required(VERSION 3.18)
project(GambitPort CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Shared public headers (the logger and mod SDK headers live here).
include_directories(${CMAKE_CURRENT_SOURCE_DIR}/../include ${CMAKE_CURRENT_SOURCE_DIR}/include)
if(NOT DEFINED RBREW_GAME_REVISION AND DEFINED RBREW_MANIFEST AND RBREW_MANIFEST MATCHES "v288\\.manifest$")
    set(RBREW_GAME_REVISION "288" CACHE STRING "Title revision of the selected manifest (app_version)")
else()
    set(RBREW_GAME_REVISION "16" CACHE STRING "Title revision of the selected manifest (app_version)")
endif()
if(NOT RBREW_GAME_REVISION MATCHES "^[0-9]+$")
    message(FATAL_ERROR "Unsupported title revision")
endif()
add_compile_definitions(RBREW_GAME_REVISION=${RBREW_GAME_REVISION})
# MinGW headers (the Builder's userspace clang) default to Windows 7 and hide Windows 10 APIs such as
# BCryptHash; the MSVC SDK already targets Windows 10.
if(MINGW)
    add_compile_definitions(_WIN32_WINNT=0x0A00)
endif()

# Windowing & input: require the audited static SDL2 Vulkan-only profile.
find_package(SDL2 CONFIG REQUIRED)
if(NOT TARGET SDL2::SDL2-static OR NOT EXISTS "${SDL2_DIR}/SDL2VulkanOnly.cmake")
    message(FATAL_ERROR "Build the Vulkan dependency profile with tools/build_vulkan_dependencies.py and set SDL2_DIR to its cmake directory")
endif()
set(SDL2_LIBRARIES SDL2::SDL2-static)

# Graphics backend: Vulkan is the only native graphics backend.
set(RBREW_GRAPHICS_BACKEND "Vulkan" CACHE STRING "Native GX2 graphics backend")
set_property(CACHE RBREW_GRAPHICS_BACKEND PROPERTY STRINGS Vulkan)
if(NOT RBREW_GRAPHICS_BACKEND STREQUAL "Vulkan")
    message(FATAL_ERROR "Gambit requires the Vulkan backend. No alternate graphics backend is available.")
endif()
find_package(VulkanHeaders CONFIG REQUIRED)
find_package(volk CONFIG REQUIRED)
find_package(glslang CONFIG REQUIRED)
if(NOT EXISTS "${glslang_DIR}/GlslangVulkanOnly.cmake")
    message(FATAL_ERROR "Build the Vulkan dependency profile and set glslang_DIR to the directory of its glslang CMake config (lib/cmake/glslang, lib64/cmake/glslang, ...)")
endif()
option(RBREW_TEXTURE_DIAGNOSTICS "Build the opt-in one-session texture lifecycle journal" OFF)
option(RBREW_GX2_DEBUG_INFO "Emit debug information for the GX2 renderer sources (profiling)" OFF)
# Default online server of this build (a private server's APK). Empty keeps the public community server.
set(RBREW_DEFAULT_ONLINE_SERVER "" CACHE STRING "Default online server, IPv4:port")
set(RBREW_DEFAULT_ONLINE_NNCS1 "" CACHE STRING "Default NAT-check IP 1")
set(RBREW_DEFAULT_ONLINE_NNCS2 "" CACHE STRING "Default NAT-check IP 2")
set(RBREW_DEFAULT_ONLINE_REGISTER "" CACHE STRING "Default sign-up URL, https://host/register")
if(RBREW_DEFAULT_ONLINE_SERVER)
    foreach(key NNCS1 NNCS2 REGISTER)
        if(NOT RBREW_DEFAULT_ONLINE_${key})
            message(FATAL_ERROR "RBREW_DEFAULT_ONLINE_SERVER also needs RBREW_DEFAULT_ONLINE_${key}")
        endif()
    endforeach()
    add_compile_definitions(
        "RBREW_DEFAULT_ONLINE_SERVER=\"${RBREW_DEFAULT_ONLINE_SERVER}\""
        "RBREW_DEFAULT_ONLINE_NNCS1=\"${RBREW_DEFAULT_ONLINE_NNCS1}\""
        "RBREW_DEFAULT_ONLINE_NNCS2=\"${RBREW_DEFAULT_ONLINE_NNCS2}\""
        "RBREW_DEFAULT_ONLINE_REGISTER=\"${RBREW_DEFAULT_ONLINE_REGISTER}\"")
endif()

# Dear ImGui (docking branch at a fixed commit, the one the Builder and the Android scripts use),
# fetched at configure time unless FETCHCONTENT_SOURCE_DIR_IMGUI points at a copy.
include(FetchContent)
if(POLICY CMP0135)
    cmake_policy(SET CMP0135 NEW) # extracted files get the extraction time
endif()
FetchContent_Declare(imgui
    URL https://github.com/ocornut/imgui/archive/5635ee045a44345c42ab906d341018a3123568a6.tar.gz
    URL_HASH SHA256=9864066ec9f07d75e779a6f75ce4237ce27d4f4df195b553b3731bd07d36c1db)
if(POLICY CMP0169)
    cmake_policy(SET CMP0169 OLD)
endif()
FetchContent_GetProperties(imgui)
if(NOT imgui_POPULATED)
    FetchContent_Populate(imgui)
endif()
add_library(imgui STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl2.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_vulkan.cpp
    # SDL_GL_* fallbacks: the backend references them, the Vulkan-only SDL profile has no OpenGL.
    ${CMAKE_CURRENT_SOURCE_DIR}/cmake/imgui_sdl2_gl_stubs.cpp)
target_include_directories(imgui PUBLIC ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
target_compile_definitions(imgui PUBLIC IMGUI_IMPL_VULKAN_USE_VOLK)
target_link_libraries(imgui PUBLIC SDL2::SDL2-static Vulkan::Headers volk::volk)
find_package(CURL REQUIRED)
find_package(ZLIB REQUIRED)

# miniaudio (public domain / MIT-0)
set(_miniaudio_header "${CMAKE_CURRENT_SOURCE_DIR}/../third_party/miniaudio.h")
if(NOT EXISTS "${_miniaudio_header}")
    message(STATUS "miniaudio: fetching tag 0.11.25")
    include(FetchContent)
    FetchContent_Declare(
        miniaudio_dl
        GIT_REPOSITORY https://github.com/mackron/miniaudio.git
        GIT_TAG        0.11.25
        GIT_SHALLOW    TRUE
        SOURCE_SUBDIR  "__none__"   # don't call add_subdirectory
    )
    FetchContent_MakeAvailable(miniaudio_dl)
    get_filename_component(_miniaudio_dir "${_miniaudio_header}" DIRECTORY)
    file(MAKE_DIRECTORY "${_miniaudio_dir}")
    file(COPY_FILE "${miniaudio_dl_SOURCE_DIR}/miniaudio.h" "${_miniaudio_header}")
    message(STATUS "miniaudio: header ready at third_party/miniaudio.h")
else()
    message(STATUS "miniaudio: using cached header (third_party/miniaudio.h)")
endif()
set(HAVE_MINIAUDIO ON)

add_subdirectory(third_party/cemu_shader)

# Manifest
# Every Manifest/*.manifest describes one image. Prefer an explicit
# -DRBREW_MANIFEST, then the manifest that matches -DRBREW_RPX, then the only
# manifest in the tree. A plain variable, not a cache entry: a cached default
# would freeze a wrong path into an existing build tree.
set(RBREW_MANIFEST_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../Manifest")
set(RBREW_MANIFEST_PATH "")
if(DEFINED RBREW_MANIFEST AND EXISTS "${RBREW_MANIFEST}")
    set(RBREW_MANIFEST_PATH "${RBREW_MANIFEST}")   # explicit -DRBREW_MANIFEST=...
endif()
set(RBREW_PLT_RESOLVER "${CMAKE_CURRENT_SOURCE_DIR}/../tools/plt_resolver.py")
set(RBREW_PLT_OUTPUTS
    gambit_plt_stubs.cpp
    os/gambit_plt_auto.cpp
    os/coreinit/coreinit_addrs.h
    os/gx2/gx2_addrs.h
    os/padscore/padscore_addrs.h
    os/snd_core/snd_core_addrs.h
    os/stubs/stubs_addrs.h
    os/vpad/vpad_addrs.h
    runtime/game_revision.h
    runtime/game_branch_tables.h)

find_package(Python3 COMPONENTS Interpreter QUIET)
if(NOT RBREW_MANIFEST_PATH AND Python3_Interpreter_FOUND AND EXISTS "${RBREW_PLT_RESOLVER}")
    if(DEFINED RBREW_RPX AND EXISTS "${RBREW_RPX}")
        # The image itself selects its manifest, exactly as the recompiler does.
        execute_process(
            COMMAND "${Python3_EXECUTABLE}" "${RBREW_PLT_RESOLVER}" select
                    --rpx "${RBREW_RPX}" --manifest-dir "${RBREW_MANIFEST_DIR}"
            RESULT_VARIABLE RBREW_SELECT_RESULT
            OUTPUT_VARIABLE RBREW_SELECT_STDOUT
            ERROR_VARIABLE  RBREW_SELECT_STDERR)
        if(NOT RBREW_SELECT_RESULT EQUAL 0)
            message(FATAL_ERROR
                "No manifest describes ${RBREW_RPX}:
${RBREW_SELECT_STDERR}")
        endif()
        string(STRIP "${RBREW_SELECT_STDOUT}" RBREW_MANIFEST_PATH)
    else()
        file(GLOB RBREW_MANIFESTS CONFIGURE_DEPENDS "${RBREW_MANIFEST_DIR}/*.manifest")
        list(LENGTH RBREW_MANIFESTS RBREW_MANIFEST_COUNT)
        if(RBREW_MANIFEST_COUNT EQUAL 1)
            list(GET RBREW_MANIFESTS 0 RBREW_MANIFEST_PATH)
        elseif(RBREW_MANIFEST_COUNT GREATER 1)
            # A tests-only build must not rewrite headers another tree already generated
            # (the default revision's manifest would replace a revision 288 map with the empty one).
            set(RBREW_HEADERS_PRESENT ON)
            foreach(relative IN LISTS RBREW_PLT_OUTPUTS)
                if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${relative}")
                    set(RBREW_HEADERS_PRESENT OFF)
                endif()
            endforeach()
            # Without an image, fall back to the manifest of the selected revision
            # (16 by default), so builds that need no dump (CI, tests) still configure.
            set(RBREW_REVISION_MANIFEST "${RBREW_MANIFEST_DIR}/Gambit_v${RBREW_GAME_REVISION}.manifest")
            if(DEFINED RBREW_BUILD_GAME AND NOT RBREW_BUILD_GAME AND RBREW_HEADERS_PRESENT)
                message(STATUS "Tests-only build: keeping the existing generated headers")
            elseif(EXISTS "${RBREW_REVISION_MANIFEST}")
                set(RBREW_MANIFEST_PATH "${RBREW_REVISION_MANIFEST}")
            else()
                message(FATAL_ERROR
                    "Several manifests are available. Pass -DRBREW_RPX=<Gambit.rpx> "
                    "(or -DRBREW_MANIFEST=<file>) so the build uses the right one.")
            endif()
        endif()
    endif()
endif()

# Reconfigure (and therefore re-emit) when the selected manifest changes.
if(EXISTS "${RBREW_MANIFEST_PATH}")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${RBREW_MANIFEST_PATH}")
endif()

# A missing py3 or manifest is tolerated so an already-generated tree, or a
# manifest-free build, still configures; the generated files are then trusted.
set(RBREW_PLT_GENERATED OFF)
if(Python3_Interpreter_FOUND AND EXISTS "${RBREW_MANIFEST_PATH}" AND EXISTS "${RBREW_PLT_RESOLVER}")
    execute_process(
        COMMAND "${Python3_EXECUTABLE}" "${RBREW_PLT_RESOLVER}" emit
                --manifest "${RBREW_MANIFEST_PATH}"
                --out "${CMAKE_CURRENT_SOURCE_DIR}"
        RESULT_VARIABLE RBREW_PLT_RESULT
        OUTPUT_VARIABLE RBREW_PLT_STDOUT
        ERROR_VARIABLE  RBREW_PLT_STDERR)
    if(NOT RBREW_PLT_RESULT EQUAL 0)
        message(FATAL_ERROR
            "Generating PLT addresses from ${RBREW_MANIFEST_PATH} failed:
${RBREW_PLT_STDERR}")
    endif()
    # runtime/game_revision.h (relocation of base addresses, RBREW_GAME_* constants) comes from the same manifest.
    execute_process(
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../tools/generate_revision_header.py"
                --manifest "${RBREW_MANIFEST_PATH}"
                --out-dir "${CMAKE_CURRENT_SOURCE_DIR}/runtime"
        RESULT_VARIABLE RBREW_REVISION_RESULT
        ERROR_VARIABLE  RBREW_REVISION_STDERR)
    if(NOT RBREW_REVISION_RESULT EQUAL 0)
        message(FATAL_ERROR "Generating game_revision.h from ${RBREW_MANIFEST_PATH} failed:
${RBREW_REVISION_STDERR}")
    endif()
    set(RBREW_PLT_GENERATED ON)
    message(STATUS "PLT addresses generated from ${RBREW_MANIFEST_PATH}")
else()
    foreach(relative IN LISTS RBREW_PLT_OUTPUTS)
        if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${relative}")
            message(FATAL_ERROR
                "${relative} is missing and cannot be generated. Install Python 3, then pass "
                "-DRBREW_RPX=<image> or -DRBREW_MANIFEST=<manifest> (searched ${RBREW_MANIFEST_DIR}), "
                "and reconfigure.")
        endif()
    endforeach()
    message(STATUS "PLT addresses: using the existing generated headers (no manifest selected)")
endif()

# The headers live in the source tree and are shared by every build tree (the base
# game and the 288 update use separate trees). Re-emit this tree's manifest before
# each build so an incremental build never compiles the other revision's map;
# unchanged files are not rewritten.
if(RBREW_PLT_GENERATED)
    list(TRANSFORM RBREW_PLT_OUTPUTS PREPEND "${CMAKE_CURRENT_SOURCE_DIR}/" OUTPUT_VARIABLE RBREW_PLT_FILES)
    # BYPRODUCTS: Ninja re-checks the headers after the step instead of trusting
    # the timestamps it read when the build started.
    add_custom_target(rbrew_plt_emit
        BYPRODUCTS ${RBREW_PLT_FILES}
        COMMAND "${Python3_EXECUTABLE}" "${RBREW_PLT_RESOLVER}" emit
                --manifest "${RBREW_MANIFEST_PATH}" --out "${CMAKE_CURRENT_SOURCE_DIR}"
        # Another tree (base game, test build) may have rewritten the shared revision headers since the
        # configure step; game_branch_tables.h drives the multiplayer case blocks, so re-emit it too.
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/../tools/generate_revision_header.py"
                --manifest "${RBREW_MANIFEST_PATH}" --out-dir "${CMAKE_CURRENT_SOURCE_DIR}/runtime"
        COMMENT "PLT addresses from ${RBREW_MANIFEST_PATH}"
        VERBATIM)
endif()

# Native online mode (Windows and Linux): SpotPass files, interactive login, saved tokens,
# and friends relay built directly into the game (online/online_boot.h).
set(RBREW_NLOHMANN_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../third_party")
if(NOT EXISTS "${RBREW_NLOHMANN_DIR}/nlohmann/json.hpp")
    # Same header and hash as the recompiler (recompiler/CMakeLists.txt).
    file(DOWNLOAD https://github.com/nlohmann/json/releases/download/v3.11.3/json.hpp
         "${RBREW_NLOHMANN_DIR}/nlohmann/json.hpp"
         EXPECTED_HASH SHA256=9bea4c8066ef4a1c206b2be5a36302f8926f7fdc6087af5d20b417d0cf103ea6)
endif()
add_library(gambit_online STATIC
    online/boss_schedule.cpp
    online/byaml.cpp
    online/friends_relay.cpp
    online/hashing.cpp
    online/integrity_proof.cpp
    online/online_boot.cpp
    online/online_login.cpp
    online/py_random.cpp
    online/social_http.cpp
)
target_include_directories(gambit_online PRIVATE ${RBREW_NLOHMANN_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/runtime)
get_filename_component(RBREW_REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
set(RBREW_APP_VERSION "" CACHE STRING "Client release version injected from release tag")
set(RBREW_RELEASE_HASH "" CACHE STRING "Release integrity manifest SHA-256 for the distributed Quest runtime")
set(RBREW_BUILD_VERSION "" CACHE STRING "Game build version shown in the window title (defaults to RBREW_APP_VERSION or dev)")
if(RBREW_BUILD_VERSION)
    string(STRIP "${RBREW_BUILD_VERSION}" _rbrew_window_version)
elseif(RBREW_APP_VERSION)
    string(STRIP "${RBREW_APP_VERSION}" _rbrew_window_version)
else()
    set(_rbrew_window_version "dev")
endif()
if(NOT _rbrew_window_version)
    set(_rbrew_window_version "dev")
endif()
if(NOT RBREW_APP_VERSION)
    find_package(Git QUIET)
    if(GIT_FOUND)
        execute_process(
            COMMAND "${GIT_EXECUTABLE}" describe --tags --abbrev=0
            WORKING_DIRECTORY "${RBREW_REPO_ROOT}"
            RESULT_VARIABLE _rbrew_tag_res
            OUTPUT_VARIABLE _rbrew_tag_out
            ERROR_QUIET)
        if(_rbrew_tag_res EQUAL 0)
            string(STRIP "${_rbrew_tag_out}" RBREW_APP_VERSION)
        endif()
    endif()
endif()
if(RBREW_APP_VERSION MATCHES "([0-9]+(\\.[0-9]+)+)")
    set(RBREW_APP_VERSION "${CMAKE_MATCH_1}")
else()
    set(RBREW_APP_VERSION "")
endif()
set_property(SOURCE online/online_boot.cpp APPEND PROPERTY COMPILE_DEFINITIONS
    RBREW_DEFAULT_INTEGRITY_ROOT="${RBREW_REPO_ROOT}"
    RBREW_APP_VERSION="${RBREW_APP_VERSION}")
if(ANDROID AND RBREW_RELEASE_HASH)
    string(LENGTH "${RBREW_RELEASE_HASH}" _rbrew_release_hash_length)
    if(NOT _rbrew_release_hash_length EQUAL 64 OR NOT RBREW_RELEASE_HASH MATCHES "^[a-f0-9]+$")
        message(FATAL_ERROR "RBREW_RELEASE_HASH must be a SHA-256 digest")
    endif()
    set_property(SOURCE online/online_boot.cpp APPEND PROPERTY COMPILE_DEFINITIONS
        RBREW_RELEASE_HASH="${RBREW_RELEASE_HASH}")
endif()
set_property(SOURCE os/gx2/gx2_context.cpp APPEND PROPERTY COMPILE_DEFINITIONS
    RBREW_BUILD_VERSION="${_rbrew_window_version}")
if(WIN32)
    target_link_libraries(gambit_online PUBLIC winhttp bcrypt)
else()
    target_link_libraries(gambit_online PUBLIC CURL::libcurl)
endif()
if(MSVC)
    target_compile_options(gambit_online PRIVATE /utf-8)
endif()

file(GLOB_RECURSE GAMBIT_RUNTIME_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/os/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/hooks/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/loader/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/runtime/*.cpp"
)
list(REMOVE_ITEM GAMBIT_RUNTIME_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/os/gx2/gx2_render_headless.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/runtime/rebrewu_differential.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/runtime/rebrewu_ppc_hybrid.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/runtime/rebrewu_ppc_interpreter.cpp"
)
list(APPEND GAMBIT_RUNTIME_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/gambit_plt_stubs.cpp")

option(RBREW_QUEST_SPLIT_BENCHMARK "Place the Android runtime and generated game in separate libraries" OFF)
option(RBREW_QUEST_RUNTIME "Build the distributable Quest runtime" OFF)
if(RBREW_QUEST_RUNTIME)
    if(NOT ANDROID OR NOT RBREW_GAME_REVISION STREQUAL "288" OR RBREW_QUEST_SPLIT_BENCHMARK)
        message(FATAL_ERROR "The Quest runtime requires Android and the EUR v288 manifest")
    endif()
    get_filename_component(quest_manifest "${RBREW_MANIFEST_PATH}" REALPATH)
    get_filename_component(quest_reference "${RBREW_MANIFEST_DIR}/Gambit_v288.manifest" REALPATH)
    if(NOT quest_manifest STREQUAL quest_reference)
        message(FATAL_ERROR "Configure the Quest runtime with Manifest/Gambit_v288.manifest")
    endif()
    include(../cmake/QuestFingerprints.cmake)
    rbrew_quest_fingerprints("${CMAKE_CURRENT_SOURCE_DIR}" "${quest_manifest}" quest_abi quest_codegen)
    configure_file(android/launcher/compat.json.in quest-compat.json @ONLY)
endif()

if(RBREW_QUEST_SPLIT_BENCHMARK OR RBREW_QUEST_RUNTIME)
    if(NOT ANDROID OR RBREW_BUILD_TESTS)
        message(FATAL_ERROR "The split benchmark requires an Android game build with tests disabled")
    endif()
    add_library(gambit_runtime SHARED ${GAMBIT_RUNTIME_SOURCES})
    if(RBREW_QUEST_RUNTIME)
        set_target_properties(gambit_runtime PROPERTIES OUTPUT_NAME splatquest_runtime)
        target_sources(gambit_runtime PRIVATE main.cpp)
        target_compile_definitions(gambit_runtime PRIVATE RBREW_DISTRIBUTABLE_RUNTIME RBREW_QUEST_RUNTIME
            RBREW_QUEST_ABI="${quest_abi}" RBREW_QUEST_CODEGEN="${quest_codegen}")
    else()
        set_target_properties(gambit_runtime PROPERTIES OUTPUT_NAME splatquest_bench_runtime)
    endif()
    target_link_libraries(gambit_runtime PRIVATE log)
    target_link_options(gambit_runtime PRIVATE "LINKER:-Bsymbolic-functions")
    set(runtime_link_scope PRIVATE)
    target_include_directories(gambit_runtime PUBLIC
        "$<TARGET_PROPERTY:SDL2::SDL2-static,INTERFACE_INCLUDE_DIRECTORIES>"
        "$<TARGET_PROPERTY:volk::volk,INTERFACE_INCLUDE_DIRECTORIES>")
    target_link_libraries(gambit_runtime PUBLIC Vulkan::Headers)
else()
    add_library(gambit_runtime STATIC ${GAMBIT_RUNTIME_SOURCES})
    set(runtime_link_scope PUBLIC)
endif()
set(RBREW_OPENXR_INCLUDE_DIR "" CACHE PATH "OpenXR headers (include/openxr/openxr.h) for the VR build")
if(ANDROID)
    target_sources(gambit_runtime PRIVATE android/android_performance_hint.cpp)
    # VR presentation (os/gx2/vk/gx2_xr.h): OpenXR headers from the Khronos
    # Android loader package; the loader itself is loaded at run time.
    if(RBREW_OPENXR_INCLUDE_DIR)
        target_include_directories(gambit_runtime PRIVATE "${RBREW_OPENXR_INCLUDE_DIR}")
        target_compile_definitions(gambit_runtime PUBLIC RBREW_OPENXR=1)
    endif()
elseif(WIN32 OR (UNIX AND NOT APPLE))
    option(RBREW_ENABLE_OPENXR "Enable OpenXR PCVR presentation on Linux and Windows" ON)
    if(RBREW_ENABLE_OPENXR)
        if(NOT RBREW_OPENXR_INCLUDE_DIR)
            find_path(RBREW_OPENXR_INCLUDE_DIR openxr/openxr.h)
        endif()
        if(WIN32 AND NOT RBREW_OPENXR_INCLUDE_DIR)
            FetchContent_Declare(openxr_sdk
                URL https://github.com/KhronosGroup/OpenXR-SDK/archive/refs/tags/release-1.1.43.tar.gz
                URL_HASH SHA256=fd0834e4bc75c935248d82ac044f472ab3af4d8ff3b191a3ccace3436975a4cf)
            set(BUILD_API_LAYERS OFF CACHE BOOL "" FORCE)
            set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
            set(BUILD_CONFORMANCE_TESTS OFF CACHE BOOL "" FORCE)
            set(BUILD_TOOLS OFF CACHE BOOL "" FORCE)
            set(DYNAMIC_LOADER OFF CACHE BOOL "" FORCE)
            FetchContent_MakeAvailable(openxr_sdk)
            target_include_directories(gambit_runtime PRIVATE "${openxr_sdk_SOURCE_DIR}/include")
            target_link_libraries(gambit_runtime ${runtime_link_scope} openxr_loader)
            target_compile_definitions(gambit_runtime PUBLIC RBREW_OPENXR=1)
            target_compile_definitions(gambit_runtime PRIVATE RBREW_OPENXR_STATIC_LOADER=1)
        elseif(NOT RBREW_OPENXR_INCLUDE_DIR)
            FetchContent_Declare(openxr_sdk
                URL https://github.com/KhronosGroup/OpenXR-SDK/archive/refs/tags/release-1.1.43.tar.gz
                URL_HASH SHA256=fd0834e4bc75c935248d82ac044f472ab3af4d8ff3b191a3ccace3436975a4cf)
            FetchContent_GetProperties(openxr_sdk)
            if(NOT openxr_sdk_POPULATED)
                FetchContent_Populate(openxr_sdk)
            endif()
            set(RBREW_OPENXR_INCLUDE_DIR "${openxr_sdk_SOURCE_DIR}/include")
        endif()
        if(RBREW_OPENXR_INCLUDE_DIR)
            target_include_directories(gambit_runtime PRIVATE "${RBREW_OPENXR_INCLUDE_DIR}")
            target_compile_definitions(gambit_runtime PUBLIC RBREW_OPENXR=1)
        endif()
    endif()
endif()

if(ANDROID AND CMAKE_SYSTEM_PROCESSOR MATCHES "aarch64|arm64")
    set(RBREW_ANDROID_CPU_FLAGS -march=armv8.2-a+rcpc+dotprod -mtune=cortex-a78)
endif()
if(RBREW_QUEST_RUNTIME OR (ANDROID AND RBREW_BUILD_GAME))
    target_compile_options(gambit_runtime PRIVATE ${RBREW_ANDROID_CPU_FLAGS})
    target_compile_options(gambit_online PRIVATE ${RBREW_ANDROID_CPU_FLAGS} -O3)
    target_compile_options(cemu_shader PRIVATE ${RBREW_ANDROID_CPU_FLAGS} -O3)
endif()

target_include_directories(gambit_runtime PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/runtime
    ${SDL2_INCLUDE_DIRS}
)

target_compile_definitions(gambit_runtime PUBLIC HAVE_SDL2)
# Gameplay builds contain no console/file diagnostics or profiler hooks.
# RBREW_DIAGNOSTIC_RUNTIME keeps them for a separately linked, one-off
# diagnostic copy (capture/trace); never for the delivered game.
option(RBREW_DIAGNOSTIC_RUNTIME "Keep diagnostics in the runtime for a one-off diagnostic copy" OFF)
if(NOT RBREW_DIAGNOSTIC_RUNTIME)
    target_compile_definitions(gambit_runtime PRIVATE RBREW_DISABLE_LOGGING)
    target_compile_definitions(gambit_online PRIVATE RBREW_DISABLE_LOGGING)
    target_compile_definitions(cemu_shader PRIVATE RBREW_DISABLE_LOGGING)
    set_property(SOURCE main.cpp APPEND PROPERTY COMPILE_DEFINITIONS RBREW_DISABLE_LOGGING)
endif()
# HYPER_OPTIMIZE: aggressive CPU path for the recompiled game code. The host
# aperture covers the whole 32-bit guest address space, so generated loads and
# stores skip bounds checks and store gating; the compiler gets full inlining
# and LTCG/LTO. OFF restores the checked memory path and the original flags.
option(HYPER_OPTIMIZE "Aggressive CPU optimizations for guest code (zero-check memory, LTCG/LTO)" ON)
if(HYPER_OPTIMIZE)
    message(STATUS "HYPER_OPTIMIZE enabled: zero-check guest memory, aggressive inlining")
endif()
target_compile_definitions(gambit_runtime PUBLIC RBREW_GRAPHICS_VULKAN=1)
if(RBREW_TEXTURE_DIAGNOSTICS)
    target_compile_definitions(gambit_runtime PRIVATE RBREW_TEXTURE_DIAGNOSTICS=1)
    if(WIN32)
        find_file(RBREW_TEXTURE_DIAG_LAYER_JSON VkLayer_khronos_validation.json
            PATHS "${_VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/bin"
                  "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/bin" NO_DEFAULT_PATH)
        if(RBREW_TEXTURE_DIAG_LAYER_JSON)
            get_filename_component(layer_directory "${RBREW_TEXTURE_DIAG_LAYER_JSON}" DIRECTORY)
            target_compile_definitions(gambit_runtime PRIVATE RBREW_TEXTURE_DIAG_LAYER_PATH="${layer_directory}")
        endif()
    endif()
endif()
if(RBREW_GX2_DEBUG_INFO AND MSVC)
    file(GLOB_RECURSE RBREW_GX2_DEBUG_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/os/gx2/*.cpp")
    list(REMOVE_ITEM RBREW_GX2_DEBUG_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/os/gx2/gx2_render_headless.cpp")
    set_source_files_properties(${RBREW_GX2_DEBUG_SOURCES} PROPERTIES COMPILE_OPTIONS "/Zi")
endif()
target_link_libraries(gambit_runtime ${runtime_link_scope}
    Vulkan::Headers volk::volk glslang::glslang
    glslang::glslang-default-resource-limits glslang::SPIRV)

if(HAVE_MINIAUDIO)
    target_compile_definitions(gambit_runtime PUBLIC HAVE_MINIAUDIO)
    target_include_directories(gambit_runtime PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/../third_party
    )
endif()

target_link_libraries(gambit_runtime ${runtime_link_scope}
    cemu_shader
    gambit_online
    ${SDL2_LIBRARIES}

    CURL::libcurl
    ZLIB::ZLIB
)
# Dear ImGui (docking branch, fetched at configure time): the performance
# overlay backend. PRIVATE: only the GX2 Vulkan layer uses it.
target_link_libraries(gambit_runtime PRIVATE imgui)

if(WIN32)
    target_link_libraries(gambit_runtime PUBLIC ws2_32 winmm bcrypt iphlpapi windowscodecs ole32 psapi)
    if(HAVE_MINIAUDIO)
        target_link_libraries(gambit_runtime PUBLIC ksuser)
    endif()
else()
    target_link_libraries(gambit_runtime PUBLIC ${CMAKE_DL_LIBS})
endif()

if(UNIX AND NOT APPLE AND HAVE_MINIAUDIO)
    find_library(ALSA_LIB asound)
    if(ALSA_LIB)
        target_link_libraries(gambit_runtime PUBLIC ${ALSA_LIB})
    endif()
    find_library(PTHREAD_LIB pthread)
    if(PTHREAD_LIB)
        target_link_libraries(gambit_runtime PUBLIC ${PTHREAD_LIB})
    endif()
endif()

set(GAMBIT_GENERATED_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../Gambit" CACHE PATH
    "Directory containing RebrewU-generated Gambit C++")
# Unit tests, and the commands the Python cross-checks run (tools/tests/test_online_native.py).
if(RBREW_BUILD_TESTS)
    add_executable(gambit_online_tests ../tests/test_online_native.cpp)
    target_include_directories(gambit_online_tests PRIVATE ${RBREW_NLOHMANN_DIR} ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(gambit_online_tests PRIVATE gambit_online)
    if(MSVC)
        target_compile_options(gambit_online_tests PRIVATE /utf-8)
    endif()
endif()

set(RBREW_GAME_DEFAULT OFF)
if(EXISTS "${GAMBIT_GENERATED_DIR}/Gambit_data.cpp")
    set(RBREW_GAME_DEFAULT ON)
endif()
option(RBREW_BUILD_GAME "Build a private, locally generated game" ${RBREW_GAME_DEFAULT})
if(RBREW_QUEST_SPLIT_BENCHMARK AND NOT RBREW_BUILD_GAME)
    message(FATAL_ERROR "The split benchmark requires RBREW_BUILD_GAME")
endif()
if(RBREW_BUILD_GAME)
file(GLOB GAMBIT_PARTS "${GAMBIT_GENERATED_DIR}/Gambit_part*.cpp")

if(TARGET rbrew_plt_emit)
    add_dependencies(gambit_runtime rbrew_plt_emit)
endif()

add_library(gambit_generated OBJECT
    ${GAMBIT_PARTS}
    ${GAMBIT_GENERATED_DIR}/Gambit_data.cpp
    ${GAMBIT_GENERATED_DIR}/Gambit_register.cpp
)

target_include_directories(gambit_generated PRIVATE
    ${GAMBIT_GENERATED_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/runtime
    ${SDL2_INCLUDE_DIRS}
)

target_compile_definitions(gambit_generated PRIVATE
    RBREW_DISABLE_LOGGING
    HAVE_SDL2
)
if(HYPER_OPTIMIZE)
    target_compile_definitions(gambit_generated PRIVATE RBREW_HYPER_OPTIMIZE=1)
endif()
# Generated code only: guest memory accesses skip the null check of the arena base (never null there).
option(RBREW_GUEST_MEM_NONNULL "Generated code assumes a non-null guest arena base" ON)
if(HYPER_OPTIMIZE AND RBREW_GUEST_MEM_NONNULL)
    target_compile_definitions(gambit_generated PRIVATE RBREW_GUEST_MEM_NONNULL=1)
endif()

if(MSVC)
    if(CMAKE_GENERATOR MATCHES "Visual Studio")
        target_compile_options(gambit_generated PRIVATE /MP)
    endif()
    target_compile_options(gambit_generated PRIVATE "$<$<CONFIG:Debug>:/Od>" /bigobj /GS- /Gy- /EHs-c- /GR-)
    if(HYPER_OPTIMIZE)
        # Full inlining plus whole-program optimization on the generated parts.
        # /arch:AVX2 (Haswell+) brings MOVBE and BMI2 like -march=native above.
        target_compile_options(gambit_generated PRIVATE /Ob2 /Oi /GT /GL /arch:AVX2)
    else()
        target_compile_options(gambit_generated PRIVATE /Ob1)
    endif()
    if(EXISTS "${GAMBIT_GENERATED_DIR}/Gambit.h")
        target_precompile_headers(gambit_generated PRIVATE "${GAMBIT_GENERATED_DIR}/Gambit.h")
    endif()
else()
    # The emitter wraps conditions that already carry parentheses: 2,000 harmless warnings per build.
    target_compile_options(gambit_generated PRIVATE -O3 -fno-stack-protector -fno-exceptions -fno-rtti
                                                    -Wno-parentheses-equality)
    if(RBREW_ANDROID_CPU_FLAGS)
        target_compile_options(gambit_generated PRIVATE ${RBREW_ANDROID_CPU_FLAGS})
    endif()
endif()

if(RBREW_QUEST_RUNTIME)
    add_library(Gambit SHARED android/launcher/game_info.cpp)
    target_compile_definitions(Gambit PRIVATE RBREW_QUEST_ABI="${quest_abi}" RBREW_QUEST_CODEGEN="${quest_codegen}")
    set(game_output Gambit)
elseif(ANDROID)
    add_library(Gambit SHARED
        main.cpp
    )
    set(game_output Splatoon)
else()
    add_executable(Gambit
        main.cpp
    )
    set(game_output Splatoon)
endif()

target_include_directories(Gambit PRIVATE
    ${GAMBIT_GENERATED_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/runtime
    ${SDL2_INCLUDE_DIRS}
)

target_link_libraries(Gambit PRIVATE gambit_generated gambit_runtime)
if(ANDROID)
    target_link_libraries(Gambit PRIVATE log)
    target_link_options(Gambit PRIVATE "LINKER:-Bsymbolic-functions")
endif()
if(TARGET gambit_online AND NOT RBREW_QUEST_SPLIT_BENCHMARK AND NOT RBREW_QUEST_RUNTIME)
    target_link_libraries(Gambit PRIVATE gambit_online)
endif()
set_target_properties(Gambit PROPERTIES OUTPUT_NAME "${game_output}")
# Profile-guided optimization of the game library (clang): RBREW_PGO=generate builds instrumented code for
# training runs (runtime/pgo_dump.h); RBREW_PGO=<merged .profdata> optimizes with the collected profile.
set(RBREW_PGO "" CACHE STRING "Profile-guided optimization: empty, generate, or a .profdata path")
if(RBREW_PGO AND NOT MSVC)
    set(rbrew_pgo_targets gambit_generated gambit_runtime)
    if(RBREW_PGO STREQUAL "generate")
        foreach(target ${rbrew_pgo_targets})
            target_compile_options(${target} PRIVATE -fprofile-generate -fprofile-update=atomic)
        endforeach()
        target_compile_definitions(gambit_runtime PRIVATE RBREW_PGO_GENERATE=1)
        target_link_options(Gambit PRIVATE -fprofile-generate)
    else()
        foreach(target ${rbrew_pgo_targets})
            target_compile_options(${target} PRIVATE "-fprofile-use=${RBREW_PGO}" -Wno-profile-instr-out-of-date
                                                     -Wno-profile-instr-unprofiled -Wno-profile-instr-missing)
        endforeach()
    endif()
endif()
endif()
add_executable(cache_prepare tools/cache_prepare.cpp)
target_include_directories(cache_prepare PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(cache_prepare PRIVATE gambit_runtime)

option(RBREW_QUEST_PHASE0 "Build the dump-free Quest distribution probes" OFF)
if(RBREW_QUEST_PHASE0)
    if(NOT ANDROID OR NOT RBREW_OPENXR_INCLUDE_DIR)
        message(FATAL_ERROR "The Quest distribution probes require Android with OpenXR headers")
    endif()
    add_library(splatquest_phase0 SHARED android/phase0/probe.cpp)
    target_include_directories(splatquest_phase0 PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(splatquest_phase0 PRIVATE gambit_runtime log)

    add_library(splatquest_phase0_payload SHARED android/phase0/payload.cpp)
    target_link_libraries(splatquest_phase0_payload PRIVATE ${CMAKE_DL_LIBS} log)
    target_link_options(splatquest_phase0_payload PRIVATE "LINKER:-Bsymbolic-functions")
endif()
if(MSVC)
    target_compile_options(cache_prepare PRIVATE /utf-8)
endif()
if(TARGET Gambit)
    if(NOT RBREW_DIAGNOSTIC_RUNTIME)
        target_compile_definitions(Gambit PRIVATE RBREW_DISABLE_LOGGING)
    endif()
endif()

set(RBREW_TITLE_METADATA "" CACHE FILEPATH "Owned title meta.xml used for native MCP region profile")
if(RBREW_TITLE_METADATA)
    if(NOT EXISTS "${RBREW_TITLE_METADATA}")
        message(FATAL_ERROR "Configured RBREW_TITLE_METADATA does not exist")
    endif()
    set_source_files_properties(main.cpp PROPERTIES
        COMPILE_DEFINITIONS RBREW_TITLE_METADATA_PATH="${RBREW_TITLE_METADATA}")
endif()

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    if(TARGET Gambit)
        target_compile_options(Gambit PRIVATE "$<$<CONFIG:Debug>:-O0>" -fno-strict-aliasing)
    endif()
    # Android builds the runtime at -O3 (the render thread is the Quest's
    # bottleneck); a later -O2 here would override it.
    if(ANDROID)
        target_compile_options(gambit_runtime PRIVATE -O3)
    else()
        target_compile_options(gambit_runtime PRIVATE -O2)
    endif()
    if(HYPER_OPTIMIZE AND TARGET gambit_generated)
        target_compile_options(gambit_generated PRIVATE -O3)
        # MOVBE fuses each guest load/store + bswap into one instruction and
        # BMI2 replaces shift-by-register sequences; -march=native matches the
        # build machine (do not redistribute such a binary).
        if(NOT CMAKE_CROSSCOMPILING)
            target_compile_options(gambit_generated PRIVATE -march=native)
        endif()
        # GCC/Clang -flto on the generated corpus OOMs the linker (the parts
        # carry thousands of large functions); MSVC /GL+/LTCG is used there.
    endif()
    if(TARGET Gambit AND CMAKE_BUILD_TYPE STREQUAL "Release")
        # Symbols stay in the local binary: CPU profiling of the recompiled
        # corpus resolves Gambit_fn_* addresses (a release zip can strip them).
    endif()
endif()

if(TARGET Gambit)
    set_target_properties(Gambit PROPERTIES UNITY_BUILD OFF)
endif()

if(MSVC)
    # Keep large generated functions unoptimized in diagnostic builds, but
    # leave Release free to use its configuration's /O2 settings.
    if(TARGET Gambit)
        target_compile_options(Gambit PRIVATE "$<$<CONFIG:Debug>:/Od>" /bigobj /MP4)
        # Guest stores read a constant-initialized static TLS flag
        # (rebrewu_runtime.h); the executable needs no per-access TLS guard.
        target_compile_options(Gambit PRIVATE /Zc:tlsGuards-)
        target_link_options(Gambit PRIVATE "/MAP:$<TARGET_FILE_DIR:Gambit>/Splatoon.map")
        if(HYPER_OPTIMIZE)
            # gambit_generated is compiled with /GL; link the whole game with LTCG.
            target_link_options(Gambit PRIVATE /LTCG)
        endif()
    endif()
    target_compile_options(gambit_runtime PRIVATE /utf-8 /MP)
endif()

# Optimize host-runtime boundaries without recompiling the large generated
# guest sources with /GL. Consumers link the resulting runtime through LTCG.
# Keep precise floating-point semantics and the existing guest build flags.
option(RBREW_RUNTIME_IPO "Enable MSVC Release interprocedural optimization of the host runtime" ON)
if(RBREW_RUNTIME_IPO AND CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
    include(CheckIPOSupported)
    check_ipo_supported(RESULT RBREW_IPO_SUPPORTED OUTPUT RBREW_IPO_ERROR LANGUAGES CXX)
    if(RBREW_IPO_SUPPORTED)
        set_property(TARGET gambit_runtime PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
        set_property(TARGET cemu_shader PROPERTY INTERPROCEDURAL_OPTIMIZATION_RELEASE TRUE)
        target_link_options(gambit_runtime INTERFACE "$<$<CONFIG:Release>:/LTCG>")
    else()
        message(STATUS "Host runtime IPO unavailable: ${RBREW_IPO_ERROR}")
    endif()
endif()

option(RBREW_ENABLE_COVERAGE "Record original guest execution to RBREW_COVERAGE_FILE" OFF)
if(RBREW_ENABLE_COVERAGE)
    target_compile_definitions(gambit_runtime PUBLIC RBREW_ENABLE_COVERAGE)
endif()

option(RBREW_ENABLE_PPC_FALLBACK "Enable conservative hybrid prototype (runtime opt-in too)" OFF)
if(RBREW_ENABLE_PPC_FALLBACK)
    if(NOT TARGET Gambit)
        message(FATAL_ERROR "Hybrid diagnostics require a private generated game")
    endif()
    if(NOT EXISTS "${GAMBIT_GENERATED_DIR}/Gambit_ppc_image.cpp" OR
       NOT EXISTS "${GAMBIT_GENERATED_DIR}/Gambit_ppc_image.bin")
        message(FATAL_ERROR "Hybrid prototype requires regeneration with --emit-ppc-image")
    endif()
    target_sources(gambit_runtime PRIVATE runtime/rebrewu_ppc_interpreter.cpp
        runtime/rebrewu_ppc_hybrid.cpp)
    target_sources(Gambit PRIVATE "${GAMBIT_GENERATED_DIR}/Gambit_ppc_image.cpp")
    target_compile_definitions(gambit_runtime PUBLIC RBREW_ENABLE_PPC_FALLBACK)
    target_compile_definitions(Gambit PRIVATE GAMBIT_PPC_IMAGE_PATH="${GAMBIT_GENERATED_DIR}/Gambit_ppc_image.bin")
endif()

# Offline validation of the actual silent gameplay runtime; no guest code is linked.
option(RBREW_BUILD_TESTS "Build Nintendo-free native performance regression tests" OFF)
if(RBREW_BUILD_TESTS)
    enable_testing()
    add_executable(gambit_console_language_tests ../tests/test_console_language.cpp)
    target_include_directories(gambit_console_language_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME native_console_language COMMAND gambit_console_language_tests)
    add_executable(gambit_device_tests ../tests/test_vulkan_device.cpp)
    target_include_directories(gambit_device_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(gambit_device_tests PRIVATE Vulkan::Headers volk::volk)
    add_test(NAME vulkan_device_selection COMMAND gambit_device_tests)
    add_executable(gambit_texture_pack_tests ../tests/test_texture_pack.cpp)
    target_link_libraries(gambit_texture_pack_tests PRIVATE gambit_runtime)
    target_include_directories(gambit_texture_pack_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME native_texture_pack COMMAND gambit_texture_pack_tests)
    add_executable(gambit_nfp_tests ../tests/test_nn_nfp.cpp)
    target_link_libraries(gambit_nfp_tests PRIVATE gambit_runtime)
    target_include_directories(gambit_nfp_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME native_nn_nfp COMMAND gambit_nfp_tests)
    add_executable(gambit_camera_nan_guard_tests ../tests/test_camera_nan_guard.cpp)
    target_include_directories(gambit_camera_nan_guard_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME native_camera_nan_guard COMMAND gambit_camera_nan_guard_tests)
    add_executable(gambit_player_nan_guard_tests ../tests/test_player_nan_guard.cpp)
    target_include_directories(gambit_player_nan_guard_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME native_player_nan_guard COMMAND gambit_player_nan_guard_tests)
    add_executable(gambit_quit_confirm_tests ../tests/test_quit_confirmation.cpp)
    target_link_libraries(gambit_quit_confirm_tests PRIVATE gambit_runtime)
    target_include_directories(gambit_quit_confirm_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME native_quit_confirm COMMAND gambit_quit_confirm_tests)
    add_executable(gambit_mouse_camera_tests ../tests/test_mouse_camera.cpp)
    target_include_directories(gambit_mouse_camera_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME native_mouse_camera COMMAND gambit_mouse_camera_tests)
    add_executable(gambit_vr_body_tests ../tests/test_vr_body.cpp)
    target_include_directories(gambit_vr_body_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME native_vr_body COMMAND gambit_vr_body_tests)
    add_executable(gambit_xr_desktop_tests ../tests/test_xr_desktop.cpp)
    target_link_libraries(gambit_xr_desktop_tests PRIVATE gambit_runtime)
    target_include_directories(gambit_xr_desktop_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME native_xr_desktop COMMAND gambit_xr_desktop_tests)
    add_executable(gambit_draw_repeats_tests ../tests/test_draw_repeats.cpp)
    target_include_directories(gambit_draw_repeats_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME native_draw_repeats COMMAND gambit_draw_repeats_tests)
    add_executable(gambit_non_ieee_mode_tests ../tests/test_non_ieee_mode.cpp)
    target_link_libraries(gambit_non_ieee_mode_tests PRIVATE gambit_runtime)
    target_include_directories(gambit_non_ieee_mode_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME native_non_ieee_mode COMMAND gambit_non_ieee_mode_tests)
    add_executable(gambit_write_tracker_tests ../tests/test_write_tracker.cpp)
    target_link_libraries(gambit_write_tracker_tests PRIVATE gambit_runtime)
    target_include_directories(gambit_write_tracker_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME native_write_tracker COMMAND gambit_write_tracker_tests)
    add_library(gambit_test_mod MODULE ../tests/test_mod_plugin.cpp)
    target_include_directories(gambit_test_mod PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
    if(MINGW)
        target_link_options(gambit_test_mod PRIVATE -static)
    endif()
    add_executable(gambit_mod_api_tests ../tests/test_mod_api.cpp)
    target_link_libraries(gambit_mod_api_tests PRIVATE gambit_runtime)
    target_include_directories(gambit_mod_api_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/include
    )
    add_test(NAME mod_api COMMAND gambit_mod_api_tests $<TARGET_FILE:gambit_test_mod>)
    if(TARGET gambit_online_tests)
        add_test(NAME native_online COMMAND gambit_online_tests)
    endif()
    # Local developer tests/tools below are optional (not in the public tree).
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../tests/test_frame_pacing.cpp")
        add_executable(gambit_frame_pacing_tests ../tests/test_frame_pacing.cpp)
        target_include_directories(gambit_frame_pacing_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        add_test(NAME native_frame_pacing COMMAND gambit_frame_pacing_tests)
    endif()
    add_executable(gambit_texture_bench ../tests/test_texture_streaming.cpp)
    target_link_libraries(gambit_texture_bench PRIVATE gambit_runtime)
    target_include_directories(gambit_texture_bench PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    if(WIN32)
        target_link_libraries(gambit_texture_bench PRIVATE psapi)
    endif()
    foreach(case layouts uniforms textures edgecases)
        add_test(NAME streaming_${case} COMMAND gambit_texture_bench ${case})
        set_tests_properties(streaming_${case} PROPERTIES TIMEOUT 120)
    endforeach()
    add_executable(gambit_render_bench ../tests/test_render_performance.cpp)
    target_link_libraries(gambit_render_bench PRIVATE gambit_runtime)
    target_include_directories(gambit_render_bench PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    set(RBREW_ANDROID_PROBE_RECOMPILER "" CACHE FILEPATH "Host RebrewU executable for the Android diagnostic APK")
    if(ANDROID AND RBREW_ANDROID_PROBE_RECOMPILER)
        find_package(Python3 REQUIRED COMPONENTS Interpreter)
        set(probe_fixture "${CMAKE_CURRENT_SOURCE_DIR}/../tests/build_android_boot_fixture.py")
        set(probe_generated "${CMAKE_CURRENT_BINARY_DIR}/android-probe-generated")
        set(probe_sources "${probe_generated}/AndroidBootProbe.h" "${probe_generated}/AndroidBootProbe_part0000.cpp"
            "${probe_generated}/AndroidBootProbe_register.cpp")
        add_custom_command(OUTPUT ${probe_sources}
            COMMAND "${Python3_EXECUTABLE}" "${probe_fixture}" "${RBREW_ANDROID_PROBE_RECOMPILER}" "${probe_generated}"
            DEPENDS "${probe_fixture}" "${RBREW_ANDROID_PROBE_RECOMPILER}"
            COMMENT "Recompiling the authored Android PowerPC boot fixture" VERBATIM)
        add_library(gambit_android_boot_fixture STATIC ${probe_sources})
        target_include_directories(gambit_android_boot_fixture PUBLIC "${probe_generated}")
        target_compile_definitions(gambit_android_boot_fixture INTERFACE RBREW_ANDROID_BOOT_FIXTURE)
        target_link_libraries(gambit_android_boot_fixture PUBLIC gambit_runtime)
        target_link_libraries(gambit_render_bench PRIVATE gambit_android_boot_fixture)

        add_library(gambit_android_probe SHARED ../tests/test_render_performance.cpp)
        target_compile_definitions(gambit_android_probe PRIVATE RBREW_ANDROID_PRESENT_PROBE)
        target_include_directories(gambit_android_probe PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        target_link_libraries(gambit_android_probe PRIVATE gambit_android_boot_fixture log)
    endif()
    if(WIN32)
        target_link_libraries(gambit_render_bench PRIVATE psapi)
    endif()
    if(MSVC)
        # Same authored workloads with an opt-in main-thread sampler
        # (RBREW_BENCH_SAMPLE=1) and a PDB for function names. Not a test.
        add_executable(gambit_render_profile ../tests/test_render_performance.cpp)
        target_compile_definitions(gambit_render_profile PRIVATE RBREW_BENCH_SAMPLER=1)
        target_link_libraries(gambit_render_profile PRIVATE gambit_runtime psapi dbghelp)
        target_include_directories(gambit_render_profile PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        target_link_options(gambit_render_profile PRIVATE /DEBUG)
    endif()
    foreach(case fallback push churn contracts lifetime heavy heavy_push overdraw watch geometry packets plaza npc_1 npc_10 npc_25 npc_50 npc_100 npc_fallback_50 guest_hooks idle_lookaround present_capture)
        add_test(NAME render_${case} COMMAND gambit_render_bench ${case})
        set_tests_properties(render_${case} PROPERTIES TIMEOUT 120 SKIP_RETURN_CODE 77)
    endforeach()
    # Standalone authored workloads only; never links the generated game.
    add_executable(gambit_shader_bench ../tests/test_shader_performance.cpp)
    target_link_libraries(gambit_shader_bench PRIVATE gambit_runtime)
    target_include_directories(gambit_shader_bench PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    if(WIN32)
        target_link_libraries(gambit_shader_bench PRIVATE psapi)
    endif()
    foreach(case compiler translation scheduling engine gpu gpu_memory)
        add_test(NAME shader_${case} COMMAND gambit_shader_bench ${case})
        set_tests_properties(shader_${case} PROPERTIES TIMEOUT 120 SKIP_RETURN_CODE 77)
    endforeach()
    target_compile_definitions(gambit_runtime PRIVATE RBREW_ADVANCED_TESTS=1 RBREW_GX2_QUEUE_TESTS=1)
    add_executable(gambit_advanced_tests ../tests/test_advanced_performance.cpp)
    target_link_libraries(gambit_advanced_tests PRIVATE gambit_runtime)
    target_include_directories(gambit_advanced_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    foreach(case paired synchronization pipeline_lookup pipeline_gpu)
        add_test(NAME advanced_${case} COMMAND gambit_advanced_tests ${case})
        set_tests_properties(advanced_${case} PROPERTIES TIMEOUT 60)
    endforeach()
    # Guest-CPU character animation in recompiled form (authored code only).
    add_executable(gambit_guest_bench ../tests/test_guest_animation.cpp)
    target_link_libraries(gambit_guest_bench PRIVATE gambit_runtime)
    target_include_directories(gambit_guest_bench PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    if(HYPER_OPTIMIZE)
        target_compile_definitions(gambit_guest_bench PRIVATE RBREW_HYPER_OPTIMIZE=1)
    endif()
    if(MSVC)
        target_compile_options(gambit_guest_bench PRIVATE /Zc:tlsGuards-) # as the Gambit target
    endif()
    foreach(case npc_1 npc_10 npc_25 npc_50 npc_100 paired_equivalence psq_equivalence)
        add_test(NAME guest_${case} COMMAND gambit_guest_bench ${case})
        set_tests_properties(guest_${case} PROPERTIES TIMEOUT 120 SKIP_RETURN_CODE 77)
    endforeach()
    add_executable(gambit_memory_tests ../tests/test_vulkan_memory.cpp)
    target_link_libraries(gambit_memory_tests PRIVATE gambit_runtime)
    target_include_directories(gambit_memory_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    foreach(case policy allocator transfers)
        add_test(NAME memory_${case} COMMAND gambit_memory_tests ${case})
        set_tests_properties(memory_${case} PROPERTIES TIMEOUT 60 SKIP_RETURN_CODE 77)
    endforeach()
    add_test(NAME memory_transfers_serial COMMAND gambit_memory_tests transfers)
    set_tests_properties(memory_transfers_serial PROPERTIES ENVIRONMENT "RBREW_RENDER_SPLIT=0" TIMEOUT 60 SKIP_RETURN_CODE 77)
    add_executable(gambit_resolution_tests ../tests/test_render_resolution.cpp)
    add_executable(gambit_weather_tests ../tests/test_weather.cpp)
    target_link_libraries(gambit_weather_tests PRIVATE gambit_runtime)
    target_include_directories(gambit_weather_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME weather_math COMMAND gambit_weather_tests math)
    add_test(NAME weather_gpu COMMAND gambit_weather_tests gpu)
    set_tests_properties(weather_gpu PROPERTIES TIMEOUT 60 SKIP_RETURN_CODE 77)
    target_link_libraries(gambit_resolution_tests PRIVATE gambit_runtime)
    target_include_directories(gambit_resolution_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME native_display_resolution COMMAND gambit_resolution_tests)
    set_tests_properties(native_display_resolution PROPERTIES TIMEOUT 60 SKIP_RETURN_CODE 77)
    add_executable(gambit_performance_tests ../tests/test_runtime_performance.cpp)
    target_link_libraries(gambit_performance_tests PRIVATE gambit_runtime)
    target_include_directories(gambit_performance_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    if(MSVC)
        target_compile_options(gambit_performance_tests PRIVATE /utf-8)
    endif()
    foreach(case timing uploads textures queue queries detile compiler)
        add_test(NAME native_${case} COMMAND gambit_performance_tests ${case})
        set_tests_properties(native_${case} PROPERTIES TIMEOUT 30 SKIP_RETURN_CODE 77)
    endforeach()
    add_test(NAME native_frame_overlap COMMAND gambit_performance_tests frame_overlap)
    set_tests_properties(native_frame_overlap PROPERTIES ENVIRONMENT "RBREW_FRAME_OVERLAP=1" TIMEOUT 30)
    if(WIN32)
        # Small-CPU render-queue model; RBREW_BENCH_AFFINITY=3 for two CPUs.
        add_test(NAME native_contention COMMAND gambit_performance_tests contention)
        set_tests_properties(native_contention PROPERTIES TIMEOUT 60)
    endif()
    foreach(case uploads textures)
        add_test(NAME native_${case}_split COMMAND gambit_performance_tests ${case})
        set_tests_properties(native_${case}_split PROPERTIES ENVIRONMENT "RBREW_RENDER_SPLIT=1" TIMEOUT 30 SKIP_RETURN_CODE 77)
        add_test(NAME native_${case}_serial COMMAND gambit_performance_tests ${case})
        set_tests_properties(native_${case}_serial PROPERTIES ENVIRONMENT "RBREW_RENDER_SPLIT=0" TIMEOUT 30 SKIP_RETURN_CODE 77)
    endforeach()
    add_executable(gambit_efficiency_tests ../tests/test_runtime_efficiency.cpp)
    target_link_libraries(gambit_efficiency_tests PRIVATE gambit_runtime)
    target_include_directories(gambit_efficiency_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    if(MSVC)
        target_compile_options(gambit_efficiency_tests PRIVATE /utf-8)
    endif()
    foreach(case detile shader cache_io queue)
        add_test(NAME efficiency_${case} COMMAND gambit_efficiency_tests ${case})
        set_tests_properties(efficiency_${case} PROPERTIES TIMEOUT 180 SKIP_RETURN_CODE 77)
    endforeach()
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tools/splport_analyze.cpp")
        add_executable(splport_analyze tools/splport_analyze.cpp)
        target_link_libraries(splport_analyze PRIVATE gambit_runtime)
        target_include_directories(splport_analyze PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        if(MSVC)
            target_compile_options(splport_analyze PRIVATE /utf-8)
        endif()
    endif()
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../tests/test_compatibility.cpp")
        add_executable(gambit_compatibility_tests ../tests/test_compatibility.cpp)
        target_link_libraries(gambit_compatibility_tests PRIVATE gambit_runtime)
        target_include_directories(gambit_compatibility_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
        if(MSVC)
            target_compile_options(gambit_compatibility_tests PRIVATE /utf-8)
        endif()
        foreach(case hiz aux account network padscore)
            add_test(NAME compatibility_${case} COMMAND gambit_compatibility_tests ${case})
            set_tests_properties(compatibility_${case} PROPERTIES TIMEOUT 30)
        endforeach()
    endif()
endif()

# Online mode: network confinement policy and local identity (header-only, no guest code).
if(RBREW_BUILD_TESTS)
    add_executable(gambit_net_policy_tests ../tests/test_net_policy.cpp)
    target_include_directories(gambit_net_policy_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    add_test(NAME net_policy COMMAND gambit_net_policy_tests)
    add_executable(gambit_online_identity_tests ../tests/test_online_identity.cpp)
    target_include_directories(gambit_online_identity_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/runtime)
    if(WIN32)
        target_link_libraries(gambit_online_identity_tests PRIVATE bcrypt)
    endif()
    add_test(NAME online_identity COMMAND gambit_online_identity_tests)
    add_test(NAME online_native COMMAND gambit_online_tests)
endif()

# The developer test sources are not part of the public tree.
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../tests/gx2_replay.cpp")
    add_executable(gx2_replay_quiet EXCLUDE_FROM_ALL ../tests/gx2_replay.cpp)
    target_include_directories(gx2_replay_quiet PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/os/gx2)
    target_link_libraries(gx2_replay_quiet PRIVATE gambit_runtime)
    target_compile_definitions(gx2_replay_quiet PRIVATE RBREW_DISABLE_LOGGING)
endif()
# The cache-wide release /MAP names Gambit.map; give this tool its own map so
# building it never replaces the game's map (the last /MAP option wins).
if(MSVC AND TARGET gx2_replay_quiet)
    target_link_options(gx2_replay_quiet PRIVATE "/MAP:$<TARGET_FILE_DIR:gx2_replay_quiet>/gx2_replay_quiet.map")
endif()
