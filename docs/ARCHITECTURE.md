# Architecture

SplatQuest is three programs with separate life cycles, plus the player's own game data. Nothing derived from the game leaves the player's computer and headset.

| Piece | Contents | Made by | Lives on the Quest in | Updated by |
|---|---|---|---|---|
| **Launcher APK** | Java launcher (`HubActivity`, `SplatoonActivity`), SDL2's Android code, `libc++_shared`, the OpenXR loader, a bundled fallback runtime | Release CI, signed with the project key | The installed app | The Builder over ADB, rarely |
| **Runtime** `libsplatquest_runtime.so` | The Cafe OS re-implementation, hooks, VR, the GX2 → Vulkan renderer, online, the ImGui menu | Release CI, signed with Ed25519 | `files/runtime/<version_code>/` (internal storage) | **The headset itself** |
| **Game library** `libGambit.so` | C++ generated from the player's RPX | The Builder on the player's computer | `files/game/<sha256>.so` (internal storage) | The Builder, when the generator changes |
| **Game data** | `content/`, `meta/`, `mlc01/` (saves), `settings.ini`, `vr.ini`, shader cache | The Builder (once) and the game | `/sdcard/Android/data/com.cpstest.splatquest/files/` | — |

```mermaid
graph TD
    subgraph Computer
        DUMP[EUR v16 + update 288 dump] --> REBREWU[rebrewu: PowerPC to C++]
        REBREWU --> CLANG[Android NDK clang]
        SDK[Runtime SDK zip from the release] --> CLANG
        CLANG --> GAMELIB[libGambit.so]
    end
    subgraph Quest
        LAUNCHER[Launcher APK] -->|chooses| RUNTIME[Runtime .so]
        RUNTIME -->|loads and checks| GAME[Game library]
        RUNTIME --> DATA[Game data]
    end
    GAMELIB -->|ADB| GAME
    FEED[Signed update.json on GitHub Releases] -->|Wi-Fi| LAUNCHER
```

## Starting the game

1. The launcher's 2D panel (`HubActivity`) imports a game library the Builder left in `.install/`, shows the status and starts `SplatoonActivity` in its own process.
2. `SplatoonActivity` refuses to start while `.install/installing` exists (an interrupted installation), then picks a runtime (`RuntimeUpdates.choose`): a downloaded one if it is signed, healthy and compatible with the installed game, otherwise the bundled one.
3. The runtime loads the game library, compares its identity (below) with its own and calls its registration and data callbacks. The game then runs with the external game root as its working folder.

## Compatibility identity

The game library exports `rbrew_game_info()`: `{abi, revision, region, codegen_id}`. On the Quest it must be revision 288 and region EUR.

- `abi` is a hash CMake computes from the headers on the boundary between generated code and runtime (`CPUState`, the helpers generated code calls, dispatch). It is never bumped by hand.
- `codegen_id` hashes the generator and the manifest. `rebrewu fingerprint --manifest <file>` prints it, so CI and the Builder compute the same value on every host system.

A runtime lists the `codegen_id`s it accepts. The Builder checks its bundled `rebrewu` against the SDK before it compiles the game library, so a mismatched pair fails early with "The Builder and Quest runtime come from different versions".

## Installing from the computer

The Builder (`Builder/engine`) runs the whole installation:

