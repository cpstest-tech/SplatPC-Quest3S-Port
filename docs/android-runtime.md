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

On Android, draws wait for their shaders and pipelines by default so that a cold cache cannot drop a draw that populates a persistent texture. Background compilation and startup cache warm-up still run. Set `RBREW_ASYNC_SHADERS=1` for an A/B comparison with draw skipping on recurring targets. To spare the first session on the headset those compile stops, `scripts/quest-push-cache.sh <desktop vulkan_cache>` copies a desktop cache (translations, warm-up list and SPIR-V) to the app and merges the headset's own warm-up list into it. The driver's pipeline cache is saved 10 s after pipeline creation pauses and when the app goes to the background, since the system menu ends the app without a window close. In diagnostic builds, `RBREW_DRAW_REPORT=1` enables per-framebuffer draw counts at debug log level.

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

## VR

`VR=1 scripts/build-android-game-apk.sh /path/to/Gambit.rpx` builds `build/quest/splatoon-vr.apk`. It has the same package as the flat build, so saves and settings carry over, and installing one replaces the other. Its manifest (`android/game/AndroidManifest.vr.xml`) declares a Quest VR app and carries the `rbrew.vr` meta-data, which makes `SplatoonActivity` set `RBREW_XR=1`.

With `RBREW_XR=1`, `os/gx2/vk/gx2_xr` loads the OpenXR loader and creates the Vulkan instance and device through `XR_KHR_vulkan_enable2` on the headset's GPU. The session's frame loop (`xrWaitFrame`, `xrBeginFrame`, input, layers, `xrEndFrame`) runs on its own `xr-frame` thread at the display rate. The game is paced by its own vsync and never waits for the headset's frame timing: a guest frame that runs long is shown one display frame later instead of dropping the game to 40 FPS. The render thread only copies each guest frame into the swapchains: the screen, the wrist map at half rate and the gauge colours, all in one submission. Both threads hold `gx2vk::queue_mutex()` around anything that may use the shared queue. Every display frame the frame thread reads the controllers and applies the queued haptic pulses, and it places the wrist layers on that frame's hand poses. Any failure before the session is created falls back to flat presentation.

The session asks for the most the headset gives:

- **Clocks.** CPU and GPU at the boost level (`XR_EXT_performance_settings`). `RBREW_XR_PERF=sustained` asks for the level the headset can hold without heating up.
- **Scheduling.** The game thread, the render, recorder and translation threads and the frame thread are handed to the runtime (`XR_KHR_android_thread_settings`), which runs them on the fast cores.
- **Prediction.** Each pad read locates the head and hands at the moment that read's frame will reach the display (`XR_KHR_convert_timespec_time`). The frame thread measures that delay from the guest frames it shows. The aim then has no tracking lag, and the compositor's reprojection only corrects the error of the prediction.
- **Sharpening.** The theater screen and the wrist map are supersampled and sharpened by the compositor (`XR_FB_composition_layer_settings`).

The log line `extensions: refresh 1, performance 1, threads 1, timespec 1, layer settings 1` shows which of these the runtime accepted.

### Settings menu in the headset

Hold the left menu button (≡) for 0.6 s to open or close the settings menu; a tap stays + for the game. The menu is the same ImGui menu as on PC: `gx2vk` draws it into a 1024×1024 offscreen panel (`render_vr_menu`), and the frame thread shows it as a quad 0.8 m wide, 0.9 m in front of where you looked when it opened. Either hand points at it; the trigger clicks, the stick scrolls and a short vibration confirms each click. While it is open the game gets no buttons, but the head still looks around.

Its **VR** page holds the headset options. They apply at once and are kept in `vr.ini` next to `settings.ini` (`hooks/vr_options.h`, tested by `native_vr_body`). A set `RBREW_VR_*` / `RBREW_XR_*` variable still wins at start.

