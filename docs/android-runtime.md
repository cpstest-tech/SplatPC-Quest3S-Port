# Android ARM64 runtime

The Android target builds the existing native runtime and its synthetic test programs with NDK Clang. It uses a small authored PowerPC program and no title dump. The shell executables exercise the GX2 Vulkan backend offscreen. The diagnostic APK runs the recompiled program and presents a Vulkan test frame on an Android app surface.

## Build and run

On Linux x86-64, use Android command-line tools, platform-tools, JDK 17 for `sdkmanager`, Ninja, Python 3.12 or later, cURL, tar, and unzip. Install the pinned NDK and CMake in your existing Android SDK.

```bash
export ANDROID_SDK_ROOT="$HOME/Android/Sdk"
"$ANDROID_SDK_ROOT/cmdline-tools/latest/bin/sdkmanager" \
  --sdk_root="$ANDROID_SDK_ROOT" --install 'ndk;28.2.13676358' 'cmake;3.22.1'
scripts/build-android-runtime.sh
scripts/test-android-runtime.sh
```

The build targets API 29 and defaults to `build/quest`. Both scripts take an alternate output directory as their first argument. The build downloads and checks the dependency archives, then cross-compiles them for `arm64-v8a`. Use `JOBS` to set the parallel build limit and `ANDROID_SERIAL` to select the headset if several ADB devices are connected. The test script removes its temporary device directory on exit.

## Diagnostic APK

Install SDK Platform 35 and Build Tools 35.0.0. Set `JAVA_HOME` to a JDK 17 installation and have `zip` on your `PATH`.

```bash
"$ANDROID_SDK_ROOT/cmdline-tools/latest/bin/sdkmanager" \
  --sdk_root="$ANDROID_SDK_ROOT" --install 'platforms;android-35' 'build-tools;35.0.0'
scripts/build-android-probe-apk.sh
scripts/test-android-probe-apk.sh
```

The build produces `build/quest/runtime-probe.apk` with a local debug signature. The test script installs and launches `RebrewU Vulkan Test` through ADB and reads its result from logcat. Wear the headset and close any system dialogs before running it. The app checks the recompiled entry point, the presented pixels, and the overlay before closing.

The APK build runs the host RebrewU CLI on a generated RPX containing eight authored PowerPC instructions. NDK Clang builds the emitted C++ for `arm64-v8a`. The Android test registers the generated entry point and calls it through the runtime dispatcher. Two inputs exercise both sides of a branch and check the return register, big-endian memory writes, and preservation of the output on failure.

## Game APK and Quest performance

Run `scripts/build-android-game-apk.sh /path/to/Gambit.rpx` with the local game RPX and JDK 17. The output is `build/quest/splatoon.apk`, with app ID `org.rebrewu.splatoon`.

New Android settings start at 960×540 with a 60 FPS target and adaptive plaza timing. Existing `settings.ini` choices apply on restart. The render resolution can be raised to 720p in Settings. The 120 FPS option uses the existing interpolation path and requests a matching Android surface refresh rate when available.

On Android, draws wait for their shaders and pipelines by default so that a cold cache cannot drop a draw that populates a persistent texture. Background compilation and startup cache warm-up still run. Set `RBREW_ASYNC_SHADERS=1` for an A/B comparison with draw skipping on recurring targets. In diagnostic builds, `RBREW_DRAW_REPORT=1` enables per-framebuffer draw counts at debug log level.

