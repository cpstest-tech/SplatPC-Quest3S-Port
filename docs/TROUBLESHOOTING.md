# Troubleshooting

The Builder has the same answers under **Troubleshooting** in its top bar. If nothing here helps, [open an issue](https://github.com/cpstest-tech/SplatQuest/issues) with your headset model, your computer's operating system, what you did and the logs described [at the end](#collecting-logs). Never attach game files, dumps or saves.

**Installing**

- [The Builder cannot find my Quest](#the-builder-cannot-find-my-quest)
- [A download failed or is very slow](#a-download-failed-or-is-very-slow)
- [The installation stopped halfway](#the-installation-stopped-halfway)
- [Not enough space](#not-enough-space)
- ["Unsupported game version"](#unsupported-game-version)
- ["The installed APK uses a different signing key"](#the-installed-apk-uses-a-different-signing-key)
- ["The Builder and Quest runtime come from different versions"](#the-builder-and-quest-runtime-come-from-different-versions)
- [The build fails with an odd path error](#the-build-fails-with-an-odd-path-error)
- [Windows or macOS refuses to open the Builder](#windows-or-macos-refuses-to-open-the-builder)

**Playing**

- [I cannot find the game in the headset](#i-cannot-find-the-game-in-the-headset)
- [The launcher asks for the computer](#the-launcher-asks-for-the-computer)
- [The far scene is blurry or missing](#the-far-scene-is-blurry-or-missing)
- [Short freezes the first time something appears](#short-freezes-the-first-time-something-appears)
- [The game does not start or closes](#the-game-does-not-start-or-closes)
- [Online play does not connect](#online-play-does-not-connect)

## The Builder cannot find my Quest

- Turn on **developer mode** for the headset in the Meta Horizon app on your phone ([Meta's guide](https://developers.meta.com/horizon/documentation/native/android/mobile-device-setup/)).
- Use a USB cable that carries data, plugged straight into the computer rather than into a hub.
- Put the headset on: a dialog asks to **Allow USB debugging**. Tick **Always allow from this computer** and accept. If you dismissed it, unplug and plug the cable again.
- Close other programs that use the headset over USB, such as SideQuest, Meta Quest Developer Hub or Android Studio. Two different versions of ADB fight over the connection.
- **Windows:** install the [Oculus ADB Drivers](https://developers.meta.com/horizon/downloads/package/oculus-adb-drivers/) and replug the headset.
- **Linux:** "not allowed to talk to the Quest" means a missing udev rule. Install `android-udev-rules` (or your distribution's `android-tools`), make sure your user is in the `plugdev` group if your distribution uses it, and replug the headset.
- **More than one device:** disconnect other Android devices, or set `ANDROID_SERIAL` to the headset's serial.

## A download failed or is very slow

The Builder downloads the Android tools (about 1 GB, once) and the signed SplatQuest launcher. It tries each download several times, drops a connection that stalls for a minute, and continues an interrupted download where it stopped, also after you restart the Builder.

If it still fails, check your internet connection, firewall or proxy (the Builder honours `HTTPS_PROXY`) and choose **Install** again. "checksum mismatch" means the file arrived damaged or was changed on the way: try another network.

## The installation stopped halfway

Usually the headset went to sleep because nobody was wearing it. Reconnect it, choose **Install** again, and when the Builder asks, put the headset on with SplatQuest open and keep it on until the copy ends. Files that already arrived are checked and kept, and damaged ones are sent again. Your saves were backed up before anything changed. Until the installation finishes, the launcher refuses to start the half-installed game and asks you to finish it.

## Not enough space

The computer needs about 35 GB free during the installation. Afterwards, **Free Disk Space (Build Cleanup)** on the last page deletes the tools and build files. The headset needs about 3 GB free: free some space in the headset's storage settings and try again.

## "Unsupported game version"

The Quest needs the **European** game: base game **v16** and update **288**. Check that:

- each folder contains `code`, `content` and `meta`;
- the first field has the base game and the second one the update, not the other way round;
- the dump is clean and complete. Dump it again if in doubt.

The US and Japanese versions are not supported on the Quest.

## "The installed APK uses a different signing key"

The headset still has a developer build of the game, signed with another key. On the headset page, open **Advanced** and tick **Back up and replace a development APK if needed**. The Builder backs up the developer build's saves and online account, uninstalls it, installs the signed launcher and puts the saves back. The backup stays in `quest-backups/`.

## "The Builder and Quest runtime come from different versions"

The Builder only works with the runtime of its own release. Download the latest Builder and use it.

## The build fails with an odd path error

Brackets, accents or other special characters in a folder name can confuse the compiler. Move the Builder and the game files to short, plain folders such as `C:\SplatQuest` and try again.

## Windows or macOS refuses to open the Builder

The Builder is not code-signed or notarised. Check the download against `SHA256SUMS.txt` from the release, then:

- **Windows:** in the SmartScreen warning, choose **More info → Run anyway**.
- **macOS:** open **System Settings → Privacy & Security** and choose **Open Anyway** for SplatQuest Builder.

## I cannot find the game in the headset

Open **Apps**, choose **Unknown Sources** in the filter at the top right and start **SplatQuest**.

## The launcher asks for the computer

- **"Install your game files from SplatQuest Builder"**: the game library is not installed yet, or it was removed. Run the Builder.
- **"Update available. Connect your headset and open SplatQuest Builder"**: a new release needs a new game build. Download the latest Builder and choose **Update Quest**.
- **"Finish or retry the installation"**: an installation was interrupted. Run the Builder again.
- **"Restored the previous runtime"**: a downloaded runtime failed to start twice, so the launcher went back to the previous one. Nothing to do; please report it with the logs.

## The far scene is blurry or missing

In about one start in eight, the world beyond a few metres is replaced by a blurry, dark image for the whole session. It is a known bug under investigation. Close the game and start it again.

## Short freezes the first time something appears

The first time an effect appears, its shaders are compiled, which can freeze the game for a moment. They are cached on the headset, so the same effect does not freeze again.

## The game does not start or closes

- Restart the headset and try again.
- Make sure the installation finished (the Builder's last page says **Installed on your Quest**).
- Reinstall with the Builder. It keeps your saves.
- Report it with the logs below.

## Online play does not connect

- The headset needs an internet connection, and online play needs update 288.
- If the game says your version is too old for the server, update with the Builder.
- Nicknames have 2–10 characters: letters, digits, spaces, `_`, `-` or `.`.

See [Online play](ONLINE.md) for how accounts work.

## Collecting logs

- **Builder:** **Copy Logs** on the installation page copies everything the Builder printed. The full log is the file shown under **Troubleshooting → The installation failed** (`build/build.log` in the Builder's working folder).
- **Headset:** the launcher, the game's start-up and any crash are in the Android log. With the headset connected, run this from a terminal right after the problem happened:

  ```bash
  adb logcat -d -s SplatQuest SplatQuestLauncher SDL DEBUG AndroidRuntime libc > splatquest-log.txt
  ```

  If `adb` is not on your PATH, the Builder downloaded one into its tools folder, for example `%LOCALAPPDATA%\SplatQuest\tools\android-platform-tools-37.0.4\adb.exe` on Windows or `~/.cache/splatquest/tools/android-platform-tools-37.0.4/adb` on Linux and macOS.
