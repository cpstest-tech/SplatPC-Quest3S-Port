# SplatQuest 🦑 Splatoon in VR on Meta Quest

[![contributions - welcome](https://img.shields.io/badge/contributions-welcome-blue)](CONTRIBUTING.md) [![Platform - Meta Quest](https://img.shields.io/badge/Platform-Meta_Quest_3_%7C_3S-0467DF?logo=meta&logoColor=white)](https://www.meta.com/quest/) [![Licence - Mozilla Public License 2.0](https://img.shields.io/badge/Licence-MPL_2.0-2ea44f)](LICENSE.txt)

SplatQuest is an unofficial, native **VR** port of **Splatoon (Wii U)** for **Meta Quest 3 and 3S**. The game's code is statically recompiled into a native ARM64 program that runs on the headset with a Vulkan renderer and OpenXR. There is no emulator.

> **No Nintendo code, assets or game files are included.** You need your own copy of the game, dumped from your own Wii U. The SplatQuest Builder converts it on your computer and installs it on your headset.

> ⚠️ **Work in progress.** Expect glitches, missing effects, stutter and the occasional crash. [Report problems](https://github.com/cpstest-tech/SplatQuest/issues) with your headset model and the log.

SplatQuest continues [ApfelTeeSaft's RebrewU](https://github.com/ApfelTeeSaft/RebrewU) and the [SplatPC PC port](https://github.com/PC-PORTERS/SplatPC-Splatoon-Native-PC-Port). Ask questions about the Quest version here, not in the PC port's repository.

## Features

- **First person.** Your head is the camera, the weapon hand aims and fires, crouching turns you into a squid, a real jump jumps, bombs are thrown with the off hand and the GamePad map sits on your wrist.
- **Theater mode.** The game on a big virtual screen, with head motion at the display rate.
- **Settings in the headset** (hold the left menu button): VR comfort and aiming options, render resolution, refresh rate, and an online account with an on-screen keyboard.
- **Online play** on the community server. See [Online play](docs/ONLINE.md).
- **Automatic runtime updates** in the headset, signed by the project. A new game build only needs the Builder when the recompiler changes.

## Requirements

| | |
|---|---|
| **Headset** | Meta Quest 3 or 3S with [developer mode](https://developers.meta.com/horizon/documentation/native/android/mobile-device-setup/) turned on |
| **Game** | Your own dump of **Splatoon, European version**: base game **v16** and update **288** (folders `code`, `content`, `meta`). The US and Japanese versions are not supported on the Quest. |
| **Computer** | Windows 10/11 (x64), Linux x86-64 with glibc 2.35 or later (Ubuntu 22.04, Debian 12 or newer), or macOS 11 or later (Intel or Apple Silicon) |
| **Disk space** | About 35 GB free on the computer during the installation, about 3 GB free on the headset |
| **Cable** | A USB cable that carries data |

## Install in five steps

1. Download SplatQuest Builder for your computer from the [latest release](https://github.com/cpstest-tech/SplatQuest/releases/latest) and start it.
2. Select your European base game (v16) and update 288 folders, then choose the game language and your player name.
3. Connect the headset by USB while it is awake. Put it on and accept **Allow USB debugging**.
4. Press **Install**. The Builder downloads the Android tools, recompiles your game, backs up the saves on the headset and copies the files. The first installation takes a while: most of it is compiling the game.
5. In the headset, open **Apps**, choose **Unknown Sources** and start **SplatQuest**.

The [installation guide](docs/INSTALL.md) covers each step in detail: dumping the game, what to do on each operating system, updating, backups and uninstalling. If something goes wrong, see [Troubleshooting](docs/TROUBLESHOOTING.md). The Builder merges the base game and the update itself; to do it by hand, use the **Update-combinator** (`scripts/update_combinator.py`, see [Update 288](docs/update-288.md)).

## Documentation

| For players | For contributors |
|---|---|
| [Installation guide](docs/INSTALL.md) | [Contributing](CONTRIBUTING.md) |
| [Controls and settings](docs/PLAYING.md) | [Development guide](docs/DEVELOPMENT.md) |
| [Troubleshooting](docs/TROUBLESHOOTING.md) | [Architecture](docs/ARCHITECTURE.md) |
| [FAQ](docs/FAQ.md) | [Releasing](docs/RELEASING.md) |
| [Online play](docs/ONLINE.md) | [All documents](docs/README.md) |

## Why this project is legal

SplatQuest follows the same approach as other recompilation and decompilation projects:

- **No Nintendo material is in this repository.** There is no game code, generated code, texture, model, sound, font, key or firmware. The repository holds original source code (the recompiler, the runtime and the Builder) and open-source libraries under their own licences (see `LICENSES/`).
- **You supply the game.** The port only works with a copy dumped from a console and game you own. The Builder refuses unknown files.
- **The conversion happens on your own computer.** The recompiled code is created locally from your dump and is never uploaded or shared by the project.
- **Interoperability.** The runtime re-implements the Wii U system services (Cafe OS) in original code so the game runs natively on your headset, the same kind of work emulators such as Cemu do.

Do not share your game files, the Builder's output folder or an exported Quest ZIP. This is not legal advice, and laws differ between countries. Only use games you legally own.

## How it works

```mermaid
graph LR
    DUMP[Your Wii U dump] --> BUILDER(SplatQuest Builder on your computer)
    RECOMP[RebrewU static recompiler] --> BUILDER
    SDK[Signed runtime SDK from the release] --> BUILDER
    BUILDER -->|USB| QUEST[Quest: launcher + runtime + your game library]
    RUNTIME[Native Cafe OS runtime, GX2 to Vulkan renderer, OpenXR] --> SDK
```

The [architecture document](docs/ARCHITECTURE.md) describes the pieces, how they are checked and how updates reach the headset.

## Credits and licences

Built with RebrewU (static recompiler), a Latte shader decompiler adapted from [Cemu](https://github.com/cemu-project/Cemu) (MPL-2.0), SDL2, glslang, volk, Vulkan-Headers, OpenXR, zlib, curl, mbed TLS, miniaudio, Dear ImGui, nlohmann/json, LLVM libc++, Bouncy Castle, and Go with Fyne for the Builder. Replacement fonts are Noto Sans JP/SC/KR/TC Medium by Adobe, distributed with Cemu under SIL OFL 1.1. Licence texts are in `LICENSES/` (the Builder's Go modules in `LICENSES/builder-go-modules.txt`), inside the launcher APK and next to the Builder in each release. The project itself is under the [Mozilla Public License 2.0](LICENSE.txt).

*Splatoon is a trademark of Nintendo. SplatQuest is not affiliated with or endorsed by Nintendo or Meta.*