The Vulkan presenter tracks the SDL drawable size independently of the swapchain image extent. Android can return `VK_SUBOPTIMAL_KHR` repeatedly with compositor rotation. The renderer checks for changes to the surface transform before rebuilding and waiting for the queue. The presentation probe checks that consecutive frames on a stable drawable keep using the same swapchain. [Android Vulkan implementation](https://android.googlesource.com/platform/frameworks/native/+/20dd0bf9318a30489fda8c92e440077649bc7b6e/vulkan/libvulkan/swapchain.cpp#2302)

To capture game FPS, p95 and p99 frame times, Vulkan presentation cadence and swapchain rebuilds, enable the tag before starting the game and sample during gameplay.

```bash
adb shell setprop log.tag.SplatPCPerf DEBUG
adb logcat -s SplatPCPerf:D
```

The `submit` figures measure Vulkan presentations accepted by Android. The `game` figures measure guest frame timing. Check 60 FPS first in the plaza and an active level after shaders have warmed up, then repeat at 120 FPS with interpolation enabled. The frame budgets are 16.67 ms and 8.33 ms respectively.

### Matched guest and compositor benchmark

Restart the APK in benchmark mode, enter the plaza or an active level, and give the shaders time to warm up. Keep the same position, view, graphics preset and render resolution for every run. The two CSVs cover the same interval on Android's monotonic clock.

```bash
adb shell am force-stop org.rebrewu.splatoon
adb shell am start -n org.rebrewu.splatoon/.SplatoonActivity --ez quest_benchmark true
# After shaders warm up
python3 recompiler/tools/measure_quest_surface.py build/quest/surface.csv --seconds 60 \
  --guest-output build/quest/game.csv
```

For a second run with Vulkan command recording on one thread, add
`--ez quest_serial_vulkan true` to the launch command and use separate CSV paths.
Compare guest FPS and P95/P99 alongside actual presentations. Benchmark
launches replace the private guest trace and stop recording after frame 36,000.
The game does not need a `wrap.sh` script for this capture.

## Tile-GPU and Android-specific paths

These defaults target the Quest's Adreno GPU and its few large CPU cores. Each has a switch for A/B measurements.

| Path | What it does | Switch |
|---|---|---|
| Guest write tracking | Linux and Android have no `MEM_WRITE_WATCH`, so the renderer used to hash textures, vertex and index buffers and compare uniform blocks on every reuse. `runtime/guest_write_tracker` write-protects only the pages of ranges of 4 KiB or more that the renderer asks about. The first CPU write to such a page faults once; the next query reports it and protects it again. Pages written at every query (uniforms, dynamic meshes) stop being protected after six rounds and fall back to content comparison. File reads and socket receives open their destination pages before the system call. | `RBREW_WRITE_TRACK=0`, `RBREW_WRITE_TRACK_MIN=<bytes>`, `RBREW_WRITE_TRACK_HOT=<rounds>` |
| Deferred clears | Whole-image clears become `VK_ATTACHMENT_LOAD_OP_CLEAR` of the next rendering instance that attaches the image instead of a transfer clear between two instances. That transfer clear forces a full attachment store and reload on a tiler. Any other command that may use the image runs pending clears first. | `RBREW_DEFERRED_CLEARS=0` |
| Thread roles | The game, render, Vulkan recorder and shader translator threads run at `THREAD_PRIORITY_URGENT_DISPLAY` and share one ADPF session. Before, only the game thread was in the session. Background shader compilers run at nice 10. | `RBREW_THREAD_ROLES=0`, `RBREW_ANDROID_PERFORMANCE_HINT=0` |
| Build flags | The runtime is built at `-O3` with `-march=armv8.2-a+rcpc+dotprod`. A later `-O2` used to override it. | — |

| Command pools | Each command buffer has its own transient pool, reset as a whole instead of resetting single command buffers. Single resets are the slow path on mobile drivers. | `RBREW_COMMAND_POOL_RESET=0` |

`scripts/quest-ab.sh` measures these switches on the headset. For each configuration it restarts the app with the switches passed as the `rbrew_env` intent extra, waits for Enter once you stand at the measuring spot, samples the log for 60 seconds and prints FPS, p95, p99 and the per-frame counters.

With `log.tag.SplatPCPerf` at `DEBUG`, every two seconds the log also prints per presented frame the barriers, the clears folded into load ops or recorded separately, the write-tracking faults, and the total of pages that fell back to comparison. Under a native debugger the write-tracking faults appear as `SIGSEGV`: tell the debugger to pass them (`handle SIGSEGV nostop noprint pass` in GDB, `process handle -s false -p true SIGSEGV` in LLDB) or set `RBREW_WRITE_TRACK=0`.

The Android CI workflow cross-compiles the runtime and native tests for `arm64-v8a` with the pinned NDK. It also builds the runtime with logging compiled out, as in the APK. `build-android-game-apk.sh` regenerates the game's C++ whenever the recompiler binary, the manifests or the RPX change.

## VR (theater mode)

`VR=1 scripts/build-android-game-apk.sh /path/to/Gambit.rpx` builds `build/quest/splatoon-vr.apk`. It has the same package as the flat build, so saves and settings carry over, and installing one replaces the other. Its manifest (`android/game/AndroidManifest.vr.xml`) declares a Quest VR app and carries the `rbrew.vr` meta-data, which makes `SplatoonActivity` set `RBREW_XR=1`.

With `RBREW_XR=1`, `os/gx2/vk/gx2_xr` loads the OpenXR loader and creates the Vulkan instance and device through `XR_KHR_vulkan_enable2` on the headset's GPU. The OpenXR session runs on the render thread, the only thread that submits to the shared queue. Every guest TV frame is copied byte for byte into an sRGB swapchain image and shown as a quad layer in the `LOCAL` space. The compositor draws it, so head motion stays at the display rate whatever the game's frame rate. Any failure before the session is created falls back to flat presentation.

| Setting | Default | Meaning |
|---|---|---|
| `RBREW_XR_SCREEN_DISTANCE` | 2.2 | Screen distance in metres, at the starting eye height |
| `RBREW_XR_SCREEN_WIDTH` | 2.4 | Screen width in metres; the height follows the image |
| `RBREW_XR_REFRESH` | 120 | Highest display refresh rate requested (`XR_FB_display_refresh_rate`) |

The Touch controllers drive the GamePad alongside any other controller.

| Touch | GamePad |
|---|---|
| A, B (right), X, Y (left) | A, B, X, Y |
| Left and right trigger | ZL, ZR |
| Left and right grip | L, R |
| Left menu button | + |
| Thumbsticks and their clicks | Sticks, L3 and R3 |

The OpenXR headers and the arm64 loader come from the pinned Khronos package `org.khronos.openxr:openxr_loader_for_android:1.1.65`, fetched and checksum-verified by `build-android-runtime.sh`. The runtime is built with `RBREW_OPENXR_INCLUDE_DIR`; without it the module compiles to stubs.

Not done yet: stereo rendering (multiview with an offset camera, or reprojection from depth), the ESC menu and overlays inside the headset, head-driven gyro aiming and Application SpaceWarp. Theater mode has not been run on a headset yet.

## Architecture and remaining work

- The Linux host recompiler loads and relocates Wii U RPX/RPL images and emits C++. The Android test build links `gambit_runtime`, the library implementing memory, threads, files, audio, input, and GX2 services. The generated-C++ game target is disabled in this build.
- The GX2 backend translates guest drawing commands to Vulkan and can initialize without a window. ARM64 reuses the existing spin-wait helper and uses NEON to reverse bytes in 16- and 32-bit index uploads. The x86 build retains SSSE3 dispatch. The geometry test checks unaligned inputs, vector blocks, scalar tails, and destination bounds.
- The Quest 3S driver exposes Vulkan 1.3.295, BC texture compression, geometry shaders, and multiview. The APK uses SDLActivity and the same GX2 Vulkan swapchain path as the desktop present test. App-private game data, saves, caches, audio, and suspend/resume with an active session remain unverified.
- GX2 display pacing currently uses a virtual vblank. The plaza can use two vblanks per simulation step, and the desktop port has a separate adaptive patch. Keep the simulation clock independent of headset presentation and verify the actual update rate per scene before changing it.
- The existing desktop camera hooks expose camera data and the VPAD layer handles input. Head tracking, stereo view submission, and semantic gameplay controls require further integration.

## Quest 3S smoke test

Measured on the physical Quest 3S over USB on 2026-12-02, with Android API 34 and Adreno 740. The Vulkan validation layer was unavailable. The raw local output is in `build/quest/quest-3s-smoke.log`.

| Test | Result |
|---|---|
| PowerPC paired-single | 11,008 bit-exact cases passed |
| Quantized paired loads and stores | Bit-exact comparison passed |
| Vulkan allocation and pooling | Allocation policy, recovery, and synchronization passed |
| Texture transfers | 32 exact image round trips and one exact mapped 4,096-byte transfer |
| GX2 geometry | Index conversion passed. 20,000 vertex plan operations in 2.04 ms |
| GX2 offscreen draw stress | 16,384 draw operations in 25.84 ms. Recording batch median 1.53 ms and p95 1.82 ms. All 4,096 checked pixels matched |
| Android APK presentation | ADB install and launch passed. The swapchain, pixel readback, and overlay checks passed in the foreground Android activity |
| Android PowerPC boot | The authored RPX was recompiled on Linux. Both execution paths passed on the headset from the ADB shell and inside the foreground Android activity |

The timing values are from a single synthetic run. Gameplay frame times, p99, display refresh, and sustained thermal performance remain unmeasured. The APK test log is in `build/quest/quest-3s-apk.log`. The Linux desktop runtime also passed the selected regression tests for quantized paired operations, memory, rendering, and windowed presentation.
