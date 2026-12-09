# Experimental EUR / USA / JPN revision 288

Experimental build for the locally supplied EUR, USA, and JPN update RPX with SHA-256
`06684edefe90fea2de20430eb0e68500995980fef154caa88e4dcb59cdb7cd65`. Setup selects the
matching `Manifest/Gambit_v288.manifest` (EUR `WUP-P-AGMP`, `0005000E10176A00`),
`Manifest/Gambit_usa_v288.manifest` (USA `WUP-P-AGME`, `0005000E10176900`), or
`Manifest/Gambit_jpn_v288.manifest` (JPN `WUP-P-AGMJ`, `0005000E10162B00`) from the merged
ROM's executable and sibling `app.xml` / `meta/meta.xml`, so the build uses that image's import
addresses. The update is installed as a complete merged ROM, not as a second executable next to the
base game.

## Status and limits

- Experimental: expect crashes, graphical bugs and frame-rate drops. Tested on one PC (NVIDIA GPU) only.
- The game starts, completes the tutorial and reaches the plaza.
- The merged ROM contains the base v16 content overlaid by the update's content.
- No Nintendo files are added to the repository.
- Plaza game speed is regulated on revision 288 by `plaza_frame_rate.h` (PR-5): a measurement
  run gave about 59.9 logic steps/s between 35 and 60 FPS, with brief dips during loading.
- A message-broadcast loop guard (PR-6) fixes a freeze seen when touching the GamePad screen;
  confirmed in game.
- Tutorial enemy ink stamps are no longer dropped while their shaders compile on a cold pipeline
  cache (PR-7).

## Quick start on Quest

The Quest Builder accepts the European base v16 and update 288. Select both directories in **Game files**,
connect your headset and choose **Install**. Start SplatPC from **Apps → Unknown Sources** on the headset.
[Installation guide](../README.md#installation)

For terminal use, a merged European v288 folder can be passed to
`splatpc-builder --install-quest --game /path/to/merged-eur-v288`. The merged folder is a normal Wii U dump
structure. Keep it private because it contains game data.

## Reporting a problem

Say which step failed, your headset and firmware, and the exact error text. Do not attach game content, dumps,
saves or generated files.

## Merge the dumps by hand

Update-combinator uses Python's standard library. The packaged Builder handles the merge itself.

```bash
python scripts/update_combinator.py \
  --base "D:/Owned/Splatoon v16" \
  --update "D:/Owned/Splatoon 288" \
  --output "D:/Owned/Splatoon v288 combined"
```

The tool copies the base dump first and overlays the update dump. Original dumps are not changed.
It refuses to write into a non-empty folder unless `--force` is given. Use the resulting folder with
the terminal command above. The Builder checks the revision, European product code, and RPX digest.

## Validation

```bash
python recompiler/tools/test_revision_profile.py
```

The profile generator is `recompiler/tools/generate_revision_header.py`. `runtime/game_revision.h`
is generated from the manifests (`Manifest/*.manifest`) at configure time and is not committed. The
test also checks that every import shared by the two manifests sits where that map sends it, and
that the 288 manifest describes this RPX.

`compare_revisions.py` can regenerate a private comparison report from two owned RPX files using
`--base`, `--update`, `--root` and `--recompiler`. Normalized signatures only suggest candidates;
RebrewU validates references and separators. `--discover-referenced-entries` opts into
corroborated reference discovery; the base build default is unchanged. The compiler test option
`REBREWU_BUILD_PROFILE_TESTS=ON` adds reference-discovery and guarded inline-table
acceptance/rejection tests.

## Source and private outputs

The update contains authored port code and address metadata only. `build/` and `Game/` are
ignored. Never commit RPX files, generated game C++, merged content, saves or diagnostics.
Existing third-party license notices are preserved.