| Option | `vr.ini` key | Variable | Default |
|---|---|---|---|
| Theater mode (next start) | `theater` | `RBREW_VR_VIEW=theater` | off |
| Field of view | `fovy` | `RBREW_VR_FOVY` | 95° |
| Square view | `square_view` | `RBREW_VR_SQUARE_VIEW` | off |
| Your eye height | `user_eye` | `RBREW_VR_USER_EYE` | 1.6 m |
| Snap turn (0 = smooth) / smooth speed | `snap_turn` / `smooth_turn` | `RBREW_VR_SNAP_TURN` / `RBREW_VR_SMOOTH_TURN` | 30° / 120°/s |
| Lean distance | `lean` | `RBREW_VR_LEAN` | 0.4 m |
| Aim speed / smoothing / stick deadzone | `aim_gain` / `aim_smooth` / `deadzone` | `RBREW_VR_AIM_GAIN` / `RBREW_VR_AIM_SMOOTH` / `RBREW_VR_DEADZONE` | 0.85 / 1.5 Hz / 0.12 |
| Gestures, left-handed, weapon | `gestures`, `left_handed`, `weapon` | `RBREW_VR_GESTURES`, `RBREW_VR_LEFT_HANDED`, `RBREW_VR_WEAPON` | on, off, shooter |
| Refresh rate | `refresh` | `RBREW_XR_REFRESH` | 120 Hz |
| Maximum clocks | `boost` | `RBREW_XR_PERF=sustained` turns it off | on |
| Theater screen width / distance | `screen_width` / `screen_distance` | `RBREW_XR_SCREEN_WIDTH` / `RBREW_XR_SCREEN_DISTANCE` | 2.4 m / 2.2 m |

The page also has the render resolution of the Display page (after a restart).

**Square view.** The game normally renders 16:9 at the chosen vertical field of view: at 95° that is about 125° across, wider than the lenses, so a third of the pixels are never seen. With the square view the game's projection (`sead::PerspectiveProjection`, found by the same heap search as the field of view, aspect at +24) gets an aspect of 1. The same image then holds a 95°×95° view, and the projection layer stretches it back. The layer reads the aspect from the matrix the game built, so if the game ignores the change the picture still has the right shape, just without the gain. It is experimental and off by default.

### Online play on the Quest

The same community servers as on PC ([ONLINE.md](ONLINE.md)). In the headset menu, open **Online Account**, type a pseudo with the on-screen keyboard (pointer + trigger; *Type the server* switches it to the server field) and press **Connect & Save Tokens**. The friends page has the same keyboard. `settings.ini`, `online_identity.ini` and `online_session.ini` live in the app's game root. HTTPS uses Android's system certificate store (`/apex/com.android.conscrypt/cacerts`, else `/system/etc/security/cacerts`), since curl on Android has no CA bundle file.

### First person (default)

`hooks/vr_first_person` turns the game into a first-person game; `hooks/vr_body.h` holds the body logic, with no OpenXR or game memory, tested by `native_vr_body`.

