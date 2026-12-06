# Registro prestazioni e grafica — Quest 3S (branch `improve/gfx-perf`)

Ogni esperimento è una modifica isolata, misurata sul visore con lo stesso benchmark. Verdetto: **TENUTO** (commit sul branch) o **SCARTATO** (revert o mai committato). I numeri sono misurati, non stimati; dove una misura non si poteva fare è scritto.

## Metodo

- **Visore.** Quest 3S (`340YC10G8B09ZC`), Horizon OS su Android 14, appoggiato fermo sulla scrivania, sensore di prossimità forzato (`am broadcast -a com.oculus.vrpowermanager.prox_close`). Nessuno lo indossa: la testa non si muove, quindi la scena è ripetibile.
- **Scena.** Piazza (scene type 2), punto di spawn dopo il titolo. `scripts/quest-bench.sh` avvia l'app con `RBREW_INPUT_SCRIPT` (impulsi di A per superare il titolo), aspetta 30 s in piazza a shader caldi, poi misura 60 s.
- **Fonti.** CSV del gioco (`RBREW_BENCHMARK_CSV`: frame time guest per frame, compilazioni shader), `VrApi` (GPU%, CPU%, frame stale del compositor, temperatura) e la riga `SplatPCPerf`. Riassunto con `scripts/quest-bench-summary.py`.
- **Metriche.** FPS di gioco = 1000 / frame time medio. *1% low* = FPS medio dell'1% di frame più lenti. *Hitch* = frame oltre 50 ms. GPU% e CPU% sono quelli riportati da `VrApi` (utilizzo, 0–1) al clock corrente.
- **Rumore.** Tre run della stessa build: 32,7 / 33,8 / 32,9 FPS (±1,7%). Una differenza sotto ~3% non è distinguibile dal rumore con 3 run.
- **Impostazioni del visore durante i test** (`settings.ini` / `vr.ini` sul Quest): preset 720p (render target VR 960×960), Shader Quality 0, refresh 120 Hz, boost on, upscaling spaziale on, antialias del compositor on.

## Baseline (HEAD `7e29056`)

| Run | FPS gioco | Medio | Mediana | P95 | P99 | 1% low | Hitch >50 ms | GPU% | CPU% | Stale/s |
|---|---|---|---|---|---|---|---|---|---|---|
| 1 | 32,67 | 30,61 ms | 30,05 | 35,74 | 39,47 | 23,8 FPS | 1 | 0,50 | 0,62 | 0 |
| 2 | 33,78 | 29,60 ms | 28,97 | 34,78 | 38,67 | 24,2 FPS | 0 | 0,49 | 0,63 | 0 |
| 3 | 32,86 | 30,43 ms | 29,71 | 35,22 | 38,22 | 24,3 FPS | 0 | 0,52 | 0,61 | 0 |
| **Media** | **33,1** | **30,2 ms** | | **35,2** | **38,8** | **24,1 FPS** | | **0,50** | **0,62** | **0** |

Altri dati della baseline:

- Draw call per frame in piazza: ~3.300. Compilazioni shader nella finestra misurata: 0 (cache calda).
- GPU a 545 MHz (livello boost; massimo del driver 640 MHz). Il compositor è sempre a 120 Hz senza frame stale: il compositor regge, il gioco no.
- Tempo di build: incrementale senza modifiche 5 s; build pulita della libreria del gioco (685 oggetti, `JOBS=10`): vedi sotto.

### Dove va il tempo (simpleperf, 10 s in piazza, `--trace-offcpu`)

| Thread | Tempo | Cosa fa |
|---|---|---|
| Gioco (codice ricompilato) | 36% del tempo fermo in `gx2_native_gpu_finish()` (`GX2DrawDone`) | aspetta il thread di render |
| Render | 33% del tempo fermo in `gx2vk::finish()` → `ioctl_kgsl_multiple_wait_timelines` | aspetta che la GPU finisca **tutto** il frame |
| Render | 27% in `gx2_render_draw_indexed` | traduzione dei draw |

`gx2_render_vk_finish()` fa un'attesa completa della GPU solo quando ci sono export di stream-out (transform feedback) in sospeso, per copiarne i risultati nella memoria guest. In piazza succede a ogni frame. Di conseguenza anche il *frame overlap* (`RBREW_FRAME_OVERLAP`) si spegne da solo al primo frame con stream-out, e CPU e GPU lavorano in serie.

## Esperimenti

