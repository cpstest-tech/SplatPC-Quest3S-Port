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
- Tempo di build: incrementale senza modifiche 5 s; build pulita della libreria del gioco (685 oggetti, `JOBS=10`, 16 core) **322 s**, con 2.048 warning del compilatore: 2.042 `-Wparentheses-equality` nel C++ generato, 4 `-Wexceptions` nel decompilatore Cemu e 2 `-Wswitch`.

### Dove va il tempo (simpleperf, 10 s in piazza, `--trace-offcpu`)

| Thread | Tempo | Cosa fa |
|---|---|---|
| Gioco (codice ricompilato) | 36% del tempo fermo in `gx2_native_gpu_finish()` (`GX2DrawDone`) | aspetta il thread di render |
| Render | 33% del tempo fermo in `gx2vk::finish()` → `ioctl_kgsl_multiple_wait_timelines` | aspetta che la GPU finisca **tutto** il frame |
| Render | 27% in `gx2_render_draw_indexed` | traduzione dei draw |

`gx2_render_vk_finish()` fa un'attesa completa della GPU solo quando ci sono export di stream-out (transform feedback) in sospeso, per copiarne i risultati nella memoria guest. In piazza succede a ogni frame. Di conseguenza anche il *frame overlap* (`RBREW_FRAME_OVERLAP`) si spegne da solo al primo frame con stream-out, e CPU e GPU lavorano in serie.

## Esperimenti

### 1. Stream-out: aspettare solo la submission degli export — **TENUTO** (`52d6da3`)

**Cosa.** `flush_streamouts()` aspetta il serial della submission che contiene gli export invece di `gx2vk::finish()` (coda vuota). `GX2DrawDone` pubblica gli export e poi tiene un frame in volo come già faceva senza stream-out. Aggiunti alla riga `SplatPCPerf` i contatori degli export.
**Perché.** I contatori mostrano 3 export per frame, pubblicati una volta per frame a `GX2DrawDone`, e gli export erano già stati inviati alla GPU in una submission precedente. Il primo export cade al draw ~816 di ~980.

| | FPS | P95 | 1% low |
|---|---|---|---|
| Baseline (3 run) | 33,1 | 35,2 ms | 24,1 |
| Esp. 1 (3 run: 33,07 / 34,62 / 34,54) | 34,1 | 34,2 ms | 24,4 |

Da solo vale circa +3%, al limite del rumore. Confermato con l'esperimento 2 attivo: submit ogni 200 draw con il vecchio wait completo (`RBREW_DRAWDONE_GPU_WAIT=1`) fa 40,1 FPS, con il nuovo 41,4 FPS. Tenuto perché è corretto, costa zero e lascia lavorare la GPU in parallelo.

### Prova: frame overlap anche con stream-out — **SCARTATO**

**Cosa.** Interruttore temporaneo che non spegneva il frame overlap quando il gioco esporta stream-out.
**Risultato.** 35,4 / 33,8 FPS (media 34,6, contro 34,1 dell'esp. 1), P95 peggiore (36,8 / 38,3 ms) e 2–8 hitch per run. Nessun guadagno e rischio di correttezza: il gioco potrebbe leggere i dati esportati prima che siano pubblicati. Mai committato.

### 2. Submit ogni 300 draw su Android — **TENUTO** (`0ed1c35`)

**Cosa.** Su Android `RBREW_SUBMIT_EVERY_DRAWS` aveva default 0: tutto il frame partiva verso la GPU in 3–4 submit. Ora il default è 300 su Android, mentre il desktop resta a 200.
**Perché.** Dopo l'esp. 1 il profilo mostrava il thread di render fermo per il 29% in `wait_serial` e la GPU al 50%. La GPU restava ferma mentre la CPU registrava, poi la CPU restava ferma ad aspettare la GPU.

| `RBREW_SUBMIT_EVERY_DRAWS` | FPS (run) | Media | P95 | Stale/s compositor |
|---|---|---|---|---|
| 0 (prima) | 33,07 / 34,62 / 34,54 | 34,1 | 34,2 | 0,1 |
| 100 | 40,21 / 40,62 | 40,4 | 29,7 | 5,8 |
| 200 | 41,80 / 41,09 | 41,4 | 29,2 | 5,4 |
| **300** | 41,33 / 42,85 / 41,56 | **41,9** | **29,2** | **4,6** |
| 500 | 39,63 / 38,54 | 39,1 | 30,9 | 0,9 |

1% low da 24,4 a 27,7 FPS. GPU dal 50% al 61%, CPU dal 63% all'80%.
**Costo onesto: frame stale del compositor.** Prima, ogni `GX2DrawDone` svuotava la GPU, quindi la copia nello swapchain OpenXR era sempre pronta. Ora la GPU lavora in parallelo e il ~4% dei refresh (4–5 su 120 al secondo) trova l'immagine nuova non ancora finita. Il compositor ripete l'immagine precedente, sempre riproiettata sulla posa della testa (ATW). Il risultato è un refresh in più (8,3 ms) di latenza su quel frame di gioco, non judder della rotazione della testa. Il rapporto stale/refresh non cambia a 72, 90 o 120 Hz e cresce col numero di submit. **Da verificare indossando il visore.** Se dà fastidio, `RBREW_SUBMIT_EVERY_DRAWS=500` scende a ~1 stale/s e tiene 39 FPS.

### 3. Refresh rate 72 / 90 / 120 Hz (con esp. 1+2) — **nessun cambio di default**

| Refresh | FPS gioco (run) | Media | P95 | Stale/s | xr-app |
|---|---|---|---|---|---|
| 120 Hz | 41,33 / 42,85 / 41,56 | 41,9 | 29,2 | 4,6 | 4,3 ms |
| 90 Hz | 42,45 / 42,66 | 42,6 | 29,2 | 5,1 | 5,8 ms |
| 72 Hz | 43,44 / 45,13 | 44,3 | 28,0 | 3,7 | 7,4 ms |

Tra 90 e 120 Hz la differenza è nel rumore. Lo stesso gioco a 120 Hz viene ripresentato più spesso, con movimenti della testa più fluidi. 72 Hz dà +6% al gioco, ma il display a 72 Hz sfarfalla di più e ripresenta ogni frame con meno fluidità. Il gioco non regge in modo stabile nessuna cadenza intera: 42 FPS non sono né 60 né 45. Lascio 120 Hz. Si cambia dal menu VR (`refresh`).

### 4. Inviare subito gli export stream-out alla GPU — **SCARTATO**

**Cosa.** Submit appena finisce una serie di export, per farli partire prima di `GX2DrawDone`.
**Perché.** Il profilo dopo l'esp. 2 mostrava l'8,2% del thread di render in `wait_serial` dentro `flush_streamouts`.
**Risultato.** 41,42 / 41,43 / 40,96 FPS (media 41,3, contro 41,9). Nessun guadagno: la submit in più costa quanto l'attesa risparmiata, perché ogni submit aspetta che il thread recorder svuoti il suo ring (8,7% del thread di render). Mai committato.

