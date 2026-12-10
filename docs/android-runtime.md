# Android ARM64 runtime

Technical reference for contributors. Players will find the controls and options in [Controls and settings](PLAYING.md) and the installation in the [installation guide](INSTALL.md).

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

## Quest distribution feasibility

The Android CI artifact `splatquest-phase0` contains a signed arm64 APK targeting API 34. It uses the separate package `com.cpstest.splatquest.phase0` and runs without a game dump. Each CI runner creates a test signing key. If ADB reports a signature mismatch with a previous probe, uninstall `com.cpstest.splatquest.phase0` before installing the new artifact.

```bash
gh run download RUN_ID -n splatquest-phase0 -D build/quest/phase0
adb install -r build/quest/phase0/splatquest-phase0.apk
adb shell getprop ro.build.display.id
adb logcat -v threadtime -s SplatQuestPhase0:V SDL:V AndroidRuntime:E
```

In the headset library, open **SplatQuest tests** from Unknown Sources. The first launch prepares the external files directory. Keep logcat open while running the probes.

| Test | What to check on the headset | Expected log |
|---|---|---|
| 0 | The app opens as a 2D panel. **Start immersive test** opens an OpenXR session, shows a magenta panel for four seconds, and returns to the hub. | `HUB_READY`, `XR_START`, `XR_FRAME_READY` |
| 1 | **Test loading from internal storage** opens the read-only library staged under the app’s private `files/`. | `DLOPEN_PASS` |
| 2 | **Test SDL loading directly** launches the same library through `getMainSharedObject()`. The previous button also checks the alternative launcher path using `dlopen` and `SDL_main`. | `SDL_DIRECT_PASS` for direct, `SDL_LOADER_PASS` for the alternative |
| 2 | **Test Java loading the library** calls `System.load()` before SDL starts, as the distribution launcher does. | `JAVA_LOAD_PASS`, `SDL_JAVA_PASS` |
| 4 | Push the test file below, then select **Check file copied from PC** in the hub. | `EXTERNAL_PUSH_PASS` |

```bash
printf 'splatquest-phase0\n' > build/quest/phase0/phase0-marker.txt
adb push build/quest/phase0/phase0-marker.txt \
  /sdcard/Android/data/com.cpstest.splatquest.phase0/files/phase0-marker.txt
```

If the immersive button fails, try launching the VR activity directly to help diagnose the transition. A successful direct launch leaves test 0 pending until the hub can open it.

```bash
adb shell am start -a android.intent.action.MAIN -c com.oculus.intent.category.VR \
  -n com.cpstest.splatquest.phase0/.VrProbeActivity
```

### Game benchmarks for tests 3 and 4

Build both variants from the same private EUR v288 dump and commit in a private GitHub Actions environment with access to the dump. Keep the two APKs, the generated C++, and the dump private. Public Android CI checks the split link with authored PowerPC instructions.

```bash
VR=1 JOBS=4 scripts/build-android-game-apk.sh "$QUEST_RPX" build/quest
VR=1 QUEST_SPLIT_BENCHMARK=1 JOBS=4 scripts/build-android-game-apk.sh "$QUEST_RPX" build/quest
```

The outputs are `splatoon-vr.apk` and `splatoon-vr-split.apk`. Both variants have the development game package and share a signing key when built in the same directory. The split build keeps the generated code and SDL entry in `libSplatoon.so` and links it against `libsplatquest_bench_runtime.so`. This measures calls across the shared-library boundary with the existing game entry path.

For test 3, install with `adb install -r` and alternate the single-library and split builds, using the same game root and warmed caches. For test 4, keep the same build and alternate `GAME_ROOT=internal` and `GAME_ROOT=external`. Prepare identical copies of `content/`, `meta/`, `mlc01/`, `settings.ini`, `vr.ini` and warmed caches in each root before measuring. The external root is `/sdcard/Android/data/com.cpstest.splatquest/files/`. The benchmark reads and restores settings from the selected root.

