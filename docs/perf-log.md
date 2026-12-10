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

### 5. Submit asincrono sul thread recorder — **TENUTO** (`8f6ba7c`)

**Cosa.** Reset, begin, end e `vkQueueSubmit2` dei command buffer diventano pacchetti del ring del thread recorder, invece di far aspettare al thread di render che il recorder svuoti il ring a ogni submit. Il mutex della coda conosce il suo proprietario: quando il thread di render lo tiene ed è fermo ad aspettare il recorder (presentazione XR, menu ImGui), il recorder fa il submit per lui, evitando il deadlock trovato alla prima prova. Prima di rilasciare un'immagine allo swapchain OpenXR il ring viene svuotato. Attivo di default su Android, `RBREW_ASYNC_SUBMIT=0/1`.
**Perché.** Il profilo dopo l'esp. 2 (simboli dalla libreria non strippata) mostrava l'8,7% del thread di render in `record::drain()` dentro `vkEndCommandBuffer`.

| Stessa build | FPS (run) | Media | P95 | 1% low | Stale/s |
|---|---|---|---|---|---|
| `RBREW_ASYNC_SUBMIT=0` | 41,89 / 41,79 | 41,8 | 29,3 | 28,0 | 5,0 |
| `RBREW_ASYNC_SUBMIT=1` | 42,96 / 43,12 / 43,72 | **43,3** | **28,6** | 28,7 | **1,9** |
| Sessione da 5 minuti (default) | 43,52 | 43,5 | 28,4 | 29,0 | 1,8 |

+3,4% di FPS e frame stale del compositor -60%. Test nativi sul Quest: `native_queue`, `native_timing`, `native_uploads`, `native_textures`, `native_queries`, `native_frame_overlap`, `efficiency_queue/shader/cache_io`, `native_write_tracker`, `native_vr_body` e `native_display_resolution` passano. `gambit_shader_tests` non compila per Android già prima di questo branch: `std::jthread` manca nella libc++ dell'NDK.

### Metodo accelerato da qui in poi

Da qui ogni configurazione fa 2 run da 40 s, dopo 20 s di warm-up, invece di 3 da 60 s. Le varianti attivabili da variabile d'ambiente si misurano in serie sulla stessa build, con un run di controllo nella stessa serie.

### Incidente di misura (corretto)

Il primo batch di varianti d'ambiente è stato falsato: il gioco salva in `settings.ini` l'override `RBREW_RENDER_RESOLUTION`. Dopo la prova a 540p, tutti i run successivi (no-upscale, no-AA, clock sustained) giravano a 540p e sembravano dare +5%. Quei numeri sono stati buttati. La tua impostazione è tornata a `720p` e `quest-bench.sh` ora salva e ripristina `settings.ini` e `vr.ini` dopo ogni run (`9837de1`). Tutti i numeri qui sotto vengono dal batch rifatto a 720p.

### Batch varianti (stessa build, 720p, 2 run da 40 s ciascuna)

Controllo: 44,81 / 43,56 a inizio batch e 43,67 / 44,00 a fine batch, media **44,0 FPS**, P95 28,2 ms, GPU 0,64, CPU 0,81. Inizio e fine coincidono: niente deriva termica (38–39 °C).

| # | Variante | FPS (run) | Media | Δ | P95 | GPU | Verdetto |
|---|---|---|---|---|---|---|---|
| 6 | Upscaling spaziale off (`RBREW_VR_UPSCALE=0`) | 44,21 / 45,03 | 44,6 | +1% | 27,8 | 0,64 | Nel rumore: l'upscaling costa ~0. **Resta acceso** |
| 7 | Smussatura bordi off (`RBREW_VR_ANTIALIAS=0`) | 43,93 / 44,36 | 44,1 | 0% | 27,7 | 0,64 | Costo ~0. **Resta acceso** |
| 8 | Clock sustained invece di boost | 43,49 / 44,13 | 43,8 | −0,5% | 28,1 | 0,65 | Nessuna differenza misurabile in 40 s. Boost resta (sessioni lunghe da verificare) |
| 9 | Fast-path rebind texture anche con stream-out in sospeso (se non si sovrappongono) | off: 43,29 / 44,42 | 43,9 vs 44,0 | <1% | — | — | **SCARTATO**: nel rumore, codice tolto |
| 10 | Risoluzione 540p (720×720) | 46,45 / 46,14 | 46,3 | +5% | 26,6 | 0,60 | Il gioco è limitato dalla CPU, abbassare dà poco. Lascio 720p |
| 10 | Risoluzione 1080p (1440×1440) | 37,61 / 39,01 | 38,3 | −13% | 31,4 | 0,72 | Più nitido ma costa 13%. Disponibile nel menu, non default |
| 11 | Anisotropico minimo 4x | 42,08 / 41,71 | 41,9 | −5% | 28,8 | 0,67 | **TENUTO come opzione spenta** (`0ea9ddc`) |
| 11 | Anisotropico minimo 16x | 43,72 / 42,18 | 43,0 | −2% | 28,7 | 0,66 | Costo 2–5% (4x e 16x si sovrappongono nel rumore) |
| 12 | Codice generato a `-O2` invece di `-O3` | 43,21 / 43,75 | 43,5 | −1% | 28,4 | 0,64 | **SCARTATO**: nessun guadagno, 1% low peggiore (25,6 vs 27) |

Note:
- **Anisotropico.** Nel menu VR: *Texture filtering (anisotropic)*, Game default / 2x / 4x / 8x / 16x. Si applica subito e vale solo per i campionatori lineari con mipmap. Il gioco chiede di solito 1x, quindi il pavimento della piazza e i muri visti di sbieco sono sfocati. Raccomando di provare 4x nel visore e di tenerlo se la nitidezza vale il ~5%.
- **Risoluzione per occhio.** C'è davvero margine GPU (0,64 a 545 MHz), ma più pixel non danno più FPS: il limite è la CPU (thread di render e di gioco). A 1080p la GPU sale a 0,72 e il gioco scende del 13%, perché anche il thread di render paga per target più grandi (copie, resolve).
- **MSAA 4x.** Non provato e non provabile in modo sicuro in questa sessione. Il gioco disegna su render target GX2 emulati che poi rilegge come texture (copie EFB, post-processing, profondità convertita in colore). Un MSAA vero richiede target multisample, resolve a ogni copia e shader che campionano MSAA. È un cambio architetturale del renderer, non un flag. Su Adreno il costo GPU sarebbe basso, ma il rischio di rompere inchiostro e post-processing è alto. La smussatura del compositor (esp. 7) è già attiva e gratis.
- **Multiview / stereo.** Non applicabile: il port mostra la stessa immagine ai due occhi (rendering mono). Il multiview serve solo se c'è uno stereo vero da rendere.
- **Foveated rendering fisso.** Non applicato: la GPU non è il collo di bottiglia (64%), quindi la foveazione non darebbe FPS. Servirebbe solo per alzare la risoluzione allo stesso costo, e l'esp. 10 mostra che il costo di 1080p è soprattutto CPU.

### 13. ThinLTO sul solo runtime (renderer, OS HLE) — **SCARTATO**

`-flto=thin` su `gambit_runtime` e al link, con il codice generato escluso (in passato faceva fallire `lld`). Build 322 s. Risultato 43,58 / 42,91 (media 43,2) contro il controllo 44,50 / 44,80 (media 44,7): −3%. Mai committato. **PGO non provato**: servirebbe una build strumentata del gioco sul visore, la raccolta del profilo e la ricompilazione dei ~450 MB di C++ generato. Il costo in tempo è alto e, visto che `-O2`, `-O3` e ThinLTO danno risultati entro il ±3%, il guadagno atteso è piccolo.

### 14. Stutter da compilazione shader: cache e warm-up — **misura, nessun cambio**

Primi 45 s dal lancio (titolo, poi piazza), dal CSV del gioco:

| Stato | Compilazioni | Attesa shader | Frame >50 ms | Frame >100 ms | Frame peggiore |
|---|---|---|---|---|---|
| Cache calda (la tua, `files/vulkan_cache`) | 0 | 0 ms | 8 | 2 | 207 ms |
| Cache vuota (cartella nuova, `RBREW_VK_CACHE_DIR`) | 537 | 33.030 ms | 14 | 9 | **29.266 ms** |
| Secondo avvio sulla stessa cache | 29 | 2.159 ms | 14 | 11 | 670 ms |
| Cache calda, warm-up off (`RBREW_SHADER_WARMUP=0`) | 0 | 682 ms | 7 | 3 | 866 ms |

- La cache persistente delle pipeline e il warm-up esistono già e funzionano: a cache calda zero compilazioni. Il warm-up toglie anche le attese residue (frame peggiore da 866 a 207 ms), quindi resta acceso.
- **Problema aperto:** il primo avvio a cache vuota blocca un frame per 29 s. Inoltre dopo un avvio a freddo chiuso con force-stop restano 29 compilazioni: `pipelines.bin` viene salvato solo dopo 10 s senza nuove pipeline (`autosave_loop`), quindi un'uscita durante una raffica di compilazioni perde il lavoro. Possibili rimedi, non fatti in questa sessione: salvare anche su `onPause` dell'Activity e spostare le compilazioni del primo avvio fuori dal frame (già asincrone per i draw ricorrenti, sincrone per quelli nuovi). Non c'era tempo di farlo e misurarlo bene.

### Codice: pulizia (`078b648`)

