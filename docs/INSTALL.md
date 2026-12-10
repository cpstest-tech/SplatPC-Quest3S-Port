# Installation guide

This guide takes you from a Wii U game disc you own to SplatQuest running on your Meta Quest. It takes four parts: prepare the headset, dump the game, run the SplatQuest Builder, and play.

- [What you need](#what-you-need)
- [1. Prepare the headset](#1-prepare-the-headset)
- [2. Dump your game](#2-dump-your-game)
- [3. Get SplatQuest Builder](#3-get-splatquest-builder)
- [4. Install on the Quest](#4-install-on-the-quest)
- [5. Play](#5-play)
- [Updating](#updating)
- [Backups and restoring saves](#backups-and-restoring-saves)
- [Exporting a Quest ZIP](#exporting-a-quest-zip)
- [Freeing disk space](#freeing-disk-space)
- [Uninstalling](#uninstalling)
- [Command line](#command-line)

## What you need

- **Meta Quest 3 or 3S.** Other headsets are not supported.
- **Your own Splatoon for Wii U, European version**: the base game **v16** and the update **288**, dumped from your console.
- **A computer** with Windows 10/11 (x64), Linux x86-64 with glibc 2.35 or later (Ubuntu 22.04, Debian 12 or newer), or macOS 11 or later.
- **About 35 GB free** on the computer during the installation (you can free most of it afterwards) and **about 3 GB free** on the headset.
- **A USB cable that carries data.** Some charging cables do not.
- **An internet connection** for the first installation: the Builder downloads the Android tools (about 1 GB, once) and the signed SplatQuest launcher.

## 1. Prepare the headset

1. Turn on **developer mode**. Meta explains it in [Set up your device for development](https://developers.meta.com/horizon/documentation/native/android/mobile-device-setup/). In short: create or join a developer organisation on Meta's site, then enable **Developer Mode** for the headset in the Meta Horizon app on your phone.
2. Update the headset (**Settings > System > Software Update**). The launcher needs Android 10 or later, which every current Horizon OS provides.
3. **Windows only:** install the [Oculus ADB Drivers](https://developers.meta.com/horizon/downloads/package/oculus-adb-drivers/) from Meta. macOS needs no driver. On Linux, install your distribution's Android udev rules (`android-udev-rules` or `android-tools`) if the Builder reports that it has no permission to use the headset.

## 2. Dump your game

SplatQuest needs the files of the game you own, dumped from your own Wii U with a homebrew dumping tool. You need two dumps, each with the folders `code`, `content` and `meta`:

| Dump | Title ID | Version |
|---|---|---|
| Base game, Europe (`WUP-P-AGMP`) | `0005000010176A00` | 16 |
| Update, Europe | `0005000E10176A00` | 288 |

Keep them as two separate folders. The Builder merges them itself. Do not use the US or Japanese version: the Quest build only supports the European game, and the Builder refuses other files.

Dump the files yourself. Do not download them, and never share them.

## 3. Get SplatQuest Builder

Download the file for your computer from the [latest release](https://github.com/cpstest-tech/SplatQuest/releases/latest). `SHA256SUMS.txt` in the same release lists the checksum of every file.

| Computer | File | How to start it |
|---|---|---|
| Windows | `SplatQuest-Builder-Windows-x64.zip` | Unzip it and run `SplatQuest-Builder.exe`. The Builder is not code-signed, so SmartScreen may warn about an unrecognised app: choose **More info → Run anyway**. |
| Linux | `SplatQuest-Builder-x86_64.AppImage` | `chmod +x SplatQuest-Builder-x86_64.AppImage`, then run it. Without FUSE, add `--appimage-extract-and-run`. It works on X11 and Wayland; `FYNE_PLATFORM=x11` forces X11 under XWayland. |
| macOS | `SplatQuest-Builder-macOS.dmg` | Open the disk image and drag **SplatQuest Builder** to **Applications**. The app is not notarised: if macOS blocks the first start, open **System Settings → Privacy & Security** and choose **Open Anyway**. |

Put the Builder in a folder with a short, plain name. On Windows and Linux it keeps its working files in a `Game` folder next to the program, so the folder needs space. On macOS that folder is `~/Library/Application Support/SplatQuest/Game`.

The Builder tells you in its top bar when a newer version is available.

## 4. Install on the Quest

1. **Start the Builder** and choose its language (English or Italian). Choose **Get started**, then **Build from your game dump**.
2. **Game files.** Drop the base game folder and the update 288 folder onto the window, or use **Browse**. Each folder shows a check mark once it is recognised.
3. **Game settings.** Choose the game language and your player name. **Online** is on by default; your online account is created on the headset the first time you play online. See [Online play](ONLINE.md).
4. **Connect your Quest.** Plug in the headset, put it on and unlock it. A dialog asks to **Allow USB debugging**: tick **Always allow from this computer** and accept. Choose **Check connection** in the Builder until it shows your headset.
5. Choose **Install**. The Builder:
   - downloads the Android tools and the signed launcher (first time only);
   - recompiles your game and builds the game library for the Quest;
   - backs up the saves already on the headset;
   - installs the launcher and opens it on the headset;
   - asks you to **put on the headset with SplatQuest open**, then choose **Continue**. A headset nobody wears goes to sleep and stops the copy, so keep it on until the copy ends;
   - copies the game files and lets the launcher import them.

   If Horizon shows a lock screen or a system prompt, dismiss it in the headset.

If the installation stops, for example because the cable came out, reconnect and choose **Install** again. Files that already arrived are checked and kept, and damaged ones are sent again.

**Advanced** on the headset page has the number of parallel compile jobs, a clean rebuild, and the migration from a developer build (see [Troubleshooting](TROUBLESHOOTING.md#the-installed-apk-uses-a-different-signing-key)).

## 5. Play

In the headset, open **Apps**, choose **Unknown Sources** in the filter at the top right and start **SplatQuest**. The launcher shows its status and a **Play** button.

> **The first session stutters.** The first time you play, the game compiles its shaders: the opening tutorial and every new area can stutter or pause for a moment. The shaders are saved on the headset, so later sessions are much smoother.

[Controls and settings](PLAYING.md) explains the first-person controls, theater mode and the menu in the headset.

## Updating

SplatQuest has two kinds of updates:

- **Runtime updates** (the renderer, VR, online and fixes) reach the headset by themselves. The launcher downloads them in the background over Wi-Fi, checks the project's signature and uses them from the next start. If a new runtime fails to start twice, the launcher goes back to the previous one. Turn the check off in the launcher or in the VR settings.
- **Game updates** are needed when the recompiler changes. The launcher then says that an update needs your computer. Download the latest Builder, connect the headset and choose **Update Quest**. Only changed files are copied, and your saves are backed up first.

## Backups and restoring saves

Before each installation the Builder copies the saves and settings from the headset to `quest-backups/` in its `Game` folder, in a folder named after the date and time. It keeps the ten most recent backups and deletes older ones.

On the last page of the Builder:

- **Back up saves** makes a backup now.
- **Restore saves** puts a backup back on the headset. The Builder first backs up what is there now.

A backup can contain `online_identity.ini`, your online account. Never share it.

## Exporting a Quest ZIP

**Export Quest ZIP** on the last page writes a ZIP with the game files and the recompiled game library. **Install from a ready ZIP** on the first page installs it again without recompiling, for example after a reset of the headset. The ZIP contains your game data: keep it private.

## Freeing disk space

After a successful installation, **Free Disk Space (Build Cleanup)** on the last page deletes the downloaded tools and, if you want, the build files. Your game files and saves are not touched. A later installation downloads and builds what it needs again.

## Uninstalling

- **Headset:** uninstall SplatQuest from the headset's app library, or run `adb uninstall com.cpstest.splatquest`. Uninstalling deletes the saves and the online account on the headset, so make a backup first.
- **Computer:** delete the Builder, its `Game` folder, and its tools folder:
  - Windows: `%LOCALAPPDATA%\SplatQuest`
  - Linux: `~/.cache/splatquest`
  - macOS: `~/.cache/splatquest` and `~/Library/Application Support/SplatQuest`

## Command line

The Builder also runs without a window. On Linux, pass the options to the AppImage; on Windows, use a build from source, since the release program has no console:

```bash
# Recompile and install on the connected Quest from an already merged EUR v288 dump
./SplatQuest-Builder-x86_64.AppImage --install-quest --game /path/to/merged-eur-v288
# Same, and replace a developer build after backing up its saves
./SplatQuest-Builder-x86_64.AppImage --install-quest --migrate-quest-dev --game /path/to/merged-eur-v288
```

`scripts/update_combinator.py` merges a base and an update dump by hand (see [Update 288](update-288.md)). `ANDROID_SERIAL` selects the headset when several Android devices are connected.