```bash
RUNS=1 GAME_ROOT=internal scripts/quest-bench.sh mono-internal-r1
RUNS=1 GAME_ROOT=internal scripts/quest-bench.sh split-internal-r1
RUNS=1 GAME_ROOT=external scripts/quest-bench.sh mono-external-r1
```

Use the matching APK for each command. Repeat in alternating order at comparable temperatures and keep the headset still between runs. Record seconds to the playable plaza, guest FPS, p95 and p99 frame times, hitches over 50 ms, shader compilations and thermal status from each run. Both game comparisons require a Quest 3S and the private dump.

## Game APK and Quest performance

### Distribution build and installation

The signed launcher for `com.cpstest.splatquest` opens a Java panel that starts the SDL/OpenXR activity in a separate process. The APK includes Java, the OpenXR loader, `libc++_shared`, and the bundled runtime with SDL's Android native code. The running process loads one runtime and the game library compiled by the Builder. The runtime validates the game library's EUR v288 revision, ABI, and codegen identity before calling its registration and data callbacks. CMake computes the ABI from the headers that define the boundary. The codegen identity combines the generator sources and the selected manifest, so the value matches across host platforms.

The Builder hashes the existing game files on the headset, copies missing or changed files to staging, and switches them into place after the transfer. Reconnect and retry after a USB interruption. The Builder reuses staged files that still match and repairs unfinished installs. The launcher verifies the game library digest, copies it into private storage as a read-only file and acknowledges the import. The runtime reads `content/`, `meta/`, `mlc01/`, `settings.ini`, and `vr.ini` from the external game root. The Builder backs up saves under `quest-backups/` in its output folder. To replace a differently signed development APK, enable the migration option in the installer's advanced settings. The Builder reads and validates the private save archive before uninstalling.

```bash
# Terminal equivalent for an already merged EUR v288 dump
splatquest-builder --install-quest --game /path/to/merged-eur-v288
```

CI distributes the APK and a runtime SDK zip. The Builder checks that its bundled host recompiler's fingerprint matches the SDK. With a trusted CI test distribution and Builder from the same commit, set `SPLATQUEST_DIST_DIR` to the extracted artifact folder before starting the Builder. The test APK is signed with an ephemeral key. Use the same test artifact for repeat installs on a test device. The dedicated Phase 0 probe package can coexist with the game and test launcher.

### Runtime updates and rollback

The launcher reads `update.json` in the background. The feed's Ed25519 signature covers the runtime, launcher APK and SDK digests, version, launcher minimum, ABI and accepted codegen IDs. The Builder and launcher both verify the signature before downloading an artifact. The next launch tries the downloaded runtime only if it matches the installed game. Two launches without a rendered OpenXR frame trigger rollback to the previous compatible runtime or the bundled runtime. The runtime and hub show when a new game build or launcher needs the Builder.

Use the automatic update switch in the hub or the VR settings to control the check. The packaged launcher checks the latest stable release and uses its own tag's signed feed if GitHub returns 404. A compatible HTTPS feed can be selected with `quest_update_url` in `settings.ini`. The Builder can select another HTTPS release feed through `SPLATQUEST_UPDATE_URL`.

### Project signing

The release workflow expects `QUEST_APK_KEYSTORE_B64`, `QUEST_APK_KEYSTORE_PASSWORD`, `QUEST_APK_KEY_PASSWORD`, `QUEST_APK_KEY_ALIAS`, and `QUEST_UPDATE_KEY_PEM` in GitHub Secrets. The last secret is the Ed25519 private key in PEM format. The workflow derives its public key for the APK. Keep a project-controlled offline backup of both private keys. An APK signed by another key cannot update the existing install. Set the repository variable `QUEST_MIN_LAUNCHER_CODE` when a runtime release needs newer launcher code or native APK dependencies.