- I 2.042 warning `-Wparentheses-equality` vengono dal C++ generato: l'emitter scrive `if ((a == b))`. Sono innocui e sono stati silenziati sul solo target generato. La build ora ha **0 warning**, contro 2.048.
- I 4 warning residui (`-Wexceptions`, `-Wswitch`) erano nel decompilatore Cemu di terze parti, che resta com'è. Nel nostro codice non c'erano warning con i flag del progetto.
- Una passata con `-Wunused*` sul nostro codice ha trovato 4 simboli del renderer senza riferimenti, ora rimossi. Altri ~200 avvisi sono variabili usate solo nei log (compilati via nell'APK) o implementazioni HLE di API Wii U che Splatoon non importa: lasciati, toglierli non cambia niente e rompe le build diagnostiche.
- `rbrew_call_indirect_mem` (1,4–2,4% del thread di gioco) è già una lookup diretta in tabella. Il costo è il salto indiretto in sé: qui non c'è niente da guadagnare.

### Scoperta sul benchmark: titolo invece della piazza giocabile

Gli screenshot hanno mostrato che lo script con A restava sulla **schermata del titolo** ("Press ZL + ZR"). Il titolo mostra la piazza in 3D con un volo di camera (~3.300 draw, stessi stream-out), ma non è il gioco in prima persona. Tutti gli esperimenti 1–14 sono stati misurati lì: il confronto tra le varianti resta valido, perché la scena è la stessa per tutte. Lo script ora preme ZL+ZR e riconosce la piazza giocabile da più di 4.500 draw per frame. Qui sotto il confronto finale rifatto nella piazza vera: personaggio fermo allo spawn, visuale in prima persona che segue il visore sulla scrivania, **~6.200 draw per frame**.

## Risultato finale — piazza giocabile, prima persona, 720p, 120 Hz

Baseline = APK ricompilato dal commit di partenza `7e29056`. Finale = questo branch. Stessa scena, 3 run da 40 s ciascuna.

| | FPS (run) | Media FPS | P95 | 1% low | Hitch >50 ms / 40 s | Stale/s | GPU | CPU |
|---|---|---|---|---|---|---|---|---|
| Baseline `7e29056` | 21,41 / 21,64 / 21,52 | 21,5 | 52,3 ms | 15,7 | ~97 | 1,3 | 0,50 | 0,60 |
| **Finale** | 28,75 / 29,49 / 28,43 | **28,9 (+34%)** | **41,1 ms** | **20,0** | **~3,7 (−96%)** | 0,7 | 0,64 | 0,77 |
| Finale + anisotropico 4x | 27,91 / 28,05 | 28,0 (−3%) | 43,0 ms | 16,9 | ~12 | 0,6 | 0,65 | 0,78 |

Sul titolo-piazza (esp. 1–14): baseline 33,1 FPS, finale 44,0 FPS (+33%).

Screenshot (dump del frame del gioco, 960×960, titolo-piazza, stessa inquadratura): `docs/screenshots/plaza-aniso-off.png`, `docs/screenshots/plaza-aniso-16x.png` e il confronto `docs/screenshots/plaza-aniso-compare.png` (sopra: gioco, sotto: 16x). Il 3,2% dei pixel cambia oltre una soglia del 3%: soprattutto i pannelli e il pavimento in lontananza, che diventano più nitidi.

## Riassunto

**Miglioramenti in ordine di impatto**
1. Submit ogni 300 draw su Android (esp. 2): +23%. La GPU lavora mentre la CPU registra.
2. Submit asincrono sul thread recorder (esp. 5): +3,4% e frame stale del compositor −60%.
3. Pubblicazione degli stream-out legata alla sola submission degli export (esp. 1): +3%. È ciò che permette alle altre due di funzionare.
4. Opzione anisotropico nel menu VR, spenta di default: nitidezza in cambio del 3–5%.
5. Build senza warning e un po' di codice morto in meno. Nessun effetto sulle prestazioni, per costruzione.

**Cosa non ha funzionato:** frame overlap con stream-out, submit anticipato degli export, fast-path texture con stream-out, `-O2`, ThinLTO del runtime. Erano tutti nel rumore o peggiori.

**Cosa non vale la pena toccare (ora):**
- Risoluzione, upscaling, smussatura e foveazione: la GPU non è il limite, quindi abbassarli rende poco e l'upscaling e la smussatura sono già gratis.
- Refresh 90 contro 120 Hz: nessuna differenza misurabile.
- Dispatch indiretto: già ottimale.
- MSAA: troppo invasivo per il guadagno visivo, vedi sopra.
- Multiview: c'è un solo punto di vista.

Il collo di bottiglia ora è la CPU: il thread di render (traduzione dei draw in `issue_draw_program` e `build_stage`) e il thread di gioco. Il prossimo grande passo sarebbe ridurre il lavoro per draw del renderer, non la GPU.

**Da verificare indossando il visore:** la sensazione dei frame stale (ora 0,7/s nella piazza vera), l'anisotropico 4x e la sessione lunga per la temperatura.

---

# Sessione notturna 6–7 dicembre 2026 (branch `main`)

## Metodo

- **Impostazioni del giocatore**, non quelle del vecchio registro: `settings.ini` del visore con preset **1080p** (render target 1440×1440), anisotropico **4x**, Shader Quality 0, 120 Hz, upscaling e smussatura accesi. `quest-bench.sh` le salva e le ripristina dopo ogni run.
- **Luminosità del display al minimo** (`screen_brightness=1`), visore sempre acceso (`svc power stayon true`, timeout schermo massimo, `prox_close`).
- **Notizie saltate all'avvio.** Patch nel manifest della rev16 (`0x027F6838 = li r3, 0` / `blr`), porting della mod Cemu "News Skip" per la v288 (GameBanana 478604): la funzione "ci sono notizie da mostrare?" risponde sempre no. Lo script di benchmark ora preme solo ZL+ZR al titolo.
- **Rotazione della testa ripetibile.** `RBREW_VR_TEST_TURN=<gradi/s>` fa ruotare la vista senza controller, come una testa che gira veloce. Usato a 180°/s.
- **Picchi.** `PROFILE=1 scripts/quest-bench.sh` registra anche `simpleperf` con orologio monotono. `scripts/quest-spike-report.py` assegna ogni campione al frame del CSV in cui cade e confronta i frame lenti (>45 ms) con quelli normali, per thread e per funzione (`--average` per il costo medio).
- **Controllo visivo.** `scripts/quest-shots.sh` salva il frame del gioco (e con `GAMEPAD=1` quello del GamePad) a frame fissi. Ogni modifica al renderer è stata controllata su più avvii.
- Run alternati prima/dopo sulla stessa build, quando possibile tramite variabile d'ambiente. Il rumore tra run della stessa build arriva al ±5–10%, quindi le modifiche piccole sono state verificate anche sul tempo CPU per frame del thread o della funzione nel profilo.
- **Attenzione alle variabili lette in inizializzazioni statiche.** `rbrew_env` viene applicato dopo il caricamento della libreria: una variabile letta da un inizializzatore statico di namespace non vede il valore passato all'avvio. Un primo A/B sullo sweep confrontava per questo due configurazioni identiche, ed è stato rifatto.

## Dove andava il tempo (piazza ferma, 1080p, prima delle modifiche)

- 23 FPS, ~6.500 draw per frame. Il tempo per frame segue quasi linearmente il numero di draw (~6,6 µs per draw). Girando la testa verso il centro della piazza si scende verso i 20 FPS.
- Profilo off-CPU: il thread di render passava ~25% del frame fermo in `flush_streamouts → wait_serial`, ad aspettare la GPU a ogni `GX2DrawDone`. Il thread di gioco restava fermo ~47% ad aspettare lui. GPU occupata solo al ~55% (`ovrgpuprofiler`), CPU e GPU in serie.
- L'app può usare solo **3 core (3–5)**.
- Ogni ~4 s uno sweep delle display list libera ~25.000 liste e ~160 MB. Le liste residenti stavano tra 700 e 870 MB: ~40 MB/s di comandi creati e distrutti. I frame lenti si raggruppano al ritmo degli sweep.

## Esperimenti

| # | Modifica | Misura | Verdetto |
|---|---|---|---|
| 1 | Stream-out pubblicati un frame dopo a `GX2DrawDone` (sono luce ambientale per oggetto letta da una texture 3D, che il gioco tiene in doppio buffer e legge un frame dopo) | 22,6 → 24,9 FPS (3+3 run) | **TENUTO** (`9cb6184`) |
| 1b | Scorciatoie del bind texture legate alla sovrapposizione reale con gli export | Fascia sfocata in 2 avvii su 5 | **SCARTATO** |
| 2 | Nessuna attesa GPU a `GX2DrawDone`: il fetch dei vertici guarda solo gli slot che legge; un flusso scritto da un export in sospeso viene letto dal buffer GPU dell'export; export messi da parte pubblicati quando la GPU li ha finiti; "un frame in volo" contato per presentazioni (il gioco chiama `DrawDone` prima e dopo la presentazione TV) | Attese GPU del render thread da ~10 ms a 0 per frame; 22,3 → 25,6 FPS | **TENUTO** (`3be1ac9`) |
| 3 | Worker delle display list a priorità bassa (ereditava −8 dal thread che lo crea) | 25,5 contro 26,1 FPS, nel rumore o peggio | **SCARTATO** |
| 4 | Il builder delle display list tiene la capacità fino a 32.768 comandi (sopra 4.096 la buttava, e le liste della piazza sono più lunghe) | Thread di gioco 28,8 → 27,4 ms/frame; riallocazioni 1,29 → 0 ms | **TENUTO** (`28f4ab9`) |
| 5 | Intervallo di indirizzi degli export in sospeso per scartare subito i controlli di sovrapposizione (costo introdotto dal punto 1) | `streamout_pending_overlaps` 1,05 → 0,29 ms/frame | **TENUTO** (`d06803c`) |
| 6 | Sweep senza attività (solo misura) | La memoria delle liste sale a ~2 GB, 18–22 FPS | Lo sweep è indispensabile |
| 7 | Sweep a passi più piccoli (128 liste/ms, 2 MB di scansione per pausa) | 24,4 contro 26,5 FPS: gli sweep finiscono più tardi e resta più memoria | **SCARTATO** |
| 8 | Liste lunghe (>512 comandi, rifatte a ogni frame) solo in forma baked, senza i `Command` (circa 1/5 della memoria, liberate senza visitare i comandi) | 26,0 → 28,5 FPS; frame >50 ms 108 → 47 per 40 s; P95 56 → 48 ms | **TENUTO** (`97af6c6`), test di regressione in `test_write_tracker` |
| 9 | Sovrapposizione dei frame di nuovo spenta quando il gioco usa stream-out (il punto 1 l'aveva riattivata) | Correttezza: con il punto 2 la vista TV mostrava, in ~1 avvio su 6, la mappa del GamePad sfocata sopra la piazza (6 su 36 avvii; 0 su 21 con la vecchia attesa o senza sovrapposizione; 0 su 13 sulla build di partenza). Stessi FPS (27,6), P95 49 → 43 ms, frame >50 ms 43 → 11 | **TENUTO** (`57b16f5`) |
| 10 | Riordino dei campi di `Command` per toccare una sola linea di cache in distruzione | Calcolato, non implementato: con 160 byte per elemento gli inizi cadono a offset 0 e 32, media identica (1,5 linee) | **SCARTATO** |

Altre osservazioni:
- Risoluzione 960×960 contro 1440×1440 sulla stessa build: 27,3 contro 25,4 FPS (+7%). La GPU non è il limite principale.
- `Gambit_fn_02829C54` (il più costoso del thread di gioco) è logica generica del gioco, un ciclo sugli oggetti con chiamate virtuali: niente da sostituire con un hook.
- La telemetria di sistema Meta (`OVR::RuntimeTel`) legge file nei frame lenti (+3 ms): fuori dal nostro controllo.
- Il server online configurato (`92.4.210.35:60000`) ha smesso di rispondere alle ~03:40. Il gioco si fermava alla schermata di login anche con `RBREW_OFFLINE=1`: corretto (`needs_startup_login`). Il confronto finale è fatto offline per entrambe le build.

## Risultato finale della notte

APK di partenza (`d40d5ee` + salta-notizie + test di rotazione) contro `main` attuale. Stesse impostazioni del giocatore, offline (`RBREW_OFFLINE=1`) per entrambe perché il server online non rispondeva. 3 run alternati da 40 s per caso.

| Scena | FPS (run) prima | FPS (run) dopo | Media | P95 | P99 | 1% low | Frame >50 ms / 40 s |
|---|---|---|---|---|---|---|---|
| Piazza ferma | 22,23 / 22,67 / 25,23 | 27,68 / 28,08 / 27,32 | 23,4 → **27,7 (+18%)** | 50,6 → 42,9 ms | 57,5 → 48,8 ms | 13,3 → 18,7 | 60 → **9** |
| Rotazione 180°/s | 31,60 / 32,11 / 32,67 | 40,69 / 40,91 / 42,27 | 32,1 → **41,3 (+29%)** | 45,5 → 36,8 ms | 52,0 → 41,7 ms | 18,1 → 21,9 | 23 → **2** |

GPU dal ~0,67 al ~0,78 di utilizzo: CPU e GPU ora lavorano in parallelo. La grafica non è stata toccata: stesse impostazioni, e controllo visivo su 8 avvii della build finale.

**Ancora aperto:** il caso "rompi qualcosa / uccidi / muori" non è stato misurato in una partita, perché la piazza non ha nemici. Il menu del GamePad in piazza ha i pulsanti Octo Valley (tocco ≈ 512, 54) e Battle Dojo (≈ 534, 331), raggiungibili con `RBREW_INPUT_SCRIPT`: è la strada per un benchmark ripetibile con nemici e palloncini. Lo sweep delle display list resta la fonte principale dei frame lenti residui, con scansione e liberazione ogni ~4 s.

**Bug preesistente trovato (non risolto):** in Octo Valley, offline, toccare un'icona di Super Jump sulla mappa del GamePad blocca il gioco. Il thread di gioco gira al 100% per sempre in `Gambit_fn_02791888`, un ciclo su una lista collegata del gioco che si è chiusa su sé stessa, mentre tutti gli altri thread sono fermi. Riprodotto in modo identico sulla build di partenza e su quella finale (ultimo frame salvato 2160, tocco al frame 2200). Senza il tocco, l'hub di Octo Valley gira regolarmente. Script: piazza, tocco "Octo Valley" in (512, 54) al frame 1100, tocco dell'icona in (404, 210) al frame 2200.

**Sessione lunga, build finale** (10 minuti in piazza, offline): 27,9 FPS medi, tra 27,4 e 28,2 FPS al minuto, P95 42,2 ms. Temperatura ferma a 40 °C. Display list residenti tra 629 e 855 MB, senza crescita. Frame oltre 50 ms: 38 nel primo minuto, poi 7–18 al minuto.

**Dove va il tempo adesso** (profilo della build finale, piazza ferma): render thread 29 ms di CPU per frame (`issue_draw_program` 4,6, `build_stage` 2,8, `use_recording` 1,9, `gx2_render_upload_texture` 1,8, `replay_baked` 1,7, `call_display_list` 1,7), thread di gioco 24 ms, recorder 12 ms. Il limite ora è il render thread. Nei frame lenti rimasti pesano lo sweep delle display list (+10 ms sul suo thread) e la telemetria di sistema Meta (+5,6 ms). Prossimi passi possibili: lavoro per draw del render thread; scansione dello sweep solo sulle pagine scritte dall'ultimo sweep; `count_list_queries` (1,2 ms/frame sul thread di gioco, con mutex e hash per ogni chiamata di lista).

**Submit ogni N draw, ritarato dopo le modifiche** (offline, 2 run per valore): 200 → 28,65 / 29,40 FPS, 300 → 28,19 / 28,42, 500 → 28,35 / 27,82. 200 è ~2,5% sopra 300, dentro il rumore, con più frame stale del compositor (0,4–0,8/s contro 0,0–0,1). **Nessun cambio**: resta 300.

---

# Bordi neri girando la testa (7 dicembre 2026, pomeriggio)

## Misura

Il compositor del Quest mostra l'ultima immagine del gioco ruotata verso la testa del momento. Se la testa è girata rispetto a quella con cui il gioco ha renderizzato, una parte della vista resta fuori dall'immagine: nero.

- **`RBREW_VR_TEST_TURN` ora gira la testa, non solo la vista del gioco.** Al gioco arriva la testa ruotata, e il layer viene presentato dove lo vedrebbe una testa che gira davvero (sul tavolo la testa vera è ferma). Così il benchmark riproduce anche la riproiezione e i bordi. `RBREW_VR_TEST_SWING=<gradi>` fa un'oscillazione a destra e sinistra alla stessa velocità di picco, con accelerazioni e frenate come una testa vera. Il carico per il gioco è lo stesso del vecchio test (la vista ruota alla stessa velocità).
- **Riga `vr turn` nel log SplatPCPerf** (ogni 2 s), riassunta da `quest-bench-summary.py`: età dell'immagine al primo refresh che la mostra, angolo tra il layer e la testa che lo vede (offset) e **gradi della vista degli occhi lasciati neri** (`hooks/vr_latency.h`, `uncovered_degrees`, dai FOV reali degli occhi letti con `xrLocateViews`).
- **FOV degli occhi del Quest 3S:** esterno 49°, interno 45°, su 48°, giù 50°. Il layer a 95° copre 47,5° per lato: **anche a testa ferma restano neri 2,5° in basso e 1,5° sul lato esterno**, in ogni frame.

## Esperimenti

| # | Modifica | Misura (3 run alternati per caso, 1080p, offline) | Verdetto |
|---|---|---|---|
| 1 | **Predizione della testa.** Il gioco riceve la testa ruotata in avanti (velocità angolare del visore) di quanto dura davvero il percorso posa → display, misurato a ogni refresh (media mobile, i blocchi la spostano poco). Opzione `predict` (`RBREW_VR_PREDICT`), 1 = tutto il ritardo misurato | Rotazione 180°/s: offset medio 6,76 → **1,62°**, gradi neri medi 9,30 → **3,56°**. Oscillazione ±45°: offset 5,24 → **1,26°**, neri 7,27 → **3,22°**. FPS uguali (46,9 / 46,1 e 35,5 / 36,2, nel rumore). I massimi (15–23°) restano legati ai blocchi da 100–190 ms, in cui l'immagine resta ferma comunque | **TENUTO** |
| 2 | **Bordo che ripete l'immagine (overscan).** Lo swapchain del layer è più grande dell'immagine del gioco e il layer copre 6° in più per lato; i pixel fuori dall'immagine ripetono il suo bordo (clamp nello shader di upscale, che a 1:1 copia i pixel senza filtro). Nessun draw in più per il gioco. Opzione `overscan` (`RBREW_VR_OVERSCAN`, gradi, 6 di default), nel menu VR come "Edge fill" | Rotazione 180°/s (con predizione): gradi neri medi 3,59 → **0,05°**, frame del display con nero 100% → **4%**. Testa ferma: 2,50° → **0**. FPS 31,56 → 31,38 da fermo (±0,35 tra run) e 46,65 → 46,22 girando, GPU 0,80 / 0,86 in entrambi. Screenshot del compositor da fermo: stessa inquadratura e nitidezza | **TENUTO** |
| 3 | Drain del recorder prima di prendere il lock della coda in `present()`: l'ipotesi era che il thread XR (`xrBeginFrame`/`xrEndFrame`) aspettasse quel lock e perdesse refresh | Attesa del lock nel loop XR già 0,01 ms in media (max 0,3–2,6 ms) senza la modifica; frame stale 24,2 → 18,3/s, FPS 46,65 → 45,93, nel rumore. Il loop XR gira a ~103 Hz invece di 120 durante la rotazione per un altro motivo | **SCARTATO** |

La predizione e il bordo insieme: girando a 180°/s la parte nera passa da 9,30° medi in ogni frame (rotazione, senza nessuna delle due) a 0,05° medi, presente in 1 frame su 25. I picchi rimasti coincidono con i blocchi del gioco (100–190 ms con la stessa immagine), che nessuna delle due modifiche può coprire.

## Render thread, stesso pomeriggio

Profilo della build con predizione e bordo (piazza ferma, 1080p): render thread 25,8 ms di CPU per frame, thread di gioco 22,2, recorder 10,6. Le righe più costose dentro `issue_draw_program` e `build_stage` erano lookup in tabelle hash: mesh (`CachedVertexBuffer`, 1,05 ms/frame), uniform (`UniformKey`, 0,5 ms) e pipeline (chiave di 957 byte costruita, confrontata e copiata a ogni mancato colpo della cache da 64 voci, 0,3–0,8 ms). La piazza usa migliaia di mesh e centinaia di pipeline per frame: le cache davanti alle tabelle (32, 64 e 256 voci) mancavano quasi sempre.

Metodo: A/B con `PROFILE=1`, 3 run alternati per lato, confrontando il tempo CPU del render thread per frame (più stabile degli FPS per modifiche piccole). **Non ricompilare mentre un profilo è in corso:** `report-sample` simbolizza con la libreria su disco (un primo A/B è stato rifatto per questo).

| # | Modifica | Misura | Verdetto |
|---|---|---|---|
| 4 | Cache direct-mapped più grandi davanti alle tabelle: mesh 32 → 8192 voci, pipeline 64 → 1024, uniform 256 → 2048, con hash moltiplicativo. Dimensioni da `RBREW_VBO_MRU`, `RBREW_PIPELINE_MRU`, `RBREW_UBO_MRU` | Render thread 26,74 / 26,39 / 26,33 → **25,21 / 25,67 / 25,66 ms** per frame (media −0,98 ms, −3,7%); FPS 30,28 → **31,07** (+2,6%). `issue_draw_program` 4,23 → 3,77 ms, `build_stage` 2,73 → 2,47. Da sola la cache delle mesh non si distingueva dal rumore (25,80 → 25,65) | **TENUTO** |
| 5 | **Blocchi uniform non tracciati verificati una volta per batch anche con stream-out in sospeso.** Prima, con un export in sospeso (quasi sempre in piazza dopo la notte del 6–7), i byte del blocco venivano confrontati con la copia a ogni bind: la pubblicazione degli export scrive memoria guest senza passare dal write watch. Ora l'identificativo di verifica cambia a ogni nuovo batch e a ogni pubblicazione (`uniform_verify_id`), quindi resta esatto. `RBREW_UBO_PUBLISH_EPOCH=0` torna al confronto continuo | `__memcmp` sul render thread 1,28 / 1,18 / 1,33 → **0,66 / 0,66 / 0,67 ms** per frame; render thread 25,24 → 25,01 ms medi, FPS 31,39 → 31,50 (nel rumore). Controllo visivo su 5 avvii (10 frame): nessuna differenza, illuminazione dei personaggi regolare | **TENUTO** |
| 6 | **Liste chiamate per id dal render thread: replay dalla voce della cache, senza copiare i `shared_ptr`** (due refcount atomici per chiamata, su blocchi condivisi col thread di gioco), cache 64 → 1024 voci (`RBREW_DL_MRU`). La voce che una lista esterna sta riproducendo non viene sostituita dalle liste che chiama | `call_display_list` + `use_recording`: 3,22 ms per frame (build precedente, 3 run) → 2,86 (nuovo percorso, 64 voci) → **2,69** (1024 voci). Render thread 25,01 → 24,91 / 24,62 ms, nel rumore. La maggior parte delle liste è nuova a ogni frame, quindi la cache più grande aiuta poco: il costo restante è la prima chiamata di ogni lista | **TENUTO** (piccolo) |
| 7 | **Scansione dello sweep con NEON** (16 parole per passo, una linea di cache). Su ARM `mark_tags` era scalare: solo x86 aveva il percorso SSE. `RBREW_SWEEP_SCALAR=1` torna al ciclo scalare | Thread dello sweep 1,58 / 1,70 / 1,59 → **0,43 / 0,48 / 0,45 ms** di CPU per frame (−72%); FPS 31,31 → **32,00** (tutte e 3 le run sopra le 3 scalari), P95 38,2 → 36,2 ms. Memoria delle liste stabile (546–815 MB contro 574–861): lo sweep libera come prima | **TENUTO** |

Durante un'oscillazione della testa (±60° a 90°/s di picco) con predizione e bordo: **0,00° di nero anche al massimo**, offset medio 0,5°. I frame lenti rimasti venivano dallo sweep delle display list (+21 ms di CPU sul suo thread nei frame lenti), dalla telemetria Meta (`OVR::RuntimeTel`, letture di file) e da picchi della logica del gioco (`Gambit_fn_02829C54`).

Profilo off-CPU della piazza (`simpleperf --trace-offcpu`): il thread di gioco passa ~22% del tempo in `GX2DrawDone` (`gx2_native_gpu_finish`) ad aspettare che il render thread svuoti la coda; il render thread è pronto ma senza CPU per buona parte del suo tempo fermo (3 core per gioco, render, recorder, XR, audio, sweep). Togliere CPU sprecata agli altri thread aiuta il render thread.
| 8 | Recorder: attesa del lock della coda con breve spin e poi sleep da 50 µs invece di `sched_yield` in ciclo | `sched_yield` 1,36 → 1,35 ms per frame, render thread 25,25 → 25,46 ms, FPS 31,78 → 31,33: nessun effetto. Il `sched_yield` del profilo viene dal backoff interno di `std::atomic::wait` di libc++ (attese del render thread, `record::drain`, `GX2SwapScanBuffers`, `GX2DrawDone`), non da quel ciclo | **SCARTATO** |
| 9 | Thread `xr-frame` a priorità più alta (nice −15 invece di −8, verificato con `ps`) per i refresh persi durante la rotazione | Frame stale 21,8/s, come prima: non manca CPU al loop XR. Più probabilmente l'immagine nuova non ha finito sulla GPU al momento del refresh (la copia nello swapchain viene dopo tutto il frame del gioco in coda); il compositor riproietta comunque l'immagine precedente con la testa aggiornata | **SCARTATO** |

Taratura (2 run per caso, stessa build):

| Prova | Misura | Scelta |
|---|---|---|
| Quota di predizione 0,8 / 1,0 / 1,2 (oscillazione ±45° a 180°/s, senza bordo) | Offset medio 1,37 / **1,12** / 1,45° | 1,0 |
| Bordo 6 / 8 / 10° a 240°/s | Refresh con nero 10,9% / 2,6% / **0,35%** (0,14 / 0,05 / 0,01° medi); FPS 47,90 / 47,41 / 46,99, GPU 0,85 / 0,84 / 0,87 (nel rumore) | 10° |
| Bordo 6 contro 10°, piazza ferma (3 run) | 32,59 contro 32,83 FPS, GPU 0,81 in entrambi | nessun costo |
| 10 | Recorder: attesa di nuovo lavoro con un futex diretto invece di `std::atomic::wait` (che prima fa poll e `sched_yield` per decine di µs ogni volta che il thread resta senza lavoro) | CPU del recorder 10,84 / 10,77 / 9,85 → 9,27 / 9,12 / 9,09 ms per frame (`sched_yield` 1,3 → 0 ms), ma il thread di gioco sale di ~1 ms (22,2 → 23,5) e gli FPS restano uguali (31,2 / 31,3 / 33,5 contro 31,2 / 31,8 / 31,6) | **SCARTATO** |
| 11 | **Controllo degli export in sospeso solo sui binding che il programma legge.** A ogni draw, con export in sospeso, `flush_streamouts_for_draw` confrontava tutti i 32 banchi uniform e tutte le texture legate; ora solo i banchi e le texture dei due stadi (`live_banks`, `live_textures`; il geometry shader generato per i rettangoli non legge risorse). `RBREW_XFB_ALL_BINDINGS=1` torna al controllo completo | `issue_draw_program` 3,74 / 3,77 / 3,77 → **3,06 / 3,35 / 3,24 ms** per frame; render thread 25,29 → **24,50 ms** (−3,1%); FPS 31,71 → **32,23**. Controllo visivo su 5 avvii (10 frame): uguali, illuminazione dei personaggi come prima | **TENUTO** |

**Sessione lunga, build finale del pomeriggio** (`a2ca37f`, 10 minuti in piazza con la testa che oscilla ±60° a 150°/s di picco, offline): 39,4 FPS medi, tra 39,0 e 39,7 a ogni minuto dopo il primo (41,4); 8 frame oltre 50 ms in 10 minuti, massimo 58 ms. **Nero: 0,00° per tutta la sessione, anche al massimo**; offset medio 0,83°. Temperatura ferma a 40 °C, stato termico 0.

**Controllo visivo fuori dalla piazza:** hub di Octo Valley (tocco sul pulsante del GamePad in (512, 54) al frame 1100, frame 1800 / 2100 / 2400), stessa build con tutte le modifiche al renderer del pomeriggio disattivate dalle variabili (`RBREW_VBO_MRU=32;RBREW_PIPELINE_MRU=64;RBREW_UBO_MRU=256;RBREW_UBO_PUBLISH_EPOCH=0;RBREW_DL_MRU=64;RBREW_XFB_ALL_BINDINGS=1;RBREW_SWEEP_SCALAR=1`) e attive: stesse immagini (cambia solo il colore dell'inchiostro, casuale a ogni avvio).
| 12 | Render thread a priorità più alta del thread di gioco (nice −12 contro −8, verificato con `ps`): il profilo off-CPU lo mostrava pronto ma senza core per ~15% del tempo | 33,23 / 33,09 / 35,41 contro 33,42 / 33,73 / 32,67 FPS: la differenza media (+0,6) viene da una sola run | **SCARTATO** |
| 13 | **La telecamera legge la testa più recente** (`view()` rilegge la posa che il thread XR aggiorna a ogni refresh, invece di quella letta con l'input a inizio frame). `RBREW_VR_LATE_HEAD=0` torna alla lettura con l'input | Oscillazione ±45° a 180°/s, senza bordo, 3+3 run: età dell'immagine **33,60 → 30,13 ms**; offset 1,12 → 1,09° (la predizione lo compensava già); FPS 36,5 → 37,8 (rumore). Serve soprattutto per la posizione della testa, che non è predetta né corretta dal compositor | **TENUTO** |

## Risultato del pomeriggio

APK di stamattina (`3b6d062`) contro `main` finale (`4b20760`), installati a turno sullo stesso visore, impostazioni del giocatore, offline.

| Scena | FPS prima (run) | FPS dopo (run) | Media | P95 | Nero girando |
|---|---|---|---|---|---|
| Piazza ferma | 30,73 / 31,21 / 30,90 | 33,82 / 31,90 / 33,37 | 30,95 → **33,03 (+6,7%)** | 38,2 → 36,2 ms | 2,5° fissi → **0** |
| Rotazione 180°/s | 45,61 / 44,98 | 47,48 / 47,42 | 45,30 → **47,45 (+4,7%)** | 32,7 → 31,5 ms | 9,3° medi in ogni refresh → **0,00°** medi (0,05% dei refresh, max 1,2°) |

La build di stamattina non ha la misura del nero: il 9,3° viene dalla build nuova con `RBREW_VR_PREDICT=0;RBREW_VR_OVERSCAN=0`, che presenta il layer come prima.

**Aperto:** durante la rotazione i refresh stale del compositor sono 28/s con la build finale contro 11/s con quella di stamattina. La causa non è dimostrata: con la nuova rotazione sintetica erano già 18–24/s anche senza bordo (esperimento 3), le misure variano molto tra run (±18/s), e la GPU sale da 0,84 a 0,87 (swapchain più grande col bordo). In quei refresh il compositor riproietta l'immagine precedente con la testa aggiornata, quindi la rotazione dovrebbe restare fluida: da verificare indossando il visore. Controllo diretto sulla stessa build, rotazione 180°/s, 3+3 run: senza bordo 25,5 / 23,2 / 27,2 stale/s, con bordo da 10° 21,9 / 24,0 / 0,7. **Il bordo non li causa**; le run sono bimodali (≈0 oppure ≈24/s), come se dipendesse dalla fase tra i ~47 FPS del gioco e i 120 Hz del display. FPS 47,78 contro 47,99. Il resto del render thread è dominato da cache miss su migliaia di mesh e uniform per frame: servono cambi più grandi (stato dei draw risolto per lista).
| 14 | Drain del recorder prima del lock in `present()`, rimisurato sugli stale (4+4 run, rotazione 180°/s) | Stale 32,4 / 31,0 / 27,8 / 28,5 → 25,3 / 27,0 / 30,3 / 25,2 per secondo (intervalli sovrapposti); FPS 47,53 contro 47,44, età dell'immagine 27,25 contro 27,20 ms | **SCARTATO** |

**Build finale (`4b20760`), 5 minuti di oscillazione** (±60° a 150°/s di picco): 39,38 FPS, P95 31,4 ms, 5 frame oltre 50 ms (max 69 ms); età dell'immagine 28,7 ms (31,6 nella sessione lunga prima della lettura tardiva della testa); **nero 0,00° anche al massimo**; stale 0,1/s. Gli stale alti si vedono solo nella rotazione continua a 180°/s, dove il gioco gira a ~47 FPS.
| 15 | Cache davanti ai programmi 128 → 2048 voci (`s_prog_mru`) | `resolve_active_program` 1,21 → 1,12 ms per frame; render thread 24,33 contro 24,66 ms e FPS 32,7 contro 32,1, nel rumore | **SCARTATO** |
| 16 | Cache delle mesh 2048 / 8192 / 32768 voci (2 run, poi altre 2 per 8192 e 32768) | Render thread 24,69 / 24,62 / 24,41 ms; `issue_draw_program` 3,41 / 3,28 / **3,10 ms**; FPS 32,16 / 32,14 / 32,40. Piccolo ma coerente sulla funzione; 512 KB di memoria | **32768** di default |
| 17 | Cache degli uniform 2048 contro 8192 voci (2+2 run profilati) | `build_stage` 2,54 contro 2,54 ms; render thread 24,71 contro 24,57 ms, nel rumore | resta **2048** |
| 18 | Cache delle pipeline 1024 contro 4096 voci (4+4 run profilati) | `issue_draw_program` 3,15 / 3,27 / 3,13 / 3,12 → **2,95 / 3,01 / 3,03 / 3,01 ms**; render thread 24,56 → 24,30 ms; FPS 32,22 → 32,47. ~4 MB di memoria | **4096** di default |

## Riutilizzo dello stato dei draw, passo 0: quanti draw si ripetono (7 dicembre, sera)

Contatore dietro `RBREW_DRAW_REUSE_STATS=1` (`gx2_draw_repeats.h`, riga `draw repeats` nel log SplatPCPerf ogni 2 s). Per ogni draw che arriva a Vulkan si calcolano due hash. Il primo descrive lo **stato senza dati**: programma, pipeline, target, mesh (indirizzo, dimensione e stride degli stream letti), indici (indirizzo e numero), texture e sampler. Il secondo aggiunge il **contenuto**: le copie caricate di vertici e indici, e lo considera cambiato se c'è stato un caricamento di vertici o texture dal draw precedente. Un draw "si ripete" se il frame prima aveva un draw con lo stesso hash. Offline, impostazioni del giocatore, 2 run per scena.

| Scena | Draw a Vulkan per frame | Stesso stato | Stesso stato e contenuto | FPS |
|---|---|---|---|---|
| Piazza ferma | 1760 | **99,2%** | **90,2%** | 34,1 |
| Rotazione 180°/s | 960 | **91,0%** | **75,1%** | 47,4 |
| Octo Valley (hub) | 580 | **96,8%** | **83,2%** | 50,9 |
| Piazza, visore girato verso un muro (run 1 dopo il riavvio) | 478 | 98,0% | 66,9% | 58,6 |

**Decisione: si procede** (soglia del piano: 70%). Il contatore non costa nulla di misurabile (34,1 FPS contro ~33 della build di partenza).

**Correzione al piano:** i ~6.400 "draw per frame" della piazza sono le chiamate GX2 del gioco (colonna `Draws` del CSV). Comprendono i draw saltati prima del renderer (rendering condizionale) e probabilmente quelli dentro le display list contati due volte. Quelli che arrivano a `issue_draw_program` sono **~1.770**, e coincidono con il contatore dei draw GPU (`first at draw … of 1771` nel log). Il costo di traduzione per draw reale è quindi ~4 volte più alto di quanto stimato (≈5 µs per `issue_draw_program` + `build_stage` + `resolve_active_program`), e il tetto in ms resta quello del piano (~6–7 ms).

Octo Valley con `quest-bench.sh`: `TOUCH="1100:512:54" SCENE=3 MIN_DRAWS=1000`. Il visore resta sveglio con `scripts/quest-awake.sh`, da lanciare una volta sola: le impostazioni restano finché il visore non si riavvia.

## Riutilizzo, passo 1: prefetch del draw successivo (branch `draw-reuse`)

Il profilo nuovo della piazza ferma (`reuse1-prof`, render thread 23,4 ms) mostra che le righe calde della traduzione non sono calcoli ripetuti ma **accessi a memoria fuori cache**: cache delle mesh (`vbo_mru` e nodo, 0,7 ms), pipeline (0,16), mappa dei programmi (0,30), mappe uniform (0,43), mappa degli indici (0,51), hash dei vertici non tracciati (0,29). Un "kit" per draw sarebbe di nuovo un dato sparso in memoria. Prima prova, a rischio zero per la grafica: ogni draw registra le voci di cache che legge e, all'inizio del draw *i*, si fa il prefetch di quelle lette dal draw *i+1* del frame prima (`gx2_draw_prefetch.h`, `RBREW_DRAW_PREFETCH`).

| # | Modifica | Misura (4+4 run alternati, profilo) | Esito |
|---|---|---|---|
| 19 | Prefetch fino a 8 righe da 64 byte per voce, 24 voci per draw | `issue_draw_program` 2,95 → **2,46 ms**, ma il ciclo di prefetch costa 0,71 ms (stalli: ~100 prefetch in un colpo solo) e `build_stage` resta uguale (le 24 voci finivano prima di uniform e texture). Render thread 22,91 → 23,40 ms, FPS 34,51 → 33,80 (nel rumore) | **SCARTATO** in questa forma |
| 20 | Prefetch limitato a 1 o 2 righe per voce, 32 voci per draw (3 run per configurazione, alternati) | Render thread 23,53 → 23,36 (1 riga) / 23,53 ms (2 righe); FPS 33,36 → 33,85 / 33,66. Il ciclo di prefetch costa sempre ~0,7 ms, quanto fa risparmiare. Codice nel tag `archive/draw-prefetch` | **SCARTATO** |
| 21 | Cache davanti agli indici 16 → **8192 voci** (`RBREW_IDX_MRU`, hash moltiplicativo) | La ricerca nella mappa degli indici (0,46 ms) sparisce; render thread 23,53 → **23,15 ms** (23,29 / 23,15 / 23,02 contro 23,36 / 23,29 / 23,94); FPS 33,36 → 33,84. 256 KB di memoria | **8192** di default |

**Core e frequenze.** Il gioco gira nel cpuset `immersive` = core 3–5 (`/proc/<pid>/cpuset`, imposto dal kernel): sul Quest 3S non si possono usare più di 3 core, e Meta non documenta nessuna opzione per averne di più. Durante i benchmark i core 3–5 hanno il massimo a 2,208 GHz: è il boost di ricarica col cavo USB (livello 6). Senza cavo il livello sostenuto è il 4 (1,92 GHz), e il boost chiesto dal gioco (`boost=1`) è concesso al massimo 45 s di fila e per il 20% del tempo. **Da misurare senza cavo** (adb via Wi-Fi): il manifest con `com.oculus.trade_cpu_for_gpu_amount = -1` porta la CPU al livello 5 (2,05 GHz) togliendo un livello alla GPU.
| 22 | **Livello CPU 8 forzato** (`adb shell setprop debug.oculus.cpuLevel 8`, proprietà di debug di Meta: resta fino al riavvio, l'app non può impostarla). Core 3–5 fissi a 2,36 GHz invece di 2,21 (col cavo) | Col cavo, 3+3 run alternati: 34,57 → **35,47 FPS** (+2,6%), temperatura 40 °C in tutte le run. Senza cavo il livello normale è il 4 (1,92 GHz): lì il guadagno dovrebbe essere molto più grande, ma non è misurabile senza adb via Wi-Fi | da usare a mano |

Dal log di sistema (`crcs`): il gioco chiede il boost, parte al livello 8 e dopo ~10 s Meta lo toglie ("CPU 8 -> 4, CPU boost ran for too long … The boost must be disabled by the app"). Da quel momento resta al livello 4; col cavo la frequenza sale comunque a 2,21 GHz.
| 23 | Sovrapposizione dei frame anche con stream-out (`RBREW_FRAME_OVERLAP_XFB=1`), rimisurata adesso che gioco (~22 ms) e render thread (~23 ms) sono quasi pari | 3+3 run alternati: 34,66 → 34,91 FPS (+0,7%), ma P95 33,8 → **37,8 ms** e più frame oltre 50 ms (1,3 → 3,0 per run). I 3 core sono già occupati all'~86% (CPU 0,86): quando il gioco smette di aspettare, i thread si contendono gli stessi core e il frame non si accorcia | **SCARTATO** (interruttore lasciato per prove) |

**Conclusione:** il limite non è un singolo thread ma il **lavoro totale della CPU** su 3 core (~63 ms di CPU per frame da ~29 ms, all'86%). Sovrapporre o spostare lavoro tra thread non accorcia il frame; servono meno lavoro in totale, su qualsiasi thread, o frequenze più alte.
| 24 | **Codice generato senza il controllo `mem != nullptr`** (`RBREW_GUEST_MEM_NONNULL`, opzione CMake solo per `gambit_generated`, ON di default). Con `HYPER_OPTIMIZE` era l'unico controllo rimasto su ogni accesso alla memoria del gioco: la chiamata di riserva mai eseguita (`rbrew_read32_checked`) costringeva il compilatore a rileggere e riscrivere i registri del gioco in memoria anche dentro i cicli | Libreria 1,70 → **1,17 GB**. Piazza, 4+4 run alternati tra APK: 34,59 → **35,25 FPS**, P95 33,9 → **32,4 ms**, frame >50 ms 1,75 → 0,25 per run, CPU 0,86 → **0,80**. **Octo Valley**, 2+2 run: **52,01 → 57,48 FPS (+10,5%)**, P95 21,3 → 19,4 ms | **TENUTO** |
| 25 | **Ricompilatore: fusione confronto+salto e scritture `cr` morte.** La fusione esistente non scattava mai: il bit SO è generato come `so = xer; so = so >> 31` e il riconoscitore accettava solo `xer >> 31`. Corretta (salti non fusi 370.000 → 43.900); poi una passata di vitalità toglie le scritture dei campi CR sovrascritte prima di ogni lettura, con i campi volatili (CR0, CR1, CR5–CR7) morti al `return` per l'ABI (scritture `cr` 781.000 → 591.000) | Piazza 3+3: 35,76 → 35,22 FPS (rumore). **Octo Valley** 2+2: 58,31 → **57,03 FPS** (−2%), thread di gioco 16,8 → 17,2 ms. Il compilatore C++ univa già confronto e salto (`cbz`, `b.hs`); la nuova forma rilegge gli operandi al salto e peggiora un po' il codice. Codice nel tag `archive/recompiler-dead-cr` | **SCARTATO** |
| 26 | **Paired single inline per il caso float.** `psq_l`/`psq_st` (e forme indicizzate e "u") con GQR di tipo float caricano o salvano direttamente, sempre inline; i tipi quantizzati vanno su una copia fuori linea (`rbrew_ps_slow`). Prima il corpo con tutti i formati era troppo grande e il compilatore non lo metteva inline: ~2 ms per frame di chiamate su tutti i thread, e ogni chiamata costringeva il chiamante a salvare i registri del gioco | `gambit_guest_bench psq_equivalence` e `paired_equivalence` sul Quest: bit per bit uguali all'interprete (11.008 casi, float e quantizzati). Piazza 4+4: 35,09 → 34,93 FPS (rumore, lì limita il render thread). **Octo Valley** 2+2: **56,96 → 59,19 FPS (+3,9%)**, thread di gioco 17,2 → 16,3 ms | **TENUTO** |
| 27 | Liste sostituite nella cache delle chiamate rilasciate sul thread di manutenzione (`RBREW_DL_DEFER_RELEASE=1`, lotti da 512, invio non bloccante) | 3+3 run profilati: `CallMru::operator=` 0,67 ms → 0 sul render thread, ma render thread 23,24 → 23,12 ms soltanto; FPS 34,16 → 34,45 (rumore). Sopra il 28: 23,16 → 23,13 ms, niente in più. Codice nel tag `archive/dl-deferred-release` | **SCARTATO** |
| 28 | **Lista chiamata: niente copia dei comandi quando c'è la forma baked.** `use_recording` condivideva sia i comandi sia la forma baked, ma chi la usa riproduce sempre quella baked: la copia in più toccava solo un contatore di riferimenti fuori cache, e poi un altro al rilascio. Tolte anche due versioni a due argomenti mai usate | 3 run profilati per configurazione: render thread 23,41 / 23,41 / 23,40 → **23,12 / 23,11 / 23,25 ms**; FPS 34,02 → 34,10 (rumore) | **TENUTO** |

**Livello CPU 8 per 10 minuti** (piazza, col cavo, build `89a7c13`, `debug.oculus.cpuLevel=8`): campioni ogni 30 s, stato termico sempre 0, temperatura 40,0 °C costante, i core 3–5 fissi a 2,36 GHz per tutta la run. **36,19 FPS di media sui 10 minuti**, P95 31,1 ms, 10 frame oltre 50 ms. Nessun segno di throttling: `scripts/quest-awake.sh` ora imposta il livello 8 di default (`CPU_LEVEL=` per lasciare i livelli di Meta, `off` per ripristinare tutto). Senza cavo resta da verificare.
| 29 | Cache compatta davanti alla tabella di dispatch per le chiamate indirette (bucket da 4 voci in una linea, 2 MB, costruita una volta dopo la registrazione). Prima versione: crash a volte all'avvio, perché alcuni indirizzi registrati (0xC0007DD8) sono oltre la fine della tabella; corretto con il controllo dei limiti (6 avvii su 6 puliti) | Chiamate indirette **più lente**: 0,18 → 0,31 ms per frame in Octo Valley, 0,37 → 0,65 in piazza; FPS 57,86 → 57,26 e 34,21 → 34,21. La tabella originale non soffre quanto stimato: le destinazioni calde restano in cache. Codice nel tag `archive/indirect-call-cache` | **SCARTATO** |
| 30 | **PGO (profile-guided optimization) della libreria del gioco.** Codice generato e runtime compilati con il profilo di una build strumentata (`RBREW_PGO=generate`) fatta girare sul Quest in piazza ferma, piazza in rotazione e verso Octo Valley (`scripts/quest-pgo-train.sh`). Il profilo compresso è nel repo (`recompiler/port/pgo/splatoon-quest.profdata.xz`, 4,5 MB) e lo script di build lo usa da solo (`PGO=off` per farne a meno) | **Piazza** 3+3 run alternati tra APK: 34,34 / 34,88 / 34,76 → **36,97 / 36,70 / 38,67 FPS** (34,66 → **37,45**, +8,0%), P95 32,6 → 30,4 ms. **Octo Valley** 2+2: 58,88 → **59,59** (tetto dei 60 FPS), thread di gioco 16,6 → 15,8 ms, 1% low 43 → 47 FPS. La build con il profilo del repo è identica bit per bit a quella misurata | **TENUTO** |

**Scenario d'azione in Octo Valley** (`scripts/bench-inputs/octo-action.txt` con `INPUT_EXTRA`, dopo `TOUCH=1100:512:54`): cicli di 300 frame in cui si cammina e si spara (ZR), ci si sposta di lato, si nuota da calamaro (ZL), si salta (B) e si gira. Gli screenshot mostrano inchiostro sul terreno e il personaggio in punti diversi. È il codice più vicino alle partite che si può automatizzare: il Battle Dojo chiede un secondo controller. Senza PGO contro PGO del primo profilo, 2+2 run: 56,97 contro 56,20 FPS (±1,2), mediana 16,68 ms in entrambi (tetto dei 60 FPS); nessuna regressione visibile.
| 31 | **Profilo PGO v2**: aggiunto lo scenario d'azione in Octo Valley all'addestramento (`quest-pgo-train.sh`, 4 scenari) | Contro il profilo v1, 3+3 run in piazza: 36,28 ± 0,47 → **36,61 ± 0,10 FPS**; azione 2+2: 56,95 → 57,39 (rumore), P95 24,1 → 21,1 ms | **TENUTO** |

Nota: in una run d'azione un frame da **645 ms** è la compilazione di 3 shader nuovi (617 ms di attesa, colonne `ShaderCompiles`/`ShaderWait_ms` del CSV): una variante d'effetto mai vista prima, indipendente dalla PGO. Le compilazioni sincrone degli shader nuovi restano un problema aperto per le partite.
| 32 | Sovrapposizione dei frame con stream-out (`RBREW_FRAME_OVERLAP_XFB=1`) rimisurata sulla build PGO v2: ora il thread di gioco (~16 ms) è molto più leggero del render thread (~22 ms) | 3+3 run alternati: 36,11 → **37,91 FPS (+5%)** in tutti i giri, ma P95 31,2 → 32,8 ms e frame oltre 50 ms 0,33 → 2,0 per run; CPU 0,79 → 0,81 | in verifica (glitch della mappa del GamePad) |

## Glitch "scena lontana sfocata" all'avvio (8 dicembre, notte)

In circa **1 avvio su 8** la vista TV/visore resta per tutta la sessione così: la parte vicina (gradino, HUD) è normale, il mondo oltre pochi metri sparisce e al suo posto c'è un'immagine sfocata e scura (è il "mappa del GamePad sfocata sopra la piazza" di `57b16f5`). Il gioco stesso disegna molto meno (chiamate GX2 1.332 invece di ~6.300 nella prima run del 7 sera, 58 FPS). Riconoscimento negli screenshot: luminosità media del frame ~0,29–0,31 contro ~0,41.

| Prova (frame 1600, `quest-shots.sh`) | Avvii con glitch |
|---|---|
| Sovrapposizione dei frame accesa (`RBREW_FRAME_OVERLAP_XFB=1`) | 0/12 + 3/24 |
| Build normale | **3/24** |
| Pressioni ZL+ZR fermate al frame 870 (prima della piazza) | 3/24: non è l'input del benchmark |
| Modifiche del renderer del 7 pomeriggio spente (cache, uniform, export, liste, indici) | 1/24 |
| Telecamera VR del 7 pomeriggio spenta (`RBREW_VR_LATE_HEAD=0;RBREW_VR_PREDICT=0;RBREW_VR_OVERSCAN=0`) | 2/24 |

Quindi non dipende dalla sovrapposizione dei frame né dalle modifiche di questi giorni. Ipotesi in verifica: il gancio della telecamera (`gx2_camera_hooks.cpp`, `MainCameraIdentity`) registra come "principali" le prime due telecamere LookAt con l'occhio entro 0,25 m da quello del giocatore. Se in un avvio ne riconosce una sola, o una sbagliata, la vista della testa va a una telecamera e il gioco scarta gli oggetti con l'altra: la scena lontana sparisce per tutta la sessione.

**Aggiornamento (mattina dell'8):** con frame del GamePad e CSV dei draw, un avvio col glitch (gl16) disegna normalmente (6.466 chiamate GX2) e lo sfondo sfocato è la **mappa della piazza del GamePad**. Il glitch c'è dal primo frame in piazza. Il gancio della telecamera è escluso (stesse telecamere negli avvii puliti e col glitch), come il post-processo del port (spento con `shader_quality=0`). Causa probabile: tra più render target di colore che vedono la stessa memoria, `gx2_render_upload_texture` lega la prima in ordine di chiave invece di quella scritta più di recente. **Smentita più tardi** (glitch anche con la correzione, nessuna texture con più candidate); tracce di render target, texture e telecamere identiche tra avvii puliti e col glitch. In pausa, prossima pista gli export stream-out (note complete nel tag `archive/dev-notes-2026-12-10`).