1. **Preflight** (`quest_preflight.go`): free disk space, the signed launcher and runtime SDK, the headset, its Android version and free storage, then the Android compiler. Everything that can fail fails before the long work starts.
2. **Recompile** with the bundled `rebrewu`, then compile the generated C++ with the NDK's clang against the SDK and link `libGambit.so` (`quest_build.go`). Objects are cached by a hash of their source, the flags, the compiler and the generated headers, so a rebuild only compiles what changed.
3. **Back up** the saves and settings on the headset to `quest-backups/<date>-<time>-<n>/` (the ten newest are kept).
4. **Install or update the launcher** if needed. A launcher signed with another key (a developer build) is only replaced when the player allows it, after its private data was backed up with `run-as`.
5. **Stage the files** (`quest_install.go`). The Builder hashes the files on the headset, then copies only missing or changed files into `.install/next/`. Folders are created with one command, and files go in batches of up to 32 files or 128 MB per `adb push`: one command per file cost about 45 ms on a Quest 3S, which was more than the transfer itself for the game's 810 files. A file cut short by an interruption fails its hash on the next run and is sent again.
6. **Apply.** With the app stopped and `.install/installing` present, one script moves every staged file into place. Then the settings are written, `installing` is removed and the launcher is started.
7. **Confirm.** The launcher verifies the game library's SHA-256, copies it read-only into internal storage and writes `.install/installed.sha256`, which the Builder waits for.

## Runtime updates

Every release publishes `update.json`. Its Ed25519 signature covers this record, one field per line:

```
SplatQuest-release-v1
<channel>
<version>
<version_code>
<min_launcher_version_code>
<runtime ABI>
<runtime sha256>
<accepted codegen ids, comma separated>
<launcher sha256>
<sdk sha256>
```

The first line keeps the project's earlier name on purpose: installed launchers check it, so changing it would stop every existing installation from updating.

The launcher (Java, before any native code runs):

1. downloads `update.json` in the background (the release's `latest` feed, falling back to its own tag's feed if GitHub answers 404);
2. checks the signature with the public key built into the APK, and that the runtime accepts the installed game and launcher;
3. downloads the runtime, checks its SHA-256 and installs it read-only in `files/runtime/<version_code>/`, used from the next start;
4. if the release needs a new game library, shows "Update available. Connect your headset and open SplatQuest Builder" instead.

**Rollback.** A runtime that has not rendered an OpenXR frame after two starts is marked bad; the launcher returns to the previous healthy runtime or the bundled one and says so. The check can be turned off in the launcher or the VR settings, and `quest_update_url` in `settings.ini` selects another HTTPS feed.

The Builder verifies the same signature before it downloads the launcher and SDK.

### Why the APK does not update itself

Installing an APK from inside an app on the Quest is fragile (`PackageInstaller` broke on several Horizon OS versions), and the store rejects apps that install apps. A runtime downloaded as a native library avoids it. A new APK is only needed when Java, the manifest, SDL or the loader change; the launcher then asks for the computer, as it does for a new game library.

## Identifiers that must not change

Once players have installed a release, changing any of these breaks their installation: they would lose updates or saves.

| Identifier | Why |
|---|---|
| Android package `com.cpstest.splatquest` | A new package is a different app: no update path, and the saves stay with the old app |
| `SplatQuest-release-v1`, the first line of the signed record | Installed launchers and Builders verify it |
| `libsplatquest_runtime.so` | Game libraries link against this name, and launchers load it by name |
| The launcher's APK signing key and the Ed25519 update key | See [Releasing](RELEASING.md#one-time-setup) |
| `com.cpstest.splatquest.builder` (Builder app ID and macOS bundle ID) | Where the Builder keeps its preferences |
| GitHub repository `cpstest-tech/SplatQuest` | Launchers and Builders look for updates there |

## Source layout

| Folder | Contents |
|---|---|
| `Builder/` | The SplatQuest Builder (Go, Fyne): `engine` (build and install), `prereq` (tools and downloads), `roms` (dump checks and merging), `settings`, `ui` |
| `recompiler/src/` | RebrewU, the static recompiler (RPX loader, analysis, C++ emitter) |
| `recompiler/port/` | The runtime: `os/` (Cafe OS libraries, GX2 renderer), `hooks/` (game-specific changes, VR), `online/`, `android/` (launcher and probes), `runtime/` |
| `recompiler/tests/` | Native, Java and Python tests |
| `Manifest/` | Per-revision game manifests: entry points, imports, hooks and patches |
| `scripts/` | Build, packaging, release and headset benchmark scripts |