GitHub Releases is the primary distribution channel. Publishing a release starts the signed build and uploads its assets. Use a numeric `vMAJOR.MINOR.PATCH` tag and wait for the release workflow to finish before sharing the download. A sideloading listing such as SideQuest can point to the launcher.

### Development build

Run `scripts/build-android-game-apk.sh /path/to/Gambit.rpx` with the local game RPX and JDK 17. The output is `build/quest/splatoon.apk`, with app ID `com.cpstest.splatquest`.

New Android settings start at 960×540 with a 60 FPS target and adaptive plaza timing. Existing `settings.ini` choices apply on restart. The render resolution can be raised to 720p in Settings. The 120 FPS option uses the existing interpolation path and requests a matching Android surface refresh rate when available.

On Android, draws wait for their shaders and pipelines by default so that a cold cache cannot drop a draw that populates a persistent texture. Background compilation and startup cache warm-up still run. Set `RBREW_ASYNC_SHADERS=1` for an A/B comparison with draw skipping on recurring targets. To spare the first session on the headset those compile stops, `scripts/quest-push-cache.sh <desktop vulkan_cache>` copies a desktop cache (translations, warm-up list and SPIR-V) to the app and merges the headset's own warm-up list into it. The driver's pipeline cache is saved 10 s after pipeline creation pauses and when the app goes to the background, since the system menu ends the app without a window close. In diagnostic builds, `RBREW_DRAW_REPORT=1` enables per-framebuffer draw counts at debug log level.