- **View.** The game keeps its own behind-the-player camera, which decides where the character aims. The look-at camera hook replaces only the rendered view: at the character's position, at its eye height (the game camera's orbit focus), turned by the head and moved by the head's motion around the play centre. The world scale is the character's eye height over the player's (`RBREW_VR_USER_EYE`). The field of view is fixed (`RBREW_VR_FOVY`), so no scope zooms the whole view. The main camera is found by a heap search (`find_fov`); on Android it reads only the resident pages of the heap (`mincore`) and runs only in first person. The 120 FPS in-between frames are off in first person: the compositor already reprojects to the display rate. The TV image goes to a projection layer at the head pose it was rendered from, and the compositor reprojects it to the display rate. Both eyes see the same image: there is no stereo depth yet.
- **Aim.** Each pad read turns the game camera towards the weapon hand's pointer through the mouse aim hooks (`02661878`, `02662044`), by `RBREW_VR_AIM_GAIN` (0.85) of the error per frame. Looking and aiming are independent, and the shot follows the game's own rules. A One Euro filter on the pointer removes hand tremor when the hand is still and lets fast flicks through. `RBREW_VR_AIM_SMOOTH` sets its cutoff in Hz while still (1.5, 0 = off), and `RBREW_VR_AIM_BETA` sets how fast the cutoff opens with speed (6).
- **Triggers and sticks.** Triggers and grips press above 0.55 and release below 0.35, so a half-held trigger does not flicker. Sticks have a radial deadzone (`RBREW_VR_DEADZONE`, 0.12) rescaled to reach full tilt; smooth turning follows the square of the tilt.
- **Squid form.** Crouching (the head `RBREW_VR_CROUCH_ENTER` metres below the standing level, held for `RBREW_VR_CROUCH_DWELL` seconds) holds ZL. Standing up past `RBREW_VR_CROUCH_EXIT` lets it go at once. The standing level follows the head, so no calibration is needed; holding Y for half a second re-centres the view and the level. The off-hand trigger is the button alternative. In squid form the view drops close to the surface and keeps the head's horizon on walls.
- **Weapons** (`RBREW_VR_WEAPON`). `shooter`: the trigger. `roller`: the trigger, or the hand lowered `RBREW_VR_PAINT_DROP` metres below the standing head to roll, or an upward swing faster than `RBREW_VR_FLICK_SPEED` to flick. `brush`: the same, with swings in any direction. `charger` and `splatling`: hold the trigger to charge and release it to fire, with a vibration ramp over `RBREW_VR_CHARGE_SECONDS`. The game keeps its own fire rate, ink use and range.
- **Bombs.** The off-hand grip holds R and a bomb appears. Releasing the grip throws it along the hand's motion if the hand moved faster than `RBREW_VR_THROW_SPEED`, otherwise where the hand points. The game camera turns to the throw for 50 ms before R is released, whatever the frame rate. Power and range stay the game's own. The weapon-hand grip is a plain R.
- **Wrist map.** The GamePad image is a quad on the off-hand wrist, like a watch. It shows while its face turns to the eyes (`RBREW_VR_WRIST_VIEW`, the cosine) and hides when the arm drops. The weapon hand's pointer touches it with the trigger; the touch goes to the GamePad touch panel, and the trigger does not fire while it points at the map.
- **Moving and turning.** Left stick: walking. Right stick: 30 degree snap turns (`RBREW_VR_SNAP_TURN`, 0 = smooth at `RBREW_VR_SMOOTH_TURN` degrees per second). The head can lean `RBREW_VR_LEAN` metres from the play centre; walking further drags the centre along, so the head cannot go far into a wall.
- **Ink tank and special gauge.** Their addresses are not known for this version, so `player_update()` (after the local player's update, `0264FF04`) learns them while you play (`hooks/vr_game_probe.h`). It watches the floats of the player object and of the objects it points to. The ink tank is the field that falls while firing and refills in squid form; the special gauge rises while firing and holds still otherwise. Once found, the log prints the field (`ink tank at player 0x...`), and `RBREW_VR_INK_FIELD` / `RBREW_VR_SPECIAL_FIELD` skip the search on later runs. The ink level is a small gauge on the back of the weapon-hand wrist: white, amber below 30 %, red below 10 %. The ink tank itself is the character's own, on its back.
- **Haptics.** Shots, charging, the squid change, bomb spawn and throw, map touches, ink below 20 % (and an empty tank while the trigger is held), and the special becoming ready all vibrate. Enemy ink hits and the weapon bumping into walls have a `notify()` entry, but no game hook calls it yet.
- **Specials.** They take the generic controls: the weapon-hand stick click starts one, the weapon hand aims it (Inkzooka, Killer Wail), squid controls drive the Kraken and the bomb throw drives Bomb Rush. None has its own gesture yet.
- **Buttons only.** `RBREW_VR_GESTURES=0` turns off crouching, swings and throws, leaving the button alternatives. `RBREW_VR_LEFT_HANDED=1` swaps the hands.

| Touch (first person) | Game |
|---|---|
| Weapon-hand trigger | Fire (ZR), or touch the wrist map |
| Off-hand trigger, or crouch | Squid (ZL) |
| Off-hand grip (throw gesture), weapon-hand grip | Sub weapon (R) |
| Weapon-hand stick | Turn |
| Weapon-hand stick click | Special (R3) |
| Off-hand stick, its click | Move, L3 |
| A, B, X, Y | A, B, X, Y (hold Y: re-centre) |
| Left menu button | + |

Not done yet: stereo depth (multiview with an offset camera, or reprojection from depth), the character's arms following the controllers (IK), hiding the character's own head (`RBREW_VR_EYE_FORWARD` moves the view ahead of it), shots leaving from the weapon's barrel, telling the weapon class from the game, enemy hit and wall bump haptics, collision tests for the view, the special weapons' own controls and the ESC menu inside the headset. First person has not been run on a headset yet; the eye height, aim gain and wrist axes are the first things to check.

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
