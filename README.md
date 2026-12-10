# Splatoon 1 🦑 VR for Meta Quest
[![contributions - welcome](https://img.shields.io/badge/contributions-welcome-blue)](/CODE_OF_CONDUCT.md "Go to contributions doc") [![Platform - Meta Quest](https://img.shields.io/badge/Platform-Meta_Quest-0467DF?logo=meta&logoColor=white)](https://www.meta.com/quest/ "Meta Quest") [![Licence - Mozilla Public License 2.0](https://img.shields.io/badge/Licence-Mozilla_Public_License_2.0-2ea44f)](/LICENSE.txt)

This project continues [ApfelTeeSaft's RebrewU](https://github.com/ApfelTeeSaft/RebrewU) and the [SplatPC PC port](https://github.com/PC-PORTERS/SplatPC-Splatoon-Native-PC-Port). Questions about the Quest version go to this repository's [issues](https://github.com/cpstest-tech/SplatPC-Quest3S-Port/issues), not to the PC port's team. Contributions are welcome as pull requests; please follow the [Code of Conduct](CODE_OF_CONDUCT.md).

An unofficial native **VR** port of **Splatoon (Wii U)** for **Meta Quest** headsets (developed on the Quest 3S), made by statically recompiling the game's code into a native ARM64 program, with a Vulkan renderer and OpenXR.

> **This project contains no Nintendo code, assets or game files.** You need your own copy of the game, dumped from your own Wii U. The game is built on your PC from your files and installed on your headset.

> ⚠️ **Work in progress.** Expect glitches, missing effects, stutter and crashes. If something goes wrong, please [open an issue](https://github.com/cpstest-tech/SplatPC-Quest3S-Port/issues) with your headset model and the log.

## Features

- **First person:** your head is the camera, the weapon hand aims and fires, crouching turns you into a squid, a real jump jumps, bombs are thrown with the off hand, the GamePad map sits on your wrist.
- **Theater mode:** the game on a big virtual screen, with head motion at the display rate.
- **Settings menu in the headset** (hold the left menu button): VR comfort and aiming options, render resolution, refresh rate, online account with an on-screen keyboard.
- **Online play** on the community server ([Online play and anti-cheat](docs/ONLINE.md), [what the server stores](docs/ONLINE.md#privacy), [Run your own server](docs/SERVER.md)).

Controls, options and the technical details are in the [Android runtime and VR guide](docs/android-runtime.md).

## Requirements

- **Headset:** Meta Quest 3S or Quest 3, in [developer mode](https://developers.meta.com/horizon/documentation/native/android/mobile-device-setup/).
- **Game:** your own dump of **Splatoon, European version: base game v16 + update 288** (folders `code`, `content`, `meta`). Other regions are not supported on the Quest. See [VersionDb](VersionDb.md).
- **Computer for installation:** Windows 10/11 (x64), Linux x86-64 with glibc 2.35 or later (such as Ubuntu 22.04 and Debian 12), or macOS (Intel and Apple Silicon), a USB data cable, and about 40 GB free during the build.

## Installation

1. Open SplatPC Builder from the [release for your computer](https://github.com/cpstest-tech/SplatPC-Quest3S-Port/releases). On macOS, move the app from the disk image to Applications. If Gatekeeper blocks the first launch, use **Open Anyway** under **System Settings → Privacy & Security**. On Windows, SmartScreen may warn about an unrecognized app because the Builder is not code-signed: choose **More info → Run anyway** after checking the file against `SHA256SUMS-BUILDER.txt`.
2. Select your European base game (v16) and update 288 folders, then choose the game language and player name.
3. Connect the headset while it is awake and accept the USB debugging prompt inside it. If the Builder cannot find the headset, check the cable and developer mode. [Meta's device setup guide](https://developers.meta.com/vr/documentation/native/android/mobile-device-setup/)
4. Choose **Install**. The Builder downloads the Android tools, recompiles your game, backs up the Quest saves and transfers the files.
5. In the headset, open **SplatPC** from **Apps → Unknown Sources** and choose **Play**.

The Linux AppImage supports X11 and Wayland with system OpenGL drivers. If FUSE is unavailable, run `./SplatPC-Builder-x86_64.AppImage --appimage-extract-and-run`. To use X11 in a Wayland session with XWayland enabled, run `FYNE_PLATFORM=x11 ./SplatPC-Builder-x86_64.AppImage`.

Use the [Quest 3S test checklist](docs/quest-distribution-plan.md#test-da-completare-su-quest-3s) to try CI builds and record results on the headset. The developer build remains available for testing from a private dump. It is a debuggable APK meant for development and measurements, not for everyday play: it replaces the launcher installed by the Builder, uses a local signing key, and accepts performance switches from ADB:

```bash
# Linux, with the Android SDK, NDK 28.2.13676358, CMake 3.22.1 and JDK 17 (see docs/android-runtime.md)
VR=1 scripts/build-android-game-apk.sh /path/to/your/dump/code/Gambit.rpx
adb install -r build/quest/splatoon-vr.apk
```

The plan for the installer and for automatic updates in the headset: [docs/quest-distribution-plan.md](docs/quest-distribution-plan.md) and [docs/quest-launcher-installer-design.md](docs/quest-launcher-installer-design.md).

### Updates & mods

The launcher can download compatible signed runtime updates. If it asks for a computer, open the matching SplatPC Builder release and choose **Update Quest**. The Builder copies changed game files and keeps a save backup in the selected output folder. The **Update-combinator** script (`scripts/update_combinator.py`) can merge dumps and resource mods by hand. [Update 288](docs/update-288.md)

After a USB interruption, reconnect your Quest and start the same installation again. The Builder repairs missing or damaged files and reuses the copies it can verify on the headset. **Export Quest ZIP** creates a personal archive containing the game data and recompiled code from your dump. Keep it private.

## Why this project is legal

This project follows the same approach as other recompilation and decompilation projects:

- **No Nintendo material is in this repository.** There is no game code, no generated code, no textures, models, sounds, fonts, keys or firmware. It contains only original source code (the recompiler and the runtime) and open-source libraries under their own licenses (see `LICENSES/`).
- **You supply the game.** The port only works with a copy that you dumped yourself from a console and a game you own. The setup refuses unknown files.
- **The conversion happens on your own PC.** The recompiled code is created locally from your dump and is never uploaded or shared by this project.
- **Interoperability.** The runtime re-implements the Wii U system services (Cafe OS) in original code, so your game runs natively on your headset. This is the same kind of interoperability work that emulators like Cemu do.

Do not share your game files or the generated `build` folder. This explanation is not legal advice, and laws differ between countries. Only use games you legally own.

## How the port works

```mermaid
graph LR

GAMEORIGINAL[Original game ROM] --> STATIC(Static Recompilation, fork of RebrewU in C++) --> TARGET[Native ARM64 build for the Quest]

CustomRuntime[Native Cafe OS runtime.] --> STATIC

Renderer[Custom Render, GX2 to Vulkan] --> STATIC

ShaderCache[Shader cache] --> Renderer

CemuShader[Cemu Shader converter] --> Renderer

CemuShader --> ShaderCache

```

## Credits and licenses

Built with RebrewU (static recompiler), a Latte shader decompiler adapted from [Cemu](https://github.com/cemu-project/Cemu) (MPL-2.0), SDL2, glslang, volk, Vulkan-Headers, OpenXR, zlib, curl, miniaudio and nlohmann/json. Automatic replacement fonts are Noto Sans JP/SC/KR/TC Medium by Adobe, distributed with Cemu under SIL OFL 1.1. License texts are in `LICENSES/` and next to their sources.

*Splatoon is a trademark of Nintendo. This project is not affiliated with or endorsed by Nintendo.*