The Vulkan presenter tracks the SDL drawable size independently of the swapchain image extent. Android can return `VK_SUBOPTIMAL_KHR` repeatedly with compositor rotation. The renderer checks for changes to the surface transform before rebuilding and waiting for the queue. The presentation probe checks that consecutive frames on a stable drawable keep using the same swapchain. [Android Vulkan implementation](https://android.googlesource.com/platform/frameworks/native/+/20dd0bf9318a30489fda8c92e440077649bc7b6e/vulkan/libvulkan/swapchain.cpp#2302)

To capture game FPS, p95 and p99 frame times, Vulkan presentation cadence and swapchain rebuilds, enable the tag before starting the game and sample during gameplay.

```bash
adb shell setprop log.tag.SplatQuestPerf DEBUG
adb logcat -s SplatQuestPerf:D
```

The `submit` figures measure Vulkan presentations accepted by Android. The `game` figures measure guest frame timing. Check 60 FPS first in the plaza and an active level after shaders have warmed up, then repeat at 120 FPS with interpolation enabled. The frame budgets are 16.67 ms and 8.33 ms respectively.

### Matched guest and compositor benchmark

Restart the APK in benchmark mode, enter the plaza or an active level, and give the shaders time to warm up. Keep the same position, view, graphics preset and render resolution for every run. The two CSVs cover the same interval on Android's monotonic clock.

```bash
adb shell am force-stop com.cpstest.splatquest
adb shell am start -n com.cpstest.splatquest/.SplatoonActivity --ez quest_benchmark true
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
| Periodic submission | Every 300 draws the render thread submits, so the GPU starts while the frame is still being recorded (Quest 3S plaza title: 34 to 41.9 FPS). Desktop keeps 200. | `RBREW_SUBMIT_EVERY_DRAWS=<n>` (0 = off) |
| Asynchronous submission | The Vulkan recording thread also resets, begins, ends and submits command buffers, so the render thread no longer waits for it at every submission (+3.4%, compositor stale frames −60%). | `RBREW_ASYNC_SUBMIT=0` |
| Stream-out publication | Exports read back at `GX2DrawDone` wait only for the submission that recorded them, not for an idle queue. | `RBREW_DRAWDONE_GPU_WAIT=1` (old full wait) |
| Frame overlap (on in the headset) | `GX2DrawDone` and the swap wait for the previous frame instead of the current one, so the game builds the next frame while the render thread finishes this one. Plaza on the Quest 3S: 22.6 to 25.2 FPS, and a full mission without glitches. A frame with pending stream-out exports turns it off for the session. Off by default on desktop. | `RBREW_FRAME_OVERLAP=0` / `=1` |

`scripts/quest-bench.sh <name> ["RBREW_X=…"]` measures without wearing the headset: it keeps the headset awake, drives the title into the playable plaza with an input script, and summarises the guest frame CSV and the VrApi log (see [perf-log.md](perf-log.md)). `scripts/quest-ab.sh` measures these switches on the headset. For each configuration it restarts the app with the switches passed as the `rbrew_env` intent extra (read only by debuggable builds; online, network and identity settings are ignored there, so another app cannot redirect the account), waits for Enter once you stand at the measuring spot, samples the log for 60 seconds and prints FPS, p95, p99 and the per-frame counters.

With `log.tag.SplatQuestPerf` at `DEBUG`, every two seconds the log also prints per presented frame the barriers, the clears folded into load ops or recorded separately, the write-tracking faults, and the total of pages that fell back to comparison. Under a native debugger the write-tracking faults appear as `SIGSEGV`: tell the debugger to pass them (`handle SIGSEGV nostop noprint pass` in GDB, `process handle -s false -p true SIGSEGV` in LLDB) or set `RBREW_WRITE_TRACK=0`.

The Android CI workflow cross-compiles the runtime and native tests for `arm64-v8a` with the pinned NDK. It also builds the runtime with logging compiled out, as in the APK. `build-android-game-apk.sh` regenerates the game's C++ whenever the recompiler binary, the manifests or the RPX change.

## VR

`VR=1 scripts/build-android-game-apk.sh /path/to/Gambit.rpx` builds `build/quest/splatoon-vr.apk`. It has the same package as the flat build, so saves and settings carry over, and installing one replaces the other. Its manifest (`android/game/AndroidManifest.vr.xml`) declares a Quest VR app and carries the `rbrew.vr` meta-data, which makes `SplatoonActivity` set `RBREW_XR=1`.

With `RBREW_XR=1`, OpenXR creates the Vulkan instance and device on the headset. The headset's frame thread runs `xrWaitFrame`, reads input, and submits layers at the display rate. The render thread copies completed guest images in one Vulkan submission. If a swapchain image is busy, the next guest frame retries it while the compositor uses the last released image. When the session resumes, input and presentation follow its new focus and visibility state.

The session asks for the most the headset gives:

- **Clocks.** CPU and GPU at the boost level (`XR_EXT_performance_settings`). `RBREW_XR_PERF=sustained` asks for the level the headset can hold without heating up.
- **Scheduling.** The game thread, the render, recorder and translation threads and the frame thread are handed to the runtime (`XR_KHR_android_thread_settings`), which runs them on the fast cores.
- **Tracking.** Each display frame samples controller input and predicted head and hand poses once. The guest uses the latest sample and the compositor reprojects the guest image from the pose used to render it.
- **Compositor filtering.** Supported headsets supersample and sharpen the theater screen and wrist map. In first person, the compositor can smooth edges with **Smooth jagged edges** and sharpen the image when spatial upscaling is off (`XR_FB_composition_layer_settings`). Headsets with `XR_META_automatic_layer_filter` can apply the first-person smoothing based on pixel density and GPU load.

The log line `extensions: refresh 1, performance 1, threads 1, layer settings 1` shows which of these the runtime accepted.

### Settings menu in the headset

Hold the left menu button (≡) for 0.6 s to open or close the settings menu; a tap stays + for the game. The menu is the same ImGui menu as on PC: `gx2vk` draws it into a 1024×1024 offscreen panel (`render_vr_menu`), and the frame thread shows it as a quad 0.8 m wide, 0.9 m in front of where you looked when it opened. Either hand points at it; the trigger clicks, the stick scrolls and a short vibration confirms each click. While it is open the game gets no buttons, but the head still looks around.

A blue ray from the pointing hand shows where it points, and a dot marks where it meets the panel.

Click both sticks together to open or close the **GamePad panel**: the GamePad screen, 0.9 m wide and 0.75 m in front of where you looked. The same pointer touches it, with the trigger as the touch. While it is open the triggers do not fire, and while the two clicks are held they do not reach the game.

Its **VR** page holds the headset options. They apply at once and are kept in `vr.ini` next to `settings.ini` (`hooks/vr_options.h`, tested by `native_vr_body`). A set `RBREW_VR_*` / `RBREW_XR_*` variable still wins at start.

| Option | `vr.ini` key | Variable | Default |
|---|---|---|---|
| Theater mode (next start) | `theater` | `RBREW_VR_VIEW=theater` | off |
| Field of view | `fovy` | `RBREW_VR_FOVY` | 95° |
| Square view | `square_view` | `RBREW_VR_SQUARE_VIEW` | on |
| Spatial upscaling | `upscale` | `RBREW_VR_UPSCALE` | on |
| Smooth jagged edges | `antialias` | `RBREW_VR_ANTIALIAS` | on |
| HUD follows your head smoothly | `hud_layer` | `RBREW_VR_HUD_LAYER` | on |
| Texture filtering (minimum anisotropy 1/2/4/8/16) | `anisotropy` | `RBREW_VR_ANISOTROPY` | 1 (as the game asks); 4x costs about 3–5% |
| Your eye height | `user_eye` | `RBREW_VR_USER_EYE` | 1.6 m |
| Snap turn (0 = smooth) / smooth speed | `snap_turn` / `smooth_turn` | `RBREW_VR_SNAP_TURN` / `RBREW_VR_SMOOTH_TURN` | 30° / 120°/s |
| Lean distance | `lean` | `RBREW_VR_LEAN` | 0.4 m |
| Squid distance from walls | `squid_clearance` | `RBREW_VR_SQUID_CLEARANCE` | 0.4 m |
| Aim speed / smoothing / stick deadzone | `aim_gain` / `aim_smooth` / `deadzone` | `RBREW_VR_AIM_GAIN` / `RBREW_VR_AIM_SMOOTH` / `RBREW_VR_DEADZONE` | 0.85 / 1.5 Hz / 0.12 |
| Gestures, left-handed, weapon | `gestures`, `left_handed`, `weapon` | `RBREW_VR_GESTURES`, `RBREW_VR_LEFT_HANDED`, `RBREW_VR_WEAPON` | on, off, shooter |
| Refresh rate | `refresh` | `RBREW_XR_REFRESH` | 120 Hz |
| Maximum clocks | `boost` | `RBREW_XR_PERF=sustained` turns it off | on |
| Theater screen width / distance | `screen_width` / `screen_distance` | `RBREW_XR_SCREEN_WIDTH` / `RBREW_XR_SCREEN_DISTANCE` | 2.4 m / 2.2 m |

The page also has the render resolution of the Display page (after a restart).

**Square view.** The Android 540p preset gives first person a 720×720 render target with the same pixel count as 960×540. The 720p preset becomes 960×960. The square frustum uses more pixels in the area the lenses show. Field of view and aspect changes apply to the camera immediately. The target dimensions are chosen at startup. The game's TV HUD is fitted inside the central view after the scene composite, with its original proportions.

**HUD layer.** The HUD is not left in the projection layer, where reprojection would hold it in the world until the next guest frame and make it trail the head at the game's frame rate. Before the frame's first HUD draw, `os/gx2/gx2_vr_hud` copies the TV image, which is the scene without the HUD. At scan-out, the headset receives that copy as the projection layer. A Vulkan pass (`gx2vk::HudExtract`) compares it with the finished frame over the central HUD rectangle. Changed pixels keep their colour, unchanged ones become transparent, and the result is a quad in the `VIEW` space 1.5 m ahead. It covers the same angles as in the projection and the compositor draws it at the display rate. Translucent HUD panels carry the scene behind them as it was at render time. **HUD follows your head smoothly** off puts the HUD back in the projection layer.

**Spatial upscaling.** A single Vulkan pass scales and sharpens the finished image for OpenXR. It produces 1080×1080 from the default 720×720 render target and leaves the game's 3D rendering cost tied to the selected render preset. The upscale reaches up to 1.5× per axis and respects the headset and GPU limits. **Smooth jagged edges** reuses the filter's samples to soften high-contrast diagonals and also requests first-person compositor smoothing, which works with either upscaling setting on supported headsets. Both controls apply live on the **VR** page.

### Online play on the Quest

The same community servers as on PC ([ONLINE.md](ONLINE.md)). In the headset menu, open **Online Account**, type a pseudo with the on-screen keyboard (pointer + trigger; *Type the server* switches it to the server field) and press **Connect & Save Tokens**. The friends page has the same keyboard. `settings.ini`, `online_identity.ini` and `online_session.ini` live in the app's game root. HTTPS uses Android's system certificate store (`/apex/com.android.conscrypt/cacerts`, else `/system/etc/security/cacerts`), since curl on Android has no CA bundle file.

### First person (default)

`hooks/vr_first_person` turns the game into a first-person game; `hooks/vr_body.h` holds the body logic, with no OpenXR or game memory, tested by `native_vr_body`.

- **View.** The v16 player-camera update identifies the local player's camera, and the look-at hook builds the rendered view from the headset at the character's eye height. The compositor uses the same pose and field of view for reprojection. First person stays active in the current scene through tracking gaps and slow guest frames. The title and loading screens can use the virtual screen. Frames rendered more than 3 frames after the last head-camera update use the same screen. These include the results after an online match, cutscenes, and any other camera. The screen appears ahead of where the head was looking at that moment. The headset displays the same image to both eyes.
- **Aim.** Point the weapon hand and pull its trigger. The game applies that hand's yaw and pitch via the camera's aim hooks. The white dot follows the game's aim in the headset. The One Euro filter calms hand tremor. `RBREW_VR_AIM_SMOOTH` sets its cutoff in Hz while still (1.5, 0 = off), and `RBREW_VR_AIM_BETA` controls its response to faster motion (6).
- **Triggers and sticks.** Triggers and grips press above 0.55 and release below 0.35, so a half-held trigger does not flicker. Sticks have a radial deadzone (`RBREW_VR_DEADZONE`, 0.12) rescaled to reach full tilt; smooth turning follows the square of the tilt.
- **Squid form.** Crouching (the head `RBREW_VR_CROUCH_ENTER` metres below the standing level, 0.19, held for `RBREW_VR_CROUCH_DWELL` seconds) holds ZL. A slight knee bend is enough; there is no need to squat. Standing up past `RBREW_VR_CROUCH_EXIT` (0.12) lets it go at once. The VR page sets the depth (Crouch depth). The standing level follows the head, so no calibration is needed; holding Y for half a second re-centres the view and the level. The off-hand trigger is the button alternative. In squid form the view drops close to the surface and keeps the head's horizon on walls. It also stops leaning and moves `RBREW_VR_SQUID_CLEARANCE` metres (0.4) horizontally toward the game's own camera, at most half the distance to it. That camera stays on the open side of the surface, so a squid climbing a wall does not see through it.
- **Jump.** Jumping for real presses B once: the head rises `RBREW_VR_JUMP_RISE` metres (0.05) above the standing level faster than `RBREW_VR_JUMP_SPEED` (0.8 m/s). Rising slowly onto the toes does not count. The standing level only rises once the head stays still above it for a quarter of a second, so the top of a jump does not move it and the landing is not a crouch. `RBREW_VR_JUMP=0` (Jump when you jump on the VR page) turns it off; B stays a button.
- **Weapons** (`RBREW_VR_WEAPON`). `shooter`: the trigger. `roller`: the trigger, or the hand lowered `RBREW_VR_PAINT_DROP` metres below the standing head to roll, or an upward swing faster than `RBREW_VR_FLICK_SPEED` to flick. `brush`: the same, with swings in any direction. `charger` and `splatling`: hold the trigger to charge and release it to fire, with a vibration ramp over `RBREW_VR_CHARGE_SECONDS`. The game keeps its own fire rate, ink use and range.
- **Bombs.** The off-hand grip holds R and a bomb appears. Releasing the grip throws it along the hand's motion if the hand moved faster than `RBREW_VR_THROW_SPEED`, otherwise where the hand points. The game camera turns to the throw for 50 ms before R is released, whatever the frame rate. Power and range stay the game's own. The weapon-hand grip is a plain R.
- **Wrist map.** The GamePad image is a quad on the off-hand wrist, like a watch. It shows while its face turns to the eyes (`RBREW_VR_WRIST_VIEW`, the cosine) and hides when the arm drops. A trigger press that begins on the map touches the GamePad until release. A press that begins away from the map fires the weapon.
- **Moving and turning.** Off-hand stick: walking relative to your head. Weapon-hand stick: 30 degree snap turns (`RBREW_VR_SNAP_TURN`, 0 = smooth at `RBREW_VR_SMOOTH_TURN` degrees per second). The head can lean `RBREW_VR_LEAN` metres from the play centre; walking further drags the centre along, so the head cannot go far into a wall.
- **Ink tank and special gauge.** Their addresses are not known for this version, so `player_update()` (after the local camera update on v16 or the local player update on v288) learns them while you play (`hooks/vr_game_probe.h`). It watches the floats of the player object and of the objects it points to. The ink tank is the field that falls while firing and refills in squid form; the special gauge rises while firing and holds still otherwise. Once found, the log prints the field (`ink tank at player 0x...`), and `RBREW_VR_INK_FIELD` / `RBREW_VR_SPECIAL_FIELD` skip the search on later runs. The ink level is a small gauge on the back of the weapon-hand wrist: white, amber below 30 %, red below 10 %. The ink tank itself is the character's own, on its back.
- **Haptics.** Shots, charging, the squid change, bomb spawn and throw, map touches, ink below 20 % (and an empty tank while the trigger is held), and the special becoming ready all vibrate. Enemy ink hits and the weapon bumping into walls have a `notify()` entry, but no game hook calls it yet.
- **Specials.** They take the generic controls: the weapon-hand stick click starts one, the weapon hand aims it (Inkzooka, Killer Wail), squid controls drive the Kraken and the bomb throw drives Bomb Rush. None has its own gesture yet.
- **Buttons only.** `RBREW_VR_GESTURES=0` turns off crouching, jumping, swings and throws, leaving the button alternatives. `RBREW_VR_LEFT_HANDED=1` swaps the hands.

| Touch (first person) | Game |
|---|---|
| Weapon-hand trigger | Fire (ZR), or touch the wrist map |
| Off-hand trigger, or crouch | Squid (ZL) |
| Off-hand grip (throw gesture), weapon-hand grip | Sub weapon (R) |
| Weapon-hand stick | Turn |
| Weapon-hand stick click | Special (R3) |
| Off-hand stick, its click | Move, L3 |
| A, B, X, Y | A, B, X, Y (hold Y: re-centre) |
| A real jump | Jump (B) |
| Left menu button | + |

Not done yet: stereo depth (multiview with an offset camera, or reprojection from depth), the character's arms following the controllers (IK), hiding the character's own model (`RBREW_VR_EYE_FORWARD`, 0.35 m, moves the view ahead of it), shots leaving from the weapon's barrel, telling the weapon class from the game, enemy hit and wall bump haptics, collision tests for the view, and per-weapon special controls.

### Theater mode

`RBREW_VR_VIEW=theater`: every guest TV frame is copied byte for byte into an sRGB swapchain image and shown as a quad layer in the `LOCAL` space. The compositor draws it, so head motion stays at the display rate whatever the game's frame rate.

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
