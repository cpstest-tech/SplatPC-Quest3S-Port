# Splatoon 1 🦑 VR for Meta Quest
[![contributions - welcome](https://img.shields.io/badge/contributions-welcome-blue)](/CODE_OF_CONDUCT.md "Go to contributions doc") [![Platform - Meta Quest](https://img.shields.io/badge/Platform-Meta_Quest-0467DF?logo=meta&logoColor=white)](https://www.meta.com/quest/ "Meta Quest") [![Licence - Mozilla Public License 2.0](https://img.shields.io/badge/Licence-Mozilla_Public_License_2.0-2ea44f)](/LICENSE.txt) [![Discord](https://img.shields.io/badge/Join-5865F2?style=flat&logo=discord&logoColor=white)](https://discord.gg/a3HkVuuufx)
## The original repo is https://github.com/ApfelTeeSaft/RebrewU , this project continues ApfelTeeSaft's RebrewU and the SplatPC port

> IF YOU WANT TO HELP US DM `sussy_0897` IN DISCORD OR START A FORK (PREFERABLY DM ME ON DISCORD SINCE U MIGHT GET ADDED TO OUR TEAM), **Follow Code of conduct.md**
> IF YOU POST ANYTHING RELATED TO OUR PORT ON TIKTOK TAG @nevesboy67 @77emul AND @splatoon1multiplayer

An unofficial native **VR** port of **Splatoon (Wii U)** for **Meta Quest** headsets (developed on the Quest 3S), made by statically recompiling the game's code into a native ARM64 program, with a Vulkan renderer and OpenXR.

> **This project contains no Nintendo code, assets or game files.** You need your own copy of the game, dumped from your own Wii U. The game is built on your PC from your files and installed on your headset.

> ⚠️ **Work in progress.** Expect glitches, missing effects, stutter and crashes. If something goes wrong, please [open an issue](https://github.com/cpstest-tech/SplatPC-Quest3S-Port/issues) with your headset model and the log.

## Features

- **First person:** your head is the camera, the weapon hand aims and fires, crouching turns you into a squid, a real jump jumps, bombs are thrown with the off hand, the GamePad map sits on your wrist.
- **Theater mode:** the game on a big virtual screen, with head motion at the display rate.
- **Settings menu in the headset** (hold the left menu button): VR comfort and aiming options, render resolution, refresh rate, online account with an on-screen keyboard.
- **Online play** on the community servers ([Online play and anti-cheat](docs/ONLINE.md), [Run your own server](docs/SERVER.md)).

Controls, options and the technical details are in the [Android runtime and VR guide](docs/android-runtime.md).

## Requirements

- **Headset:** Meta Quest 3S or Quest 3, in [developer mode](https://developers.meta.com/horizon/documentation/native/android/mobile-device-setup/).
- **Game:** your own dump of **Splatoon, European version: base game v16 + update 288** (folders `code`, `content`, `meta`). Other regions are not supported on the Quest. See [VersionDb](VersionDb.md).
- **PC for the installation:** Windows 10/11 or 64-bit Linux (macOS planned), a USB cable for the headset, about 40 GB free during the build.

## Installation

The **SplatPC installer** (`Builder/`) is becoming a one-click Quest installer: drop in your dump and the update, connect the headset and press *Install*. Until it is finished, the installer checks your dump and prepares the game files, and the headset build is done with the developer scripts:

```bash
# Linux, with the Android SDK, NDK 28.2.13676358, CMake 3.22.1 and JDK 17 (see docs/android-runtime.md)
VR=1 scripts/build-android-game-apk.sh /path/to/your/dump/code/Gambit.rpx
adb install -r build/quest/splatoon-vr.apk
```

The plan for the installer and for automatic updates in the headset: [docs/quest-distribution-plan.md](docs/quest-distribution-plan.md) and [docs/quest-launcher-installer-design.md](docs/quest-launcher-installer-design.md).

### Updates & mods

Official updates and resource mods are layered on the base dump in the installer (**Add update or mod...**) without touching your original files. `scripts/update_combinator.py` merges dumps by hand ([docs/update-288.md](docs/update-288.md)).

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
