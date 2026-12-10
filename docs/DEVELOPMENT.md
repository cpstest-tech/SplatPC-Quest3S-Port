# Development guide

How to build SplatQuest from source, run the tests and try changes on a headset. Read [Architecture](ARCHITECTURE.md) first for how the pieces fit together, and [Contributing](../CONTRIBUTING.md) for the rules every change follows.

- [Repository layout](#repository-layout)
- [The Builder](#the-builder)
- [Host tests](#host-tests)
- [The Android runtime and launcher](#the-android-runtime-and-launcher)
- [Developer APK](#developer-apk)
- [Measuring on the headset](#measuring-on-the-headset)
- [Continuous integration](#continuous-integration)
- [Environment variables](#environment-variables)

## Repository layout

| Folder | Contents |
|---|---|
| `Builder/` | SplatQuest Builder (Go 1.23, [Fyne](https://fyne.io)) |
| `recompiler/src/`, `recompiler/include/` | RebrewU, the static recompiler |
| `recompiler/port/` | The runtime (Cafe OS, GX2 → Vulkan renderer, VR, online) and the Android launcher |
| `recompiler/port/hooks/` | Game-specific changes and VR. Game changes go here or in a manifest patch |
| `recompiler/tests/` | Native, Java and Python tests |
| `Manifest/` | Game manifests, one per region and revision ([format](../Manifest/README.md)) |
| `scripts/` | Build, packaging, release and headset benchmark scripts |
| `docs/` | This documentation |

Never commit game files, generated C++ (`gambit_*` sources, `*_addrs.h`) or anything under `build/` and `Game/`. `.gitignore` covers them.

## The Builder

Requirements: Go 1.23 or later and a C compiler for cgo. On Linux also the OpenGL and X11 headers (`libgl1-mesa-dev xorg-dev` on Debian and Ubuntu); on Windows, MinGW-w64 `gcc`.

```bash
cd Builder
go test ./...
go build -o splatquest-builder .
./splatquest-builder        # the window
./splatquest-builder -check # the prerequisite report
```

Run from the repository, the Builder uses the sources there. With no `host-tools/rebrewu` it builds the recompiler first: CMake, Ninja, a C++ compiler and Python 3.12 or later, which `--install-deps` downloads into the user cache if the system has none.

The release packages embed the sources, a prebuilt `rebrewu` and the project's update key (`scripts/bundle-host-recompiler.sh`, `scripts/bundle_builder_assets.py`). A Builder built from source has no update key, so it cannot use a published release. Point it at a test distribution from CI instead: download the `splatquest-test-distribution` artifact of the Android CI run for the same commit, extract it, and set `SPLATQUEST_DIST_DIR` to that folder before starting the Builder. The test launcher is signed with a temporary key; keep using the same artifact on a test headset.

Packaging:

| System | Command | Output |
|---|---|---|
| Linux | `scripts/build-linux-builder.sh` then `scripts/test-linux-builder.sh` | `SplatQuest-Builder-x86_64.AppImage`. Build on Ubuntu 22.04 (glibc 2.35), as CI does: the script refuses newer glibc symbols |
| macOS | `scripts/build-macos-builder.sh` | `SplatQuest-Builder-macOS.dmg`, universal |
| Windows | see the `build-windows` job in `.github/workflows/release.yml` | `SplatQuest-Builder.exe` |

## Host tests

The runtime and recompiler tests run on a Linux desktop with a Vulkan driver (or Mesa's llvmpipe); no game is needed. The `Host tests (Linux)` workflow shows the full dependency setup; on a system with SDL2, glslang, volk and the Vulkan headers installed:

```bash
cmake -S recompiler/port -B build/linux-tests -G Ninja -DCMAKE_BUILD_TYPE=Release \
    -DRBREW_GRAPHICS_BACKEND=Vulkan -DRBREW_BUILD_GAME=OFF -DRBREW_BUILD_TESTS=ON
cmake --build build/linux-tests
ctest --test-dir build/linux-tests --output-on-failure
```

Python tests:

```bash
python3 recompiler/tools/test_revision_profile.py
python3 recompiler/tools/test_vulkan_dependencies.py
python3 -m unittest scripts.tests.test_update_scripts scripts.tests.test_manifest_bindiff \
    scripts.tests.test_plt_resolver tools.tests.test_integrity tools.tests.test_online_native
```

Vulkan layers installed on your system (for example frame-generation layers) can change timing-sensitive tests. If a test fails only on your machine, retry with `VK_LOADER_LAYERS_DISABLE='~implicit~'`.

## The Android runtime and launcher

On Linux x86-64 with the Android SDK, NDK 28.2.13676358, CMake 3.22.1, Platform 35, Build Tools 35.0.0 and JDK 17:

```bash
export ANDROID_SDK_ROOT="$HOME/Android/Sdk"
"$ANDROID_SDK_ROOT/cmdline-tools/latest/bin/sdkmanager" --sdk_root="$ANDROID_SDK_ROOT" \
    --install 'ndk;28.2.13676358' 'cmake;3.22.1' 'platforms;android-35' 'build-tools;35.0.0'
scripts/build-android-runtime.sh   # dependencies, runtime and native tests in build/quest
scripts/test-android-runtime.sh    # runs the native tests on a connected headset
```

The launcher and the signed update feed need an APK keystore and an Ed25519 key; the `Package the launcher` step of `.github/workflows/android.yml` shows how to make a throwaway pair for testing. [Android runtime](android-runtime.md) documents the runtime build, the diagnostic and probe APKs and the Android-specific renderer paths.

## Developer APK

For fast iteration, build the whole game as one debuggable APK from your own dump:

```bash
VR=1 scripts/build-android-game-apk.sh /path/to/your/dump/code/Gambit.rpx
adb install -r build/quest/splatoon-vr.apk
```

It replaces the launcher installed by the Builder (same package, different signing key): Android refuses the update until the existing app is uninstalled, and **uninstalling deletes its saves**. Back them up with the Builder first, and use the Builder's migration option to go back to the signed launcher. The developer APK accepts the `RBREW_*` switches from ADB and is meant for measurements, not for everyday play.

## Measuring on the headset

Performance work is measured, never estimated. The method, the noise level and every kept or rejected change are in the [performance log](perf-log.md).

- `scripts/quest-bench.sh` starts the game with a scripted input, waits in the plaza with warm shaders and records the game's frame CSV and the compositor statistics. `scripts/quest-bench-summary.py` summarises a run.
- `scripts/quest-ab.sh` compares settings or builds in alternating runs.
- `scripts/quest-awake.sh` keeps a headset lying on the desk awake and its clocks fixed.
- Enable the frame statistics with `adb shell setprop log.tag.SplatQuestPerf DEBUG`, then `adb logcat -s SplatQuestPerf:D`.

## Continuous integration

| Workflow | When | What |
|---|---|---|
| `builder-ci.yml` | Every push and pull request | Go tests; Linux AppImage, Windows EXE and macOS DMG; downloads and builds the recompiler from scratch in user space |
| `android.yml` | Every push and pull request | Android runtime and native tests; the Phase 0 probe APK; links a release runtime against an authored PowerPC fixture; packages the launcher and checks the signed feed format; then, on Windows and macOS, downloads the NDK and links the fixture game exactly as a player's Builder does |
| `linux.yml` | By hand | The full host test suite under llvmpipe |
| `release.yml` | Publishing a GitHub release | The signed release: see [Releasing](RELEASING.md) |

## Environment variables

Builder:

| Variable | Effect |
|---|---|
| `SPLATQUEST_DIST_DIR` | Use a local launcher and runtime SDK (a CI test distribution) instead of the release |
| `SPLATQUEST_UPDATE_URL` | Another HTTPS release feed |
| `SPLATQUEST_TOOLS_DIR` | Where the downloaded tools go (default: the user cache) |
| `SPLATQUEST_USERSPACE_ONLY=1` | Ignore system tools and use only downloaded ones |
| `ANDROID_SERIAL` | The headset to use when several devices are connected |
| `ANDROID_NDK_ROOT`, `ANDROID_SDK_ROOT` | Use an installed NDK 28.2.13676358 instead of downloading it |
| `SPLATQUEST_CI_QUEST_BUILD` | Tests only: the Android CI build folder for `TestQuestSDKLinksAuthoredGame` |

Runtime switches (`RBREW_*`) are documented next to the features they control, in [Android runtime](android-runtime.md) and [Performance](performance.md). Players change the options in the headset menu, which keeps them in `settings.ini` and `vr.ini`; the developer APK also accepts the `RBREW_*` variables from ADB.
