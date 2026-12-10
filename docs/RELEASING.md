# Releasing

GitHub Releases is the only distribution channel. Publishing a release starts `.github/workflows/release.yml`, which builds and signs everything and uploads it to the release. Nothing is built or signed on a developer's computer.

## One-time setup

Repository secrets (**Settings → Secrets and variables → Actions**):

| Secret | Contents |
|---|---|
| `QUEST_APK_KEYSTORE_B64` | The launcher's Java keystore, base64-encoded |
| `QUEST_APK_KEYSTORE_PASSWORD`, `QUEST_APK_KEY_PASSWORD`, `QUEST_APK_KEY_ALIAS` | Its passwords and key alias |
| `QUEST_UPDATE_KEY_PEM` | The Ed25519 private key that signs `update.json`, in PEM format |

Keep an offline backup of both private keys under the project's control. They cannot be replaced:

- a launcher signed with another key cannot update the installed one, so every player would have to uninstall (and lose the saves on the headset);
- launchers only accept runtimes signed with the key whose public half is built into them.

Optional repository variable: `QUEST_MIN_LAUNCHER_CODE`, the lowest launcher version code a release's runtime works with (default 1). Raise it when a runtime needs new launcher Java code or new native libraries in the APK.

## Version numbers

Tags are `vMAJOR.MINOR.PATCH` with numbers only, for example `v0.2.0`. The version code is `MAJOR × 10000 + MINOR × 100 + PATCH` (MINOR and PATCH at most 99), so `v1.4.2` is 10402. Launchers and Builders compare version codes, so a release must always have a higher one than the previous release.

## Before a release

1. CI is green on `main`: **Builder CI** and **Android CI**, including the Windows and macOS link jobs.
2. Run **Host tests (Linux)** by hand from the Actions tab.
3. Test on a Quest 3S or Quest 3 with the CI test distribution of the release commit (see [Development guide](DEVELOPMENT.md#the-builder)). Note the Horizon OS version and the CI run.

| Test | Expected result |
|---|---|
| First installation | Select EUR v16 and update 288, allow USB debugging, choose **Install**. The launcher confirms the import, **Play** opens the game in VR, and the chosen game language applies offline too. |
| Reinstallation and saves | Run **Update Quest** with the same files. Unchanged files are skipped, the saves and the headset settings are kept. Restore a backup of test data. |
| Interruption and repair | Pull the cable during a test copy. The previous game still starts. Reconnect, install again: staged files are reused. Delete a content file on a test installation: the Builder restores it. |
| Migration from a developer build | With a test save in a debuggable developer APK, enable the migration under **Advanced**. The backup appears in `quest-backups/` and the save opens in the new launcher. |
| Runtime update | With an HTTPS test feed and the test key built into the launcher, publish a compatible runtime: it is used from the next start. An incompatible feed shows the "needs your computer" message. A bad signature leaves the current runtime active. |
| Rollback and update switch | A test runtime that stops before its first OpenXR frame: after two starts the launcher returns to a working runtime. With automatic updates off, a new feed version is not downloaded. |

The signature check in CI uses an authored PowerPC program and temporary keys. Feed and rollback tests on a headset need a test environment signed with a key you control.

## Publishing

1. Draft a new release on GitHub with a new tag (`vMAJOR.MINOR.PATCH`) on the tested commit. Write the release notes.
2. **Leave "Set as a pre-release" unticked** for a release players should get. The Builder and the launcher look for updates at `releases/latest`, and GitHub's `latest` skips pre-releases: nobody is told about a pre-release. The workflow warns when you publish one.
3. Publish. The workflow builds the signed launcher, runtime and feed, the three Builders, the integrity manifest and the checksums, and uploads them to the release. Wait until it has finished before you share the release.
4. Check the published feed:

   ```bash
   curl -sSfL https://github.com/cpstest-tech/SplatQuest/releases/latest/download/update.json | head -c 300
   ```

   It must answer with the new version. Then start a launcher from the previous release on a test headset and check that it downloads the update.

## Release assets

| File | What |
|---|---|
| `SplatQuest-Builder-Windows-x64.zip`, `SplatQuest-Builder-x86_64.AppImage`, `SplatQuest-Builder-macOS.dmg` | The Builders, with the prebuilt recompiler and the update key |
| `SplatQuest-Launcher.apk` | The signed launcher with the bundled runtime |
| `splatquest-runtime-android-<version>.so` | The runtime that launchers download |
| `splatquest-runtime-android-<version>.zip` | The runtime SDK the Builder links the game library against |
| `update.json` | The signed feed ([format](ARCHITECTURE.md#runtime-updates)) |
| `integrity-manifest.txt` | Code hashes for the online version check ([Online play](ONLINE.md)) |
| `SHA256SUMS.txt` (also `SHA256SUMS-BUILDER.txt`) | Checksums of every file |

A sideloading listing such as SideQuest may point to the launcher, but no part of the update path may depend on it.
