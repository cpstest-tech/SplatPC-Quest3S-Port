# Performance log — Quest 3S

Every experiment is one isolated change, measured on the headset with the same benchmark. Verdict: **KEPT** (committed) or **DROPPED** (reverted or never committed). The numbers are measured, not estimated; where a measurement could not be made, it says so. Numbers use a decimal point.

## Method

- **Headset.** A Quest 3S on Android 14 (Horizon OS), lying still on a desk with the proximity sensor forced on (`am broadcast -a com.oculus.vrpowermanager.prox_close`). Nobody wears it, so the head does not move and the scene repeats exactly.
- **Scene.** The plaza (scene type 2), at the spawn point after the title. `scripts/quest-bench.sh` starts the app with `RBREW_INPUT_SCRIPT` (A presses to pass the title), waits 30 s in the plaza with warm shaders, then measures for 60 s.
- **Sources.** The game's CSV (`RBREW_BENCHMARK_CSV`: guest frame time per frame, shader compilations), `VrApi` (GPU %, CPU %, stale compositor frames, temperature) and the `SplatQuestPerf` log line. `scripts/quest-bench-summary.py` summarises a run.
- **Metrics.** Game FPS = 1000 / mean frame time. *1 % low* = mean FPS of the slowest 1 % of frames. *Hitch* = a frame over 50 ms. GPU % and CPU % are `VrApi`'s utilisation (0–1) at the current clock.
- **Noise.** Three runs of the same build: 32.7 / 33.8 / 32.9 FPS (±1.7 %). With three runs, a difference under ~3 % cannot be told from noise.
- **Headset settings during the tests** (`settings.ini` / `vr.ini` on the Quest): 720p preset (VR render target 960×960), Shader Quality 0, 120 Hz, boost on, spatial upscaling on, compositor anti-aliasing on.

## Baseline (HEAD `7e29056`)

| Run | Game FPS | Mean | Median | P95 | P99 | 1 % low | Hitches >50 ms | GPU | CPU | Stale/s |
|---|---|---|---|---|---|---|---|---|---|---|
| 1 | 32.67 | 30.61 ms | 30.05 | 35.74 | 39.47 | 23.8 FPS | 1 | 0.50 | 0.62 | 0 |
| 2 | 33.78 | 29.60 ms | 28.97 | 34.78 | 38.67 | 24.2 FPS | 0 | 0.49 | 0.63 | 0 |
| 3 | 32.86 | 30.43 ms | 29.71 | 35.22 | 38.22 | 24.3 FPS | 0 | 0.52 | 0.61 | 0 |
| **Mean** | **33.1** | **30.2 ms** | | **35.2** | **38.8** | **24.1 FPS** | | **0.50** | **0.62** | **0** |

Other baseline data:

- Draw calls per frame in the plaza: ~3,300. Shader compilations in the measured window: 0 (warm cache).
- GPU at 545 MHz (boost level; the driver's maximum is 640 MHz). The compositor always runs at 120 Hz with no stale frames: the compositor keeps up, the game does not.
- Build time: incremental with no change 5 s; clean build of the game library (685 objects, `JOBS=10`, 16 cores) **322 s**, with 2,048 compiler warnings: 2,042 `-Wparentheses-equality` in the generated C++, 4 `-Wexceptions` in the Cemu decompiler and 2 `-Wswitch`.

### Where the time goes (simpleperf, 10 s in the plaza, `--trace-offcpu`)

| Thread | Time | What it does |
|---|---|---|
| Game (recompiled code) | 36 % of the time waiting in `gx2_native_gpu_finish()` (`GX2DrawDone`) | Waits for the render thread |
| Render | 33 % of the time waiting in `gx2vk::finish()` → `ioctl_kgsl_multiple_wait_timelines` | Waits for the GPU to finish the **whole** frame |
| Render | 27 % in `gx2_render_draw_indexed` | Translates draws |

`gx2_render_vk_finish()` waits for the whole GPU only when stream-out (transform feedback) exports are pending, to copy their results into guest memory. In the plaza that happens every frame. As a result frame overlap (`RBREW_FRAME_OVERLAP`) also turns itself off at the first frame with stream-out, and CPU and GPU work one after the other.

## Experiments

### 1. Stream-out: wait only for the submission with the exports — **KEPT** (`52d6da3`)

**What.** `flush_streamouts()` waits for the serial of the submission that holds the exports instead of `gx2vk::finish()` (empty queue). `GX2DrawDone` publishes the exports and then keeps one frame in flight, as it already did without stream-out. The export counters were added to the perf log line.
**Why.** The counters show 3 exports per frame, published once per frame at `GX2DrawDone`, and the exports had already been sent to the GPU in an earlier submission. The first export falls at draw ~816 of ~980.

| | FPS | P95 | 1 % low |
|---|---|---|---|
| Baseline (3 runs) | 33.1 | 35.2 ms | 24.1 |
| Exp. 1 (3 runs: 33.07 / 34.62 / 34.54) | 34.1 | 34.2 ms | 24.4 |

Alone it gives about +3 %, at the edge of the noise. Confirmed with experiment 2 active: submitting every 200 draws with the old full wait (`RBREW_DRAWDONE_GPU_WAIT=1`) gives 40.1 FPS, with the new one 41.4 FPS. Kept because it is correct, costs nothing and lets the GPU work in parallel.

### Trial: frame overlap with stream-out too — **DROPPED**

**What.** A temporary switch that did not turn frame overlap off when the game exports stream-out.
**Result.** 35.4 / 33.8 FPS (mean 34.6, against 34.1 for exp. 1), worse P95 (36.8 / 38.3 ms) and 2–8 hitches per run. No gain and a correctness risk: the game could read exported data before it is published. Never committed.

### 2. Submit every 300 draws on Android — **KEPT** (`0ed1c35`)

**What.** On Android `RBREW_SUBMIT_EVERY_DRAWS` defaulted to 0: the whole frame went to the GPU in 3–4 submits. The default is now 300 on Android; the desktop stays at 200.
**Why.** After exp. 1 the profile showed the render thread waiting 29 % of the time in `wait_serial` and the GPU at 50 %. The GPU sat idle while the CPU recorded, then the CPU sat idle waiting for the GPU.

| `RBREW_SUBMIT_EVERY_DRAWS` | FPS (runs) | Mean | P95 | Stale/s (compositor) |
|---|---|---|---|---|
| 0 (before) | 33.07 / 34.62 / 34.54 | 34.1 | 34.2 | 0.1 |
| 100 | 40.21 / 40.62 | 40.4 | 29.7 | 5.8 |
| 200 | 41.80 / 41.09 | 41.4 | 29.2 | 5.4 |
| **300** | 41.33 / 42.85 / 41.56 | **41.9** | **29.2** | **4.6** |
| 500 | 39.63 / 38.54 | 39.1 | 30.9 | 0.9 |

1 % low from 24.4 to 27.7 FPS. GPU from 50 % to 61 %, CPU from 63 % to 80 %.
**Honest cost: stale compositor frames.** Before, every `GX2DrawDone` drained the GPU, so the copy into the OpenXR swapchain was always ready. Now the GPU works in parallel and ~4 % of the refreshes (4–5 of 120 per second) find the new image unfinished. The compositor repeats the previous image, still reprojected to the head pose (ATW). The result is one refresh (8.3 ms) more latency on that game frame, not judder in head rotation. The stale/refresh ratio does not change at 72, 90 or 120 Hz and grows with the number of submits. **To check while wearing the headset.** If it bothers, `RBREW_SUBMIT_EVERY_DRAWS=500` drops to ~1 stale/s and keeps 39 FPS.

### 3. Refresh rate 72 / 90 / 120 Hz (with exp. 1 + 2) — **no change of default**

| Refresh | Game FPS (runs) | Mean | P95 | Stale/s | xr-app |
|---|---|---|---|---|---|
| 120 Hz | 41.33 / 42.85 / 41.56 | 41.9 | 29.2 | 4.6 | 4.3 ms |
| 90 Hz | 42.45 / 42.66 | 42.6 | 29.2 | 5.1 | 5.8 ms |
| 72 Hz | 43.44 / 45.13 | 44.3 | 28.0 | 3.7 | 7.4 ms |

Between 90 and 120 Hz the difference is noise. The same game frames at 120 Hz are presented more often, with smoother head motion. 72 Hz gives the game +6 %, but the display flickers more at 72 Hz and presents every frame less smoothly. The game holds no whole cadence steadily: 42 FPS is neither 60 nor 45. 120 Hz stays; it can be changed in the VR menu (`refresh`).

### 4. Send stream-out exports to the GPU at once — **DROPPED**

**What.** Submit as soon as a series of exports ends, so they start before `GX2DrawDone`.
**Why.** After exp. 2 the profile showed 8.2 % of the render thread in `wait_serial` inside `flush_streamouts`.
**Result.** 41.42 / 41.43 / 40.96 FPS (mean 41.3, against 41.9). No gain: the extra submit costs what the wait saved, because every submit waits for the recorder thread to drain its ring (8.7 % of the render thread). Never committed.

### 5. Asynchronous submit on the recorder thread — **KEPT** (`8f6ba7c`)

**What.** Command buffer reset, begin, end and `vkQueueSubmit2` become packets in the recorder thread's ring, instead of making the render thread wait for the recorder to drain the ring at every submit. The queue mutex knows its owner: when the render thread holds it and is waiting for the recorder (XR presentation, ImGui menu), the recorder submits for it, which avoids the deadlock found in the first trial. The ring is drained before an image is released to the OpenXR swapchain. On by default on Android, `RBREW_ASYNC_SUBMIT=0/1`.
**Why.** After exp. 2 the profile (with symbols from the unstripped library) showed 8.7 % of the render thread in `record::drain()` inside `vkEndCommandBuffer`.

| Same build | FPS (runs) | Mean | P95 | 1 % low | Stale/s |
|---|---|---|---|---|---|
| `RBREW_ASYNC_SUBMIT=0` | 41.89 / 41.79 | 41.8 | 29.3 | 28.0 | 5.0 |
| `RBREW_ASYNC_SUBMIT=1` | 42.96 / 43.12 / 43.72 | **43.3** | **28.6** | 28.7 | **1.9** |
| 5-minute session (default) | 43.52 | 43.5 | 28.4 | 29.0 | 1.8 |

+3.4 % FPS and −60 % stale compositor frames. Native tests on the Quest: `native_queue`, `native_timing`, `native_uploads`, `native_textures`, `native_queries`, `native_frame_overlap`, `efficiency_queue/shader/cache_io`, `native_write_tracker`, `native_vr_body` and `native_display_resolution` pass. `gambit_shader_tests` did not compile for Android already before this branch: `std::jthread` is missing from the NDK's libc++.

### Faster method from here on

From here each configuration gets 2 runs of 40 s after 20 s of warm-up, instead of 3 of 60 s. Variants that an environment variable switches are measured in series on the same build, with a control run in the same series.

### Measurement incident (corrected)

The first batch of environment variants was wrong: the game saves the `RBREW_RENDER_RESOLUTION` override in `settings.ini`. After the 540p trial, every following run (no upscaling, no anti-aliasing, sustained clocks) ran at 540p and seemed to give +5 %. Those numbers were thrown away. The setting went back to `720p`, and `quest-bench.sh` now saves and restores `settings.ini` and `vr.ini` around every run (`9837de1`). All numbers below come from the batch redone at 720p.

### Variant batch (same build, 720p, 2 runs of 40 s each)

Control: 44.81 / 43.56 at the start of the batch and 43.67 / 44.00 at the end, mean **44.0 FPS**, P95 28.2 ms, GPU 0.64, CPU 0.81. Start and end match: no thermal drift (38–39 °C).

| # | Variant | FPS (runs) | Mean | Δ | P95 | GPU | Verdict |
|---|---|---|---|---|---|---|---|
| 6 | Spatial upscaling off (`RBREW_VR_UPSCALE=0`) | 44.21 / 45.03 | 44.6 | +1 % | 27.8 | 0.64 | Noise: upscaling costs ~0. **Stays on** |
| 7 | Edge smoothing off (`RBREW_VR_ANTIALIAS=0`) | 43.93 / 44.36 | 44.1 | 0 % | 27.7 | 0.64 | Costs ~0. **Stays on** |
| 8 | Sustained clocks instead of boost | 43.49 / 44.13 | 43.8 | −0.5 % | 28.1 | 0.65 | No measurable difference in 40 s. Boost stays (long sessions to check) |
| 9 | Texture rebind fast path also with pending stream-out (when they do not overlap) | off: 43.29 / 44.42 | 43.9 vs 44.0 | <1 % | — | — | **DROPPED**: noise, code removed |
| 10 | 540p resolution (720×720) | 46.45 / 46.14 | 46.3 | +5 % | 26.6 | 0.60 | The game is CPU-bound, so lowering gives little. 720p stays |
| 10 | 1080p resolution (1440×1440) | 37.61 / 39.01 | 38.3 | −13 % | 31.4 | 0.72 | Sharper but costs 13 %. In the menu, not the default |
| 11 | Minimum anisotropy 4x | 42.08 / 41.71 | 41.9 | −5 % | 28.8 | 0.67 | **KEPT as an option, off** (`0ea9ddc`) |
| 11 | Minimum anisotropy 16x | 43.72 / 42.18 | 43.0 | −2 % | 28.7 | 0.66 | Costs 2–5 % (4x and 16x overlap within noise) |
| 12 | Generated code at `-O2` instead of `-O3` | 43.21 / 43.75 | 43.5 | −1 % | 28.4 | 0.64 | **DROPPED**: no gain, worse 1 % low (25.6 vs 27) |

Notes:

- **Anisotropy.** In the VR menu: *Texture filtering*, game default / 2x / 4x / 8x / 16x. It applies at once and only to linear samplers with mipmaps. The game usually asks for 1x, so the plaza floor and walls seen at an angle are blurry. Worth trying 4x in the headset and keeping it if the sharpness is worth ~5 %.
- **Resolution per eye.** There is GPU headroom (0.64 at 545 MHz), but more pixels give no more FPS: the CPU is the limit (render and game threads). At 1080p the GPU rises to 0.72 and the game drops 13 %, because the render thread also pays for larger targets (copies, resolves).
- **4x MSAA.** Not tried, and not safely tryable in this session. The game draws into emulated GX2 render targets that it reads back as textures (EFB copies, post-processing, depth converted to colour). Real MSAA needs multisampled targets, a resolve at every copy and shaders that sample MSAA. It is an architectural change of the renderer, not a flag. On Adreno the GPU cost would be low, but the risk of breaking ink and post-processing is high. The compositor's edge smoothing (exp. 7) is already on and free.
- **Multiview / stereo.** Not applicable: the port shows the same image to both eyes (mono rendering). Multiview only helps with real stereo.
- **Fixed foveated rendering.** Not applied: the GPU is not the bottleneck (64 %), so foveation would give no FPS. It would only help to raise the resolution at the same cost, and exp. 10 shows that 1080p costs mostly CPU.

### 13. ThinLTO on the runtime only (renderer, OS HLE) — **DROPPED**

`-flto=thin` on `gambit_runtime` and at link, with the generated code excluded (it used to make `lld` fail). Build 322 s. Result 43.58 / 42.91 (mean 43.2) against the control's 44.50 / 44.80 (mean 44.7): −3 %. Never committed. PGO was not tried at this point (see experiment 30 below).

### 14. Shader compilation stutter: cache and warm-up — **measurement, no change**

First 45 s from launch (title, then plaza), from the game's CSV:

| State | Compilations | Shader wait | Frames >50 ms | Frames >100 ms | Worst frame |
|---|---|---|---|---|---|
| Warm cache (`files/vulkan_cache`) | 0 | 0 ms | 8 | 2 | 207 ms |
| Empty cache (new folder, `RBREW_VK_CACHE_DIR`) | 537 | 33,030 ms | 14 | 9 | **29,266 ms** |
| Second start on the same cache | 29 | 2,159 ms | 14 | 11 | 670 ms |
| Warm cache, warm-up off (`RBREW_SHADER_WARMUP=0`) | 0 | 682 ms | 7 | 3 | 866 ms |

- The persistent pipeline cache and the warm-up already exist and work: with a warm cache there are no compilations. The warm-up also removes the remaining waits (worst frame from 866 to 207 ms), so it stays on.
- **Open problem:** the first start on an empty cache blocks one frame for 29 s. Also, after a cold start ended with force-stop, 29 compilations remain: `pipelines.bin` is saved only after 10 s without new pipelines (`autosave_loop`), so quitting during a burst of compilations loses the work. Possible fixes, not done in this session: also save on the Activity's `onPause`, and move first-start compilations out of the frame (already asynchronous for recurring draws, synchronous for new ones).

### Code: cleanup (`078b648`)

- The 2,042 `-Wparentheses-equality` warnings come from the generated C++: the emitter writes `if ((a == b))`. They are harmless and were silenced on the generated target only. The build now has **0 warnings**, against 2,048.
- The 4 remaining warnings (`-Wexceptions`, `-Wswitch`) were in the third-party Cemu decompiler, which stays as it is. Our own code had no warnings with the project's flags.
- A pass with `-Wunused*` on our code found 4 unreferenced renderer symbols, now removed. About 200 other notices are variables used only in logs (compiled out in the APK) or HLE implementations of Wii U APIs that Splatoon does not import: left, since removing them changes nothing and breaks the diagnostic builds.
- `rbrew_call_indirect_mem` (1.4–2.4 % of the game thread) is already a direct table lookup. The cost is the indirect jump itself: nothing to gain there.

### Benchmark finding: title instead of the playable plaza

Screenshots showed that the script with A stayed on the **title screen** ("Press ZL + ZR"). The title shows the plaza in 3D with a camera flight (~3,300 draws, the same stream-outs), but it is not the first-person game. Experiments 1–14 were all measured there; the comparison between variants stays valid, since the scene was the same for all. The script now presses ZL+ZR and recognises the playable plaza by more than 4,500 draws per frame. Below, the final comparison redone in the real plaza: character still at the spawn, first-person view following the headset on the desk, **~6,200 draws per frame**.

## Final result — playable plaza, first person, 720p, 120 Hz

Baseline = APK rebuilt from the starting commit `7e29056`. Final = this branch. Same scene, 3 runs of 40 s each.

| | FPS (runs) | Mean FPS | P95 | 1 % low | Hitches >50 ms / 40 s | Stale/s | GPU | CPU |
|---|---|---|---|---|---|---|---|---|
| Baseline `7e29056` | 21.41 / 21.64 / 21.52 | 21.5 | 52.3 ms | 15.7 | ~97 | 1.3 | 0.50 | 0.60 |
| **Final** | 28.75 / 29.49 / 28.43 | **28.9 (+34 %)** | **41.1 ms** | **20.0** | **~3.7 (−96 %)** | 0.7 | 0.64 | 0.77 |
| Final + anisotropy 4x | 27.91 / 28.05 | 28.0 (−3 %) | 43.0 ms | 16.9 | ~12 | 0.6 | 0.65 | 0.78 |

On the title plaza (exp. 1–14): baseline 33.1 FPS, final 44.0 FPS (+33 %).

Screenshots (game frame dumps, 960×960, title plaza, same view): `docs/screenshots/plaza-aniso-off.png`, `docs/screenshots/plaza-aniso-16x.png` and the comparison `docs/screenshots/plaza-aniso-compare.png` (top: game default, bottom: 16x). 3.2 % of the pixels change by more than 3 %: mostly the panels and the distant floor, which become sharper.

## Summary

**Improvements by impact**

1. Submit every 300 draws on Android (exp. 2): +23 %. The GPU works while the CPU records.
2. Asynchronous submit on the recorder thread (exp. 5): +3.4 % and −60 % stale compositor frames.
3. Stream-out publication tied to the exports' submission only (exp. 1): +3 %. It is what lets the other two work.
4. Anisotropy option in the VR menu, off by default: sharpness for 3–5 %.
5. A warning-free build and a little less dead code. No performance effect, by design.

**What did not work:** frame overlap with stream-out, early submit of exports, texture fast path with stream-out, `-O2`, ThinLTO of the runtime. All were noise or worse.

**Not worth touching (for now):**

- Resolution, upscaling, smoothing and foveation: the GPU is not the limit, so lowering them gives little, and upscaling and smoothing are already free.
- Refresh 90 against 120 Hz: no measurable difference.
- Indirect dispatch: already optimal.
- MSAA: too invasive for the visual gain, see above.
- Multiview: there is only one viewpoint.

The bottleneck is now the CPU: the render thread (draw translation in `issue_draw_program` and `build_stage`) and the game thread. The next big step would be less work per draw in the renderer, not the GPU.

**To check while wearing the headset:** how stale frames feel (now 0.7/s in the real plaza), anisotropy 4x, and a long session for temperature.

---

# Night session, 6–7 December 2026 (branch `main`)

## Method

- **The player's settings**, not those of the earlier log: the headset's `settings.ini` with the **1080p** preset (render target 1440×1440), anisotropy **4x**, Shader Quality 0, 120 Hz, upscaling and smoothing on. `quest-bench.sh` saves and restores them around every run.
- **Display brightness at minimum** (`screen_brightness=1`), headset always on (`svc power stayon true`, longest screen timeout, `prox_close`).
- **News skipped at start.** A patch in the rev16 manifest (`0x027F6838 = li r3, 0` / `blr`), a port of the Cemu "News Skip" mod to v288 (GameBanana 478604): the "is there news to show?" function always answers no. The benchmark script now only presses ZL+ZR at the title.
- **Repeatable head rotation.** `RBREW_VR_TEST_TURN=<degrees/s>` turns the view without a controller, like a head turning fast. Used at 180°/s.
- **Spikes.** `PROFILE=1 scripts/quest-bench.sh` also records `simpleperf` with a monotonic clock. `scripts/quest-spike-report.py` assigns each sample to the CSV frame it falls in and compares slow frames (>45 ms) with normal ones, per thread and per function (`--average` for the mean cost).
- **Visual check.** `scripts/quest-shots.sh` saves the game frame (and with `GAMEPAD=1` the GamePad's) at fixed frames. Every renderer change was checked over several starts.
- Alternating before/after runs on the same build, through an environment variable when possible. Noise between runs of the same build reaches ±5–10 %, so small changes were also checked on the CPU time per frame of the thread or function in the profile.
- **Beware of variables read in static initialisers.** `rbrew_env` is applied after the library is loaded: a variable read by a namespace-scope static initialiser does not see the value passed at start. A first A/B on the sweep compared two identical configurations for this reason, and was redone.

## Where the time went (still plaza, 1080p, before the changes)

- 23 FPS, ~6,500 draws per frame. Frame time follows the number of draws almost linearly (~6.6 µs per draw). Turning the head towards the centre of the plaza drops towards 20 FPS.
- Off-CPU profile: the render thread spent ~25 % of the frame waiting in `flush_streamouts → wait_serial` for the GPU at every `GX2DrawDone`. The game thread waited ~47 % for it. GPU busy only ~55 % (`ovrgpuprofiler`), CPU and GPU in series.
- The app can only use **3 cores (3–5)**.
- Every ~4 s a display-list sweep frees ~25,000 lists and ~160 MB. Resident lists stayed between 700 and 870 MB: ~40 MB/s of commands created and destroyed. Slow frames cluster at the rhythm of the sweeps.

## Experiments

| # | Change | Measurement | Verdict |
|---|---|---|---|
| 1 | Stream-outs published one frame later at `GX2DrawDone` (they are per-object ambient light read from a 3D texture, which the game double-buffers and reads a frame later) | 22.6 → 24.9 FPS (3+3 runs) | **KEPT** (`9cb6184`) |
| 1b | Texture-bind shortcuts tied to the real overlap with the exports | Blurred band in 2 starts of 5 | **DROPPED** |
| 2 | No GPU wait at `GX2DrawDone`: vertex fetch looks only at the slots it reads; a stream written by a pending export is read from the export's GPU buffer; set-aside exports published when the GPU finished them; "one frame in flight" counted in presentations (the game calls `DrawDone` before and after the TV presentation) | Render-thread GPU waits from ~10 ms to 0 per frame; 22.3 → 25.6 FPS | **KEPT** (`3be1ac9`) |
| 3 | Display-list worker at low priority (it inherited −8 from the thread that created it) | 25.5 against 26.1 FPS, noise or worse | **DROPPED** |
| 4 | The display-list builder keeps its capacity up to 32,768 commands (above 4,096 it dropped it, and plaza lists are longer) | Game thread 28.8 → 27.4 ms/frame; reallocations 1.29 → 0 ms | **KEPT** (`28f4ab9`) |
| 5 | Address range of pending exports to reject overlap checks at once (a cost introduced by item 1) | `streamout_pending_overlaps` 1.05 → 0.29 ms/frame | **KEPT** (`d06803c`) |
| 6 | Sweep disabled (measurement only) | List memory rises to ~2 GB, 18–22 FPS | The sweep is essential |
| 7 | Sweep in smaller steps (128 lists/ms, 2 MB scanned per pause) | 24.4 against 26.5 FPS: sweeps finish later and more memory remains | **DROPPED** |
| 8 | Long lists (>512 commands, rebuilt every frame) only in baked form, without the `Command`s (about 1/5 of the memory, freed without visiting the commands) | 26.0 → 28.5 FPS; frames >50 ms 108 → 47 per 40 s; P95 56 → 48 ms | **KEPT** (`97af6c6`), regression test in `test_write_tracker` |
| 9 | Frame overlap off again when the game uses stream-out (item 1 had turned it back on) | Correctness: with item 2 the TV view showed, in ~1 start of 6, the GamePad map blurred over the plaza (6 of 36 starts; 0 of 21 with the old wait or without overlap; 0 of 13 on the starting build). Same FPS (27.6), P95 49 → 43 ms, frames >50 ms 43 → 11 | **KEPT** (`57b16f5`) |
| 10 | Reorder `Command`'s fields to touch one cache line on destruction | Computed, not implemented: with 160 bytes per element the starts fall at offsets 0 and 32, same average (1.5 lines) | **DROPPED** |

Other observations:

- Resolution 960×960 against 1440×1440 on the same build: 27.3 against 25.4 FPS (+7 %). The GPU is not the main limit.
- `Gambit_fn_02829C54` (the most expensive on the game thread) is generic game logic, a loop over objects with virtual calls: nothing to replace with a hook.
- Meta's system telemetry (`OVR::RuntimeTel`) reads files during slow frames (+3 ms): outside our control.
- The configured online server (`92.4.210.35:60000`) stopped answering at about 03:40. The game stopped at the login screen even with `RBREW_OFFLINE=1`: fixed (`needs_startup_login`). The final comparison was made offline for both builds.

## Result of the night

Starting APK (`d40d5ee` + news skip + rotation test) against current `main`. The same player settings, offline (`RBREW_OFFLINE=1`) for both since the online server did not answer. 3 alternating runs of 40 s per case.

| Scene | FPS before (runs) | FPS after (runs) | Mean | P95 | P99 | 1 % low | Frames >50 ms / 40 s |
|---|---|---|---|---|---|---|---|
| Still plaza | 22.23 / 22.67 / 25.23 | 27.68 / 28.08 / 27.32 | 23.4 → **27.7 (+18 %)** | 50.6 → 42.9 ms | 57.5 → 48.8 ms | 13.3 → 18.7 | 60 → **9** |
| Rotation 180°/s | 31.60 / 32.11 / 32.67 | 40.69 / 40.91 / 42.27 | 32.1 → **41.3 (+29 %)** | 45.5 → 36.8 ms | 52.0 → 41.7 ms | 18.1 → 21.9 | 23 → **2** |

GPU from ~0.67 to ~0.78 utilisation: CPU and GPU now work in parallel. Graphics untouched: same settings, and a visual check over 8 starts of the final build.

**Still open:** "break something / splat / get splatted" was not measured in a match, since the plaza has no enemies. The GamePad menu in the plaza has the Octo Valley (touch ≈ 512, 54) and Battle Dojo (≈ 534, 331) buttons, reachable with `RBREW_INPUT_SCRIPT`: that is the way to a repeatable benchmark with enemies and balloons. The display-list sweep remains the main source of the remaining slow frames, with a scan and free every ~4 s.

**Pre-existing bug found (not fixed):** in Octo Valley, offline, touching a Super Jump icon on the GamePad map freezes the game. The game thread runs at 100 % forever in `Gambit_fn_02791888`, a loop over one of the game's linked lists that has closed on itself, while every other thread is idle. Reproduced identically on the starting and final builds (last saved frame 2160, touch at frame 2200). Without the touch, the Octo Valley hub runs normally. Script: plaza, touch "Octo Valley" at (512, 54) at frame 1100, touch the icon at (404, 210) at frame 2200.

**Long session, final build** (10 minutes in the plaza, offline): 27.9 FPS mean, between 27.4 and 28.2 FPS per minute, P95 42.2 ms. Temperature steady at 40 °C. Resident display lists between 629 and 855 MB, no growth. Frames over 50 ms: 38 in the first minute, then 7–18 per minute.

**Where the time goes now** (final build profile, still plaza): render thread 29 ms of CPU per frame (`issue_draw_program` 4.6, `build_stage` 2.8, `use_recording` 1.9, `gx2_render_upload_texture` 1.8, `replay_baked` 1.7, `call_display_list` 1.7), game thread 24 ms, recorder 12 ms. The limit is now the render thread. In the remaining slow frames, the display-list sweep (+10 ms on its thread) and Meta's system telemetry (+5.6 ms) weigh most. Possible next steps: per-draw work on the render thread; sweep scanning only the pages written since the last sweep; `count_list_queries` (1.2 ms/frame on the game thread, with a mutex and a hash for every list call).

**Submit every N draws, retuned after the changes** (offline, 2 runs per value): 200 → 28.65 / 29.40 FPS, 300 → 28.19 / 28.42, 500 → 28.35 / 27.82. 200 is ~2.5 % above 300, within noise, with more stale compositor frames (0.4–0.8/s against 0.0–0.1). **No change**: 300 stays.

---

# Black edges when turning the head (7 December 2026, afternoon)

## Measurement

The Quest's compositor shows the game's last image rotated towards the current head. If the head has turned away from the pose the game rendered with, part of the view falls outside the image: black.

- **`RBREW_VR_TEST_TURN` now turns the head, not only the game's view.** The game receives the rotated head, and the layer is presented where a really turning head would see it (on the desk the real head is still). The benchmark now also reproduces reprojection and edges. `RBREW_VR_TEST_SWING=<degrees>` swings left and right at the same peak speed, accelerating and braking like a real head. The load on the game is the same as the old test (the view turns at the same speed).
- **`vr turn` line in the perf log** (every 2 s), summarised by `quest-bench-summary.py`: the age of the image at the first refresh that shows it, the angle between the layer and the head that sees it (offset), and the **degrees of the eyes' view left black** (`hooks/vr_latency.h`, `uncovered_degrees`, from the real eye FOVs read with `xrLocateViews`).
- **Quest 3S eye FOV:** outer 49°, inner 45°, up 48°, down 50°. A layer at 95° covers 47.5° per side: **even with a still head, 2.5° at the bottom and 1.5° on the outer side stay black** in every frame.

## Experiments

| # | Change | Measurement (3 alternating runs per case, 1080p, offline) | Verdict |
|---|---|---|---|
| 1 | **Head prediction.** The game receives the head rotated forward (headset angular velocity) by how long the pose → display path really takes, measured at every refresh (moving average; stalls barely move it). Option `predict` (`RBREW_VR_PREDICT`), 1 = the whole measured delay | Rotation 180°/s: mean offset 6.76 → **1.62°**, mean black degrees 9.30 → **3.56°**. Swing ±45°: offset 5.24 → **1.26°**, black 7.27 → **3.22°**. Same FPS (46.9 / 46.1 and 35.5 / 36.2, noise). The maxima (15–23°) remain tied to stalls of 100–190 ms, during which the image stays still anyway | **KEPT** |
| 2 | **Edge that repeats the image (overscan).** The layer's swapchain is larger than the game image and the layer covers 6° more per side; pixels outside the image repeat its edge (clamp in the upscale shader, which at 1:1 copies pixels unfiltered). No extra draw for the game. Option `overscan` (`RBREW_VR_OVERSCAN`, degrees, 6 by default), in the VR menu as "Edge fill" | Rotation 180°/s (with prediction): mean black degrees 3.59 → **0.05°**, display frames with black 100 % → **4 %**. Still head: 2.50° → **0**. FPS 31.56 → 31.38 still (±0.35 between runs) and 46.65 → 46.22 turning, GPU 0.80 / 0.86 in both. Compositor screenshots when still: same framing and sharpness | **KEPT** |
| 3 | Drain the recorder before taking the queue lock in `present()`: the hypothesis was that the XR thread (`xrBeginFrame`/`xrEndFrame`) waited for that lock and missed refreshes | Lock wait in the XR loop was already 0.01 ms on average (max 0.3–2.6 ms) without the change; stale frames 24.2 → 18.3/s, FPS 46.65 → 45.93, noise. The XR loop runs at ~103 Hz instead of 120 during rotation for another reason | **DROPPED** |

Prediction and edge together: turning at 180°/s, the black part goes from a mean 9.30° in every frame (rotation, with neither) to a mean 0.05°, present in 1 frame in 25. The remaining peaks coincide with the game's stalls (100–190 ms with the same image), which neither change can cover.

## Render thread, the same afternoon

Profile of the build with prediction and edge (still plaza, 1080p): render thread 25.8 ms of CPU per frame, game thread 22.2, recorder 10.6. The most expensive lines in `issue_draw_program` and `build_stage` were hash-table lookups: meshes (`CachedVertexBuffer`, 1.05 ms/frame), uniforms (`UniformKey`, 0.5 ms) and pipelines (a 957-byte key built, compared and copied on every miss of the 64-entry cache, 0.3–0.8 ms). The plaza uses thousands of meshes and hundreds of pipelines per frame: the caches in front of the tables (32, 64 and 256 entries) missed almost always.

Method: A/B with `PROFILE=1`, 3 alternating runs per side, comparing the render thread's CPU time per frame (steadier than FPS for small changes). **Do not rebuild while a profile is running:** `report-sample` symbolises with the library on disk (a first A/B was redone because of this).

| # | Change | Measurement | Verdict |
|---|---|---|---|
| 4 | Larger direct-mapped caches in front of the tables: meshes 32 → 8192 entries, pipelines 64 → 1024, uniforms 256 → 2048, with a multiplicative hash. Sizes from `RBREW_VBO_MRU`, `RBREW_PIPELINE_MRU`, `RBREW_UBO_MRU` | Render thread 26.74 / 26.39 / 26.33 → **25.21 / 25.67 / 25.66 ms** per frame (mean −0.98 ms, −3.7 %); FPS 30.28 → **31.07** (+2.6 %). `issue_draw_program` 4.23 → 3.77 ms, `build_stage` 2.73 → 2.47. The mesh cache alone was not distinguishable from noise (25.80 → 25.65) | **KEPT** |
| 5 | **Untracked uniform blocks verified once per batch even with pending stream-out.** Before, with a pending export (almost always in the plaza after the night of 6–7), the block's bytes were compared with the copy at every bind: export publication writes guest memory without going through the write watch. Now the verification ID changes at every new batch and every publication (`uniform_verify_id`), so it stays exact. `RBREW_UBO_PUBLISH_EPOCH=0` returns to continuous comparison | `__memcmp` on the render thread 1.28 / 1.18 / 1.33 → **0.66 / 0.66 / 0.67 ms** per frame; render thread 25.24 → 25.01 ms mean, FPS 31.39 → 31.50 (noise). Visual check over 5 starts (10 frames): no difference, character lighting normal | **KEPT** |
| 6 | **Lists called by ID from the render thread: replay from the cache entry without copying the `shared_ptr`s** (two atomic refcounts per call, on blocks shared with the game thread), cache 64 → 1024 entries (`RBREW_DL_MRU`). The entry an outer list is replaying is not replaced by the lists it calls | `call_display_list` + `use_recording`: 3.22 ms per frame (previous build, 3 runs) → 2.86 (new path, 64 entries) → **2.69** (1024 entries). Render thread 25.01 → 24.91 / 24.62 ms, noise. Most lists are new every frame, so the larger cache helps little: the remaining cost is each list's first call | **KEPT** (small) |
| 7 | **Sweep scan with NEON** (16 words per step, one cache line). On ARM `mark_tags` was scalar: only x86 had the SSE path. `RBREW_SWEEP_SCALAR=1` returns to the scalar loop | Sweep thread 1.58 / 1.70 / 1.59 → **0.43 / 0.48 / 0.45 ms** of CPU per frame (−72 %); FPS 31.31 → **32.00** (all 3 runs above the 3 scalar ones), P95 38.2 → 36.2 ms. List memory stable (546–815 MB against 574–861): the sweep frees as before | **KEPT** |

During a head swing (±60° at 90°/s peak) with prediction and edge: **0.00° black even at the maximum**, mean offset 0.5°. The remaining slow frames came from the display-list sweep (+21 ms of CPU on its thread in slow frames), Meta's telemetry (`OVR::RuntimeTel`, file reads) and spikes in the game logic (`Gambit_fn_02829C54`).

Off-CPU profile of the plaza (`simpleperf --trace-offcpu`): the game thread spends ~22 % of its time in `GX2DrawDone` (`gx2_native_gpu_finish`) waiting for the render thread to drain the queue; the render thread is runnable but without a CPU for much of its waiting time (3 cores for game, render, recorder, XR, audio, sweep). Taking wasted CPU away from the other threads helps the render thread.

| # | Change | Measurement | Verdict |
|---|---|---|---|
| 8 | Recorder: wait for the queue lock with a short spin and then 50 µs sleeps instead of `sched_yield` in a loop | `sched_yield` 1.36 → 1.35 ms per frame, render thread 25.25 → 25.46 ms, FPS 31.78 → 31.33: no effect. The `sched_yield` in the profile comes from libc++'s internal backoff in `std::atomic::wait` (render thread waits, `record::drain`, `GX2SwapScanBuffers`, `GX2DrawDone`), not from that loop | **DROPPED** |
| 9 | `xr-frame` thread at higher priority (nice −15 instead of −8, checked with `ps`) for the refreshes missed during rotation | Stale frames 21.8/s, as before: the XR loop does not lack CPU. More likely the new image has not finished on the GPU at the refresh (the swapchain copy comes after the whole queued game frame); the compositor still reprojects the previous image with the updated head | **DROPPED** |

Tuning (2 runs per case, same build):

| Trial | Measurement | Choice |
|---|---|---|
| Prediction share 0.8 / 1.0 / 1.2 (swing ±45° at 180°/s, no edge) | Mean offset 1.37 / **1.12** / 1.45° | 1.0 |
| Edge 6 / 8 / 10° at 240°/s | Refreshes with black 10.9 % / 2.6 % / **0.35 %** (0.14 / 0.05 / 0.01° mean); FPS 47.90 / 47.41 / 46.99, GPU 0.85 / 0.84 / 0.87 (noise) | 10° |
| Edge 6 against 10°, still plaza (3 runs) | 32.59 against 32.83 FPS, GPU 0.81 in both | no cost |

| # | Change | Measurement | Verdict |
|---|---|---|---|
| 10 | Recorder: wait for new work with a direct futex instead of `std::atomic::wait` (which first polls and calls `sched_yield` for tens of µs every time the thread runs out of work) | Recorder CPU 10.84 / 10.77 / 9.85 → 9.27 / 9.12 / 9.09 ms per frame (`sched_yield` 1.3 → 0 ms), but the game thread rises by ~1 ms (22.2 → 23.5) and FPS stays the same (31.2 / 31.3 / 33.5 against 31.2 / 31.8 / 31.6) | **DROPPED** |
| 11 | **Pending-export check only on the bindings the program reads.** At every draw with pending exports, `flush_streamouts_for_draw` compared all 32 uniform banks and all bound textures; now only the banks and textures of the two stages (`live_banks`, `live_textures`; the geometry shader generated for rectangles reads no resources). `RBREW_XFB_ALL_BINDINGS=1` returns to the full check | `issue_draw_program` 3.74 / 3.77 / 3.77 → **3.06 / 3.35 / 3.24 ms** per frame; render thread 25.29 → **24.50 ms** (−3.1 %); FPS 31.71 → **32.23**. Visual check over 5 starts (10 frames): identical, character lighting as before | **KEPT** |
| 12 | Render thread at higher priority than the game thread (nice −12 against −8, checked with `ps`): the off-CPU profile showed it runnable but without a core ~15 % of the time | 33.23 / 33.09 / 35.41 against 33.42 / 33.73 / 32.67 FPS: the mean difference (+0.6) comes from a single run | **DROPPED** |
| 13 | **The camera reads the latest head** (`view()` rereads the pose the XR thread updates at every refresh, instead of the one read with the input at the start of the frame). `RBREW_VR_LATE_HEAD=0` returns to reading it with the input | Swing ±45° at 180°/s, no edge, 3+3 runs: image age **33.60 → 30.13 ms**; offset 1.12 → 1.09° (prediction already compensated it); FPS 36.5 → 37.8 (noise). It matters mostly for head position, which is neither predicted nor corrected by the compositor | **KEPT** |

**Long session, final build of the afternoon** (`a2ca37f`, 10 minutes in the plaza with the head swinging ±60° at 150°/s peak, offline): 39.4 FPS mean, between 39.0 and 39.7 each minute after the first (41.4); 8 frames over 50 ms in 10 minutes, maximum 58 ms. **Black: 0.00° for the whole session, even at the maximum**; mean offset 0.83°. Temperature steady at 40 °C, thermal state 0.

**Visual check outside the plaza:** Octo Valley hub (touch on the GamePad button at (512, 54) at frame 1100, frames 1800 / 2100 / 2400), the same build with all the afternoon's renderer changes turned off by the variables (`RBREW_VBO_MRU=32;RBREW_PIPELINE_MRU=64;RBREW_UBO_MRU=256;RBREW_UBO_PUBLISH_EPOCH=0;RBREW_DL_MRU=64;RBREW_XFB_ALL_BINDINGS=1;RBREW_SWEEP_SCALAR=1`) and on: the same images (only the ink colour changes, random at every start).

## Result of the afternoon

The morning's APK (`3b6d062`) against the final `main` (`4b20760`), installed in turn on the same headset, player settings, offline.

| Scene | FPS before (runs) | FPS after (runs) | Mean | P95 | Black while turning |
|---|---|---|---|---|---|
| Still plaza | 30.73 / 31.21 / 30.90 | 33.82 / 31.90 / 33.37 | 30.95 → **33.03 (+6.7 %)** | 38.2 → 36.2 ms | 2.5° always → **0** |
| Rotation 180°/s | 45.61 / 44.98 | 47.48 / 47.42 | 45.30 → **47.45 (+4.7 %)** | 32.7 → 31.5 ms | 9.3° mean in every refresh → **0.00°** mean (0.05 % of refreshes, max 1.2°) |

The morning's build has no black measurement: the 9.3° comes from the new build with `RBREW_VR_PREDICT=0;RBREW_VR_OVERSCAN=0`, which presents the layer as before.

**Open:** during rotation, stale compositor refreshes are 28/s with the final build against 11/s with the morning's. The cause is not proven: with the new synthetic rotation they were already 18–24/s even without the edge (experiment 3), the measurements vary a lot between runs (±18/s), and the GPU rises from 0.84 to 0.87 (larger swapchain with the edge). In those refreshes the compositor reprojects the previous image with the updated head, so rotation should stay smooth: to check while wearing the headset. Direct check on the same build, rotation 180°/s, 3+3 runs: without edge 25.5 / 23.2 / 27.2 stale/s, with a 10° edge 21.9 / 24.0 / 0.7. **The edge does not cause them**; the runs are bimodal (≈0 or ≈24/s), as if it depended on the phase between the game's ~47 FPS and the display's 120 Hz. FPS 47.78 against 47.99. The rest of the render thread is dominated by cache misses on thousands of meshes and uniforms per frame: bigger changes are needed (draw state resolved per list).

| # | Change | Measurement | Verdict |
|---|---|---|---|
| 14 | Drain the recorder before the lock in `present()`, remeasured on stale frames (4+4 runs, rotation 180°/s) | Stale 32.4 / 31.0 / 27.8 / 28.5 → 25.3 / 27.0 / 30.3 / 25.2 per second (overlapping ranges); FPS 47.53 against 47.44, image age 27.25 against 27.20 ms | **DROPPED** |

**Final build (`4b20760`), 5 minutes of swinging** (±60° at 150°/s peak): 39.38 FPS, P95 31.4 ms, 5 frames over 50 ms (max 69 ms); image age 28.7 ms (31.6 in the long session before the late head read); **black 0.00° even at the maximum**; stale 0.1/s. High stale counts only appear in continuous rotation at 180°/s, where the game runs at ~47 FPS.

| # | Change | Measurement | Verdict |
|---|---|---|---|
| 15 | Cache in front of the programs 128 → 2048 entries (`s_prog_mru`) | `resolve_active_program` 1.21 → 1.12 ms per frame; render thread 24.33 against 24.66 ms and FPS 32.7 against 32.1, noise | **DROPPED** |
| 16 | Mesh cache 2048 / 8192 / 32768 entries (2 runs, then 2 more for 8192 and 32768) | Render thread 24.69 / 24.62 / 24.41 ms; `issue_draw_program` 3.41 / 3.28 / **3.10 ms**; FPS 32.16 / 32.14 / 32.40. Small but consistent on the function; 512 KB of memory | **32768** by default |
| 17 | Uniform cache 2048 against 8192 entries (2+2 profiled runs) | `build_stage` 2.54 against 2.54 ms; render thread 24.71 against 24.57 ms, noise | stays **2048** |
| 18 | Pipeline cache 1024 against 4096 entries (4+4 profiled runs) | `issue_draw_program` 3.15 / 3.27 / 3.13 / 3.12 → **2.95 / 3.01 / 3.03 / 3.01 ms**; render thread 24.56 → 24.30 ms; FPS 32.22 → 32.47. ~4 MB of memory | **4096** by default |

## Draw-state reuse, step 0: how many draws repeat (7 December, evening)

A counter behind `RBREW_DRAW_REUSE_STATS=1` (`gx2_draw_repeats.h`, a `draw repeats` line in the perf log every 2 s). For every draw that reaches Vulkan two hashes are computed. The first describes the **state without data**: program, pipeline, targets, meshes (address, size and stride of the streams read), indices (address and count), textures and samplers. The second adds the **contents**: the uploaded copies of vertices and indices, and counts as changed if a vertex or texture upload happened since the previous draw. A draw "repeats" if the previous frame had a draw with the same hash. Offline, player settings, 2 runs per scene.

| Scene | Draws reaching Vulkan per frame | Same state | Same state and contents | FPS |
|---|---|---|---|---|
| Still plaza | 1760 | **99.2 %** | **90.2 %** | 34.1 |
| Rotation 180°/s | 960 | **91.0 %** | **75.1 %** | 47.4 |
| Octo Valley (hub) | 580 | **96.8 %** | **83.2 %** | 50.9 |
| Plaza, headset facing a wall (run 1 after restart) | 478 | 98.0 % | 66.9 % | 58.6 |

**Decision: go ahead** (the plan's threshold: 70 %). The counter costs nothing measurable (34.1 FPS against ~33 for the starting build).

**Correction to the plan:** the plaza's ~6,400 "draws per frame" are the game's GX2 calls (the CSV's `Draws` column). They include draws skipped before the renderer (conditional rendering) and probably those inside display lists counted twice. Those reaching `issue_draw_program` are **~1,770**, matching the GPU draw counter (`first at draw … of 1771` in the log). The translation cost per real draw is therefore ~4 times higher than estimated (≈5 µs for `issue_draw_program` + `build_stage` + `resolve_active_program`), and the ceiling in ms stays the plan's (~6–7 ms).

Octo Valley with `quest-bench.sh`: `TOUCH="1100:512:54" SCENE=3 MIN_DRAWS=1000`. The headset stays awake with `scripts/quest-awake.sh`, run once: the settings last until the headset restarts.

## Reuse, step 1: prefetch the next draw (branch `draw-reuse`)

The new profile of the still plaza (`reuse1-prof`, render thread 23.4 ms) shows that the hot lines of the translation are not repeated computation but **memory accesses that miss the cache**: the mesh cache (`vbo_mru` and node, 0.7 ms), pipelines (0.16), the program map (0.30), uniform maps (0.43), the index map (0.51), hashes of untracked vertices (0.29). A per-draw "kit" would again be data scattered in memory. A first trial, with zero risk for the graphics: every draw records the cache entries it reads, and at the start of draw *i* the entries read by draw *i+1* of the previous frame are prefetched (`gx2_draw_prefetch.h`, `RBREW_DRAW_PREFETCH`).

| # | Change | Measurement (4+4 alternating runs, profiled) | Outcome |
|---|---|---|---|
| 19 | Prefetch up to 8 lines of 64 bytes per entry, 24 entries per draw | `issue_draw_program` 2.95 → **2.46 ms**, but the prefetch loop costs 0.71 ms (stalls: ~100 prefetches at once) and `build_stage` stays the same (the 24 entries ran out before uniforms and textures). Render thread 22.91 → 23.40 ms, FPS 34.51 → 33.80 (noise) | **DROPPED** in this form |
| 20 | Prefetch limited to 1 or 2 lines per entry, 32 entries per draw (3 runs per configuration, alternating) | Render thread 23.53 → 23.36 (1 line) / 23.53 ms (2 lines); FPS 33.36 → 33.85 / 33.66. The prefetch loop always costs ~0.7 ms, as much as it saves. Code in the tag `archive/draw-prefetch` | **DROPPED** |
| 21 | Cache in front of the indices 16 → **8192 entries** (`RBREW_IDX_MRU`, multiplicative hash) | The index-map lookup (0.46 ms) disappears; render thread 23.53 → **23.15 ms** (23.29 / 23.15 / 23.02 against 23.36 / 23.29 / 23.94); FPS 33.36 → 33.84. 256 KB of memory | **8192** by default |

**Cores and clocks.** The game runs in the `immersive` cpuset = cores 3–5 (`/proc/<pid>/cpuset`, set by the kernel): on the Quest 3S no more than 3 cores can be used, and Meta documents no option to get more. During the benchmarks cores 3–5 peak at 2.208 GHz: that is the charging boost with the USB cable (level 6). Without the cable the sustained level is 4 (1.92 GHz), and the boost the game asks for (`boost=1`) is granted for at most 45 s at a time and 20 % of the time. **To measure without the cable** (ADB over Wi-Fi): the manifest entry `com.oculus.trade_cpu_for_gpu_amount = -1` takes the CPU to level 5 (2.05 GHz) by taking a level away from the GPU.

From the system log (`crcs`): the game asks for the boost, starts at level 8 and after ~10 s Meta removes it ("CPU 8 -> 4, CPU boost ran for too long … The boost must be disabled by the app"). From then on it stays at level 4; with the cable the clock still rises to 2.21 GHz.

| # | Change | Measurement | Verdict |
|---|---|---|---|
| 22 | **CPU level 8 forced** (`adb shell setprop debug.oculus.cpuLevel 8`, a Meta debug property: it lasts until restart, the app cannot set it). Cores 3–5 fixed at 2.36 GHz instead of 2.21 (with the cable) | With the cable, 3+3 alternating runs: 34.57 → **35.47 FPS** (+2.6 %), temperature 40 °C in every run. Without the cable the normal level is 4 (1.92 GHz): the gain should be much larger there, but it cannot be measured without ADB over Wi-Fi | to use by hand |
| 23 | Frame overlap also with stream-out (`RBREW_FRAME_OVERLAP_XFB=1`), remeasured now that the game (~22 ms) and the render thread (~23 ms) are about even | 3+3 alternating runs: 34.66 → 34.91 FPS (+0.7 %), but P95 33.8 → **37.8 ms** and more frames over 50 ms (1.3 → 3.0 per run). The 3 cores are already ~86 % busy (CPU 0.86): when the game stops waiting, the threads compete for the same cores and the frame does not get shorter | **DROPPED** (switch kept for trials) |

**Conclusion:** the limit is not a single thread but the **total CPU work** on 3 cores (~63 ms of CPU per ~29 ms frame, at 86 %). Overlapping or moving work between threads does not shorten the frame; it takes less work in total, on any thread, or higher clocks.

| # | Change | Measurement | Verdict |
|---|---|---|---|
| 24 | **Generated code without the `mem != nullptr` check** (`RBREW_GUEST_MEM_NONNULL`, a CMake option for `gambit_generated` only, ON by default). With `HYPER_OPTIMIZE` it was the last check left on every guest memory access: the never-taken fallback call (`rbrew_read32_checked`) forced the compiler to reload and store the game's registers in memory, even inside loops | Library 1.70 → **1.17 GB**. Plaza, 4+4 alternating runs between APKs: 34.59 → **35.25 FPS**, P95 33.9 → **32.4 ms**, frames >50 ms 1.75 → 0.25 per run, CPU 0.86 → **0.80**. **Octo Valley**, 2+2 runs: **52.01 → 57.48 FPS (+10.5 %)**, P95 21.3 → 19.4 ms | **KEPT** |
| 25 | **Recompiler: compare+branch fusion and dead `cr` writes.** The existing fusion never fired: the SO bit is generated as `so = xer; so = so >> 31` and the matcher only accepted `xer >> 31`. Fixed (unfused branches 370,000 → 43,900); then a liveness pass removes CR field writes overwritten before any read, with the volatile fields (CR0, CR1, CR5–CR7) dead at `return` per the ABI (`cr` writes 781,000 → 591,000) | Plaza 3+3: 35.76 → 35.22 FPS (noise). **Octo Valley** 2+2: 58.31 → **57.03 FPS** (−2 %), game thread 16.8 → 17.2 ms. The C++ compiler already fused compare and branch (`cbz`, `b.hs`); the new form rereads the operands at the branch and makes the code slightly worse. Code in the tag `archive/recompiler-dead-cr` | **DROPPED** |
| 26 | **Inline paired singles for the float case.** `psq_l`/`psq_st` (and the indexed and update forms) with a float GQR type load or store directly, always inline; quantised types go to an out-of-line copy (`rbrew_ps_slow`). Before, the body with every format was too big and the compiler did not inline it: ~2 ms per frame of calls across all threads, and every call forced the caller to save the game's registers | `gambit_guest_bench psq_equivalence` and `paired_equivalence` on the Quest: identical to the interpreter (11,008 cases, float and quantised). Plaza 4+4: 35.09 → 34.93 FPS (noise; the render thread limits there). **Octo Valley** 2+2: **56.96 → 59.19 FPS (+3.9 %)**, game thread 17.2 → 16.3 ms | **KEPT** |
| 27 | Lists replaced in the call cache released on the maintenance thread (`RBREW_DL_DEFER_RELEASE=1`, batches of 512, non-blocking send) | 3+3 profiled runs: `CallMru::operator=` 0.67 ms → 0 on the render thread, but render thread only 23.24 → 23.12 ms; FPS 34.16 → 34.45 (noise). On top of 28: 23.16 → 23.13 ms, nothing more. Code in the tag `archive/dl-deferred-release` | **DROPPED** |
| 28 | **Called list: no copy of the commands when the baked form exists.** `use_recording` shared both the commands and the baked form, but its user always replays the baked one: the extra copy only touched a reference count outside the cache, and another on release. Also removed two unused two-argument versions | 3 profiled runs per configuration: render thread 23.41 / 23.41 / 23.40 → **23.12 / 23.11 / 23.25 ms**; FPS 34.02 → 34.10 (noise) | **KEPT** |

**CPU level 8 for 10 minutes** (plaza, with the cable, build `89a7c13`, `debug.oculus.cpuLevel=8`): samples every 30 s, thermal state always 0, temperature steady at 40.0 °C, cores 3–5 fixed at 2.36 GHz for the whole run. **36.19 FPS mean over the 10 minutes**, P95 31.1 ms, 10 frames over 50 ms. No sign of throttling: `scripts/quest-awake.sh` now sets level 8 by default (`CPU_LEVEL=` to leave Meta's levels, `off` to restore everything). Without the cable it remains to be checked.

| # | Change | Measurement | Verdict |
|---|---|---|---|
| 29 | Compact cache in front of the dispatch table for indirect calls (buckets of 4 entries in one line, 2 MB, built once after registration). First version: occasional crash at start, because some registered addresses (0xC0007DD8) are past the end of the table; fixed with the bounds check (6 clean starts of 6) | Indirect calls **slower**: 0.18 → 0.31 ms per frame in Octo Valley, 0.37 → 0.65 in the plaza; FPS 57.86 → 57.26 and 34.21 → 34.21. The original table does not suffer as much as estimated: the hot targets stay in cache. Code in the tag `archive/indirect-call-cache` | **DROPPED** |
| 30 | **PGO (profile-guided optimisation) of the game library.** Generated code and runtime compiled with the profile of an instrumented build (`RBREW_PGO=generate`) run on the Quest in the still plaza, the rotating plaza and towards Octo Valley (`scripts/quest-pgo-train.sh`). The compressed profile is in the repository (`recompiler/port/pgo/splatoon-quest.profdata.xz`, 4.5 MB) and the build script uses it by itself (`PGO=off` to build without) | **Plaza** 3+3 runs alternating between APKs: 34.34 / 34.88 / 34.76 → **36.97 / 36.70 / 38.67 FPS** (34.66 → **37.45**, +8.0 %), P95 32.6 → 30.4 ms. **Octo Valley** 2+2: 58.88 → **59.59** (the 60 FPS ceiling), game thread 16.6 → 15.8 ms, 1 % low 43 → 47 FPS. The build with the repository's profile is bit-identical to the one measured | **KEPT** |

**Action scenario in Octo Valley** (`scripts/bench-inputs/octo-action.txt` with `INPUT_EXTRA`, after `TOUCH=1100:512:54`): 300-frame cycles of walking and shooting (ZR), strafing, swimming as a squid (ZL), jumping (B) and turning. Screenshots show ink on the ground and the character in different places. It is the closest to real matches that can be automated: the Battle Dojo needs a second controller. Without PGO against the first PGO profile, 2+2 runs: 56.97 against 56.20 FPS (±1.2), median 16.68 ms in both (the 60 FPS ceiling); no visible regression.

| # | Change | Measurement | Verdict |
|---|---|---|---|
| 31 | **PGO profile v2**: the Octo Valley action scenario added to the training (`quest-pgo-train.sh`, 4 scenarios) | Against profile v1, 3+3 runs in the plaza: 36.28 ± 0.47 → **36.61 ± 0.10 FPS**; action 2+2: 56.95 → 57.39 (noise), P95 24.1 → 21.1 ms | **KEPT** |

Note: in one action run a **645 ms** frame is the compilation of 3 new shaders (617 ms of waiting, the CSV's `ShaderCompiles`/`ShaderWait_ms` columns): an effect variant never seen before, independent of PGO. Synchronous compilation of new shaders remains an open problem for matches.

| # | Change | Measurement | Verdict |
|---|---|---|---|
| 32 | Frame overlap with stream-out (`RBREW_FRAME_OVERLAP_XFB=1`) remeasured on the PGO v2 build: the game thread (~16 ms) is now much lighter than the render thread (~22 ms) | 3+3 alternating runs: 36.11 → **37.91 FPS (+5 %)** in every round, but P95 31.2 → 32.8 ms and frames over 50 ms 0.33 → 2.0 per run; CPU 0.79 → 0.81 | under review (GamePad map glitch) |

## "Blurry far scene" glitch at start (night of 8 December)

In about **1 start in 8** the TV/headset view stays like this for the whole session: the near part (a step, the HUD) is normal, the world beyond a few metres disappears and a blurry, dark image takes its place (the "GamePad map blurred over the plaza" of `57b16f5`). The game itself draws much less (1,332 GX2 calls instead of ~6,300 in the first run of the evening of the 7th, 58 FPS). How to spot it in screenshots: mean frame brightness ~0.29–0.31 against ~0.41.

| Trial (frame 1600, `quest-shots.sh`) | Starts with the glitch |
|---|---|
| Frame overlap on (`RBREW_FRAME_OVERLAP_XFB=1`) | 0/12 + 3/24 |
| Normal build | **3/24** |
| ZL+ZR presses stopped at frame 870 (before the plaza) | 3/24: not the benchmark's input |
| Renderer changes of the 7th's afternoon off (caches, uniforms, exports, lists, indices) | 1/24 |
| VR camera changes of the 7th's afternoon off (`RBREW_VR_LATE_HEAD=0;RBREW_VR_PREDICT=0;RBREW_VR_OVERSCAN=0`) | 2/24 |

So it depends neither on frame overlap nor on the changes of these days. Hypothesis under review: the camera hook (`gx2_camera_hooks.cpp`, `MainCameraIdentity`) records as "main" the first two LookAt cameras whose eye is within 0.25 m of the player's. If in one start it recognises only one, or a wrong one, the head view goes to one camera and the game culls objects with the other: the far scene disappears for the whole session.

**Update (morning of the 8th):** with GamePad frames and the draw CSV, a start with the glitch (gl16) draws normally (6,466 GX2 calls) and the blurred background is the **plaza map of the GamePad**. The glitch is there from the first frame in the plaza. The camera hook is ruled out (the same cameras in clean starts and glitched ones), as is the port's post-processing (off with `shader_quality=0`). Likely cause: among several colour render targets that see the same memory, `gx2_render_upload_texture` binds the first in key order instead of the most recently written one. **Disproved later** (the glitch also with the fix, no texture with several candidates); traces of render targets, textures and cameras identical between clean and glitched starts. Paused; next lead: the stream-out exports (full notes in the tag `archive/dev-notes-2026-12-10`).
