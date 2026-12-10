# Passaggio di consegne: riutilizzare lo stato dei draw tra un frame e l'altro

7 dicembre 2026, sera. Da qui riparte la prossima sessione sulle prestazioni del render thread su Quest 3S. Contesto completo: [perf-log.md](perf-log.md) (sezioni "Bordi neri girando la testa" e "Render thread, stesso pomeriggio") e [render-thread-handoff.md](render-thread-handoff.md).

## Regole della sessione

- **Si lavora per tutto il tempo dato.** Finire un punto non è un motivo per fermarsi. Nel riepilogo finale va scritto se ci si è fermati per la scadenza o perché non restava niente da provare.
- **Ogni modifica si misura sul visore**, prima e dopo, alle impostazioni dell'utente. Niente modifiche tenute "a sensazione". Se non migliora in modo misurabile si scarta, e si scrive nel perf-log con i numeri.
- **La grafica non deve peggiorare.** In questo lavoro la correttezza è il rischio principale (vedi sotto).
- Si lavora su `main`, seguendo [AGENTS.md](../AGENTS.md): clang-format, logging col modulo di log, test per le modifiche importanti. Le modifiche al renderer stanno in `recompiler/port/os/gx2/`.
- Ogni modifica dietro una variabile `RBREW_*`, così l'A/B si fa sulla stessa build. `rbrew_env` arriva dopo il caricamento della libreria: la variabile non va letta in un inizializzatore statico di namespace (va bene uno `static` locale dentro una funzione).

## Stato attuale

`main`, ultimo commit di codice `c590ed0`. Piazza, offline, 1080p (render target 1440×1440), anisotropico 4x, 120 Hz.

| Scena | FPS |
|---|---|
| Piazza ferma | ~33 (stamattina ~31) |
| Rotazione 180°/s | ~47,5 |
| Oscillazione della testa ±60° | ~39,4 |

CPU per frame nella piazza ferma (profilo `PROFILE=1`, 40 s):

| Thread | ms/frame |
|---|---|
| Render thread | **~24,3** (il limite) |
| Thread di gioco | ~22,5 |
| Recorder (registrazione Vulkan) | ~10 |

Profilo off-CPU (`simpleperf --trace-offcpu`): il thread di gioco passa ~22% del tempo in `GX2DrawDone` ad aspettare che il render thread svuoti la coda; il render thread è il collo di bottiglia. L'app ha **3 core** (3–5).

## Dove va il tempo del render thread

La piazza fa ~6.400 draw per frame. Per **ogni** draw, a **ogni** frame, il render thread ritraduce da capo lo stato GX2 in stato Vulkan. Costo proprio per frame (build attuale):

| Funzione | ms/frame | Cosa fa | Dove |
|---|---|---|---|
| `issue_draw_program` | ~3,0 | lookup mesh (`cached_vertex_buffer`), hash delle mesh non tracciate, pipeline | `gx2_render_vk_draw.cpp:5498` |
| `build_stage` | ~2,5 | impacchetta gli uniform, lookup dei blocchi uniform, descriptor | `gx2_render_vk_draw.cpp:4007` |
| `replay_baked` | ~1,7 | ciclo sulle op delle liste | `gx2_display_list.cpp:1111` |
| `gx2_render_upload_texture` | ~1,7 | bind texture, controllo alias con render target | `gx2_render_vk.cpp:1777` |
| `call_display_list` + `use_recording` | ~2,7 | lookup delle liste chiamate | `gx2_display_list.cpp:1476`, `:454` |
| `resolve_active_program` | ~1,2 | chiave dello shader, lookup del programma | `gx2_render_vk_draw.cpp:2194` |

Riga per riga, quasi tutto è **latenza di memoria**: cache miss nelle tabelle di mesh, uniform, pipeline e programmi, toccate in ordine sparso da migliaia di oggetti diversi. Oggi le cache davanti alle tabelle sono state allargate (mesh 32768, pipeline 4096, uniform 2048 voci): il guadagno rimasto per quella strada è di frazioni di ms.

## L'idea

Gran parte dei draw di un frame **disegna la stessa cosa del frame prima**: stesso shader, stessa pipeline, stessa mesh, stesse texture. Cambiano solo i **dati** (matrici della telecamera, posizioni, luci). Si potrebbe tradurre lo stato una volta, memorizzarlo e nei frame dopo fare solo un controllo veloce del tipo "è cambiato qualcosa?". Se non è cambiato niente, si usa la traduzione pronta (programma, pipeline, buffer dei vertici, descriptor delle texture) e si ricalcolano solo i dati che cambiano davvero (gli uniform).

### Dato già noto che cambia il piano

Commento in `gx2_display_list.cpp:1743`: **in piazza il 94% dei ~13.300 comandi per frame è nuovo a ogni frame.** Il gioco ricostruisce le liste lunghe a ogni frame, e i comandi contengono anche valori che cambiano (parole uniform incorporate, indirizzi dei blocchi uniform in doppio buffer). Il riutilizzo di **liste intere** (che esiste già: `commands_hash` / `same_commands`, solo per liste ≤ 512 comandi) quindi **non funziona** qui.

Il riutilizzo va fatto **per draw**, con una chiave che descrive lo stato del draw **escludendo i dati**: programma, stato della pipeline, render target, mesh (indirizzo e dimensione dei buffer dei vertici e degli indici), texture e sampler.

### Tetto realistico

Supponiamo che l'80% dei draw sia riutilizzabile e che il riutilizzo tolga tre quarti del costo di traduzione (che è circa metà del render thread, ~12 ms). Si risparmiano ~7 ms e il render thread scende a ~17–18 ms. A quel punto il limite diventa il **thread di gioco** (~22 ms, logica di Splatoon, non toccabile). Nel caso migliore la piazza passa da ~33 a **~40–42 FPS (+20–25%)**, non oltre. Con un 30% di draw riutilizzabili il guadagno è piccolo.

## Passo 0: misurare il tetto (circa un'ora, da fare per primo)

Prima di scrivere il riutilizzo, contare **quanti draw per frame hanno lo stesso stato del draw corrispondente del frame prima**.

- Al punto in cui `issue_draw_program` ha risolto tutto (programma, `PipelineRequest`, mesh, texture), calcolare un hash dello stato **senza dati**. Ingredienti: `prog->id`, `S.current_fbo_id`, `S.target_masks`, stato raster e blend, `r.input` (attributi), per ogni slot di vertici letto indirizzo, dimensione e stride, il buffer indici, per ogni texture viva il descriptor e l'unità, i sampler.
- Tenere l'insieme degli hash del frame precedente (un `unordered_set`, o un array ordinato per hash). Contare per frame quanti hash nuovi c'erano già.
- Contare a parte "stato uguale **e** generazioni di scrittura uguali" (mesh e texture non riscritte), che è il caso davvero riutilizzabile senza ricontrolli costosi.
- Stampare nel log SplatPCPerf ogni 2 s (vedi `report_android_present_timing` in `gx2_vk.cpp`): draw, uguali per stato, uguali anche per contenuto. Dietro `RBREW_DRAW_REUSE_STATS=1`.
- Misurare in piazza ferma, in rotazione (`RBREW_VR_TEST_TURN=180`) e in Octo Valley.

Decisione: sopra il ~70% di draw riutilizzabili si procede; sotto il ~40% conviene fermarsi.

## Passo 1: progetto del riutilizzo

Cosa si può memorizzare per draw (valido finché la chiave non cambia):
- il `Program*` già risolto (salta `resolve_active_program`);
- la `VkPipeline` (salta `get_pipeline` e la chiave da ~1 KB);
- i `BufferRef` dei vertici e degli indici, finché le loro generazioni di scrittura non cambiano;
- i descriptor delle texture, finché le texture non vengono riscritte e non cambiano gli alias con i render target.

Cosa va rifatto a ogni frame comunque:
- impacchettare gli **uniform** (i dati cambiano a ogni frame: telecamera, animazioni);
- registrare i comandi Vulkan (`vkCmd*`, sul thread recorder).

Fonti di invalidazione già presenti nel codice, tutte da rispettare:
- **generazioni di scrittura** della memoria guest (`gx2_write_generation*`, `gx2_write_watch.cpp`): mesh e uniform tracciati;
- **dati non tracciati**: hash una volta per frame (`hash_guest_bytes`, epoca `g_gx2_frame_epoch`);
- **stream-out pubblicati** in memoria guest: contatore `s_streamout_publishes` (aggiunto oggi) e `gx2_render_invalidate_textures`;
- **export in sospeso**: `flush_streamouts_for_draw` deve restare *prima* di qualsiasi lettura (ora controlla solo i binding vivi del programma);
- **revisioni dei render target** (alias texture ↔ colore/profondità): `S.effective_color_revision()`, `S.effective_depth_revision()`;
- **ricompilazione o rilascio di programmi e pipeline** (`s_last_pipeline_lookup.reset()`, cleanup dei programmi): il riutilizzo va svuotato in quei punti.

Dove memorizzare: in una tabella per draw indicizzata da (lista chiamante, indice dell'op nella lista) non funziona, perché le liste sono nuove a ogni frame. Funziona invece una tabella indicizzata dall'**hash dello stato** del passo 0, come le cache direct-mapped di oggi, con verifica completa della chiave in caso di hit.

## Come capire se è cambiato qualcosa, e come verificarlo

Non si ragiona sui casi del gioco, ma sugli **ingredienti** che la traduzione legge: shader, stato della pipeline, memoria dei vertici e degli indici, texture, render target. Se nessuno è cambiato, il risultato è per forza lo stesso. Ogni kit salva, insieme alla traduzione, i **numeri di versione** con cui è stato fatto: generazioni di scrittura della memoria, revisioni dei render target, `s_streamout_publishes`, epoca della cache delle pipeline. Al frame dopo, se i numeri sono gli stessi si usa il kit, altrimenti si rifà.

**Autoverifica** (da scrivere insieme al riutilizzo):
- **completa**, per i test (`RBREW_DRAW_REUSE_VERIFY=1`): per ogni draw riutilizzato si rifà anche la traduzione completa e si confrontano programma, pipeline, buffer e descriptor. Ogni differenza va nel log con il draw, la scena e l'ingrediente cambiato. Gira con gli script di input automatici (titolo → piazza, piazza in rotazione, Octo Valley, Battle Dojo): nessun bisogno di giocare a mano;
- **a campione, lasciata nel gioco dell'utente**: controlla ~1 draw riutilizzato su 100 (costo trascurabile) e scrive le differenze in un file in `files/` sul visore (le build release hanno `RBREW_DISABLE_LOGGING`, quindi non va nel log normale), leggibile con `adb exec-out run-as org.rebrewu.splatoon cat files/<nome>`. Così, se mentre gioca vede un glitch, il file dice quale draw e perché.

**Preferenza dell'utente:** un piccolo glitch grafico raro è accettabile in cambio di prestazioni; un calo di prestazioni o i frame lenti ("frame troppo brutti") lo sono meno. Comunque niente glitch frequenti o gravi, e ogni caso noto va registrato.

## Rischi noti

- **Sono errori subdoli, non crash.** Stanotte una scorciatoia sul bind delle texture legata agli export ha prodotto una fascia sfocata in 2 avvii su 5 (perf-log, esperimento 1b). La sovrapposizione dei frame con stream-out ha mostrato la mappa del GamePad sfocata sopra la piazza in 6 avvii su 36. Ogni versione va verificata su **molti avvii** e in più scene.
- L'illuminazione per oggetto viene da stream-out pubblicati **un frame dopo** e letti da una texture 3D: è il caso più delicato.
- Il fast path del bind texture è **spento** quando ci sono export in sospeso (`gx2_render_vk.cpp:1785`), cioè quasi sempre in piazza. Non riattivarlo senza capire perché la 1b falliva.

## Verifica veloce sul PC (da preparare)

La correttezza non va verificata per forza sul visore: il renderer è lo stesso codice anche nella versione PC.
- Build PC/Linux: qui **non è configurata**. `cmake` fallisce perché manca il profilo delle dipendenze Vulkan: va costruito con `recompiler/tools/build_vulkan_dependencies.py` e `SDL2_DIR` va puntato alla sua cartella cmake. Prima cosa da verificare: che il gioco compili e giri su questo PC.
- Strumenti già esistenti, validi anche su PC:
  - `RBREW_INPUT_SCRIPT` (`runtime/benchmark_input.h`) per un input ripetibile;
  - `RBREW_FRAME_DUMP_DIR`, `RBREW_FRAME_DUMP_EVERY`, `RBREW_FRAME_DUMP_FROM` e `RBREW_FRAME_DUMP_TO` per salvare i frame in BMP.
- Confronto automatico: stessa build, riutilizzo acceso contro spento, stessi frame, differenza pixel per pixel (`magick compare -metric AE`). Va tenuto conto che i passanti della piazza cambiano a ogni avvio: confrontare zone fisse oppure una scena senza NPC.
- Il visore serve solo alla fine, per gli FPS veri.

## Come lavorare sul visore

Seriale `340YC10G8B09ZC`. Tenerlo sveglio (`svc power stayon true`, `settings put system screen_off_timeout 2147483647`, `am broadcast -a com.oculus.vrpowermanager.prox_close`) e con luminosità bassa (`settings put system screen_brightness 30`).

```bash
# build (incrementale: ~10 s per un file cambiato)
JAVA_HOME="$HOME/.jdks/jdk-17.0.21+9" VR=1 JOBS=6 \
  scripts/build-android-game-apk.sh '/home/paolo/Scaricati/SPT_ziperto.com/Splatoon [AGMP01]/code/Gambit.rpx'
adb -s 340YC10G8B09ZC install --no-incremental -r build/quest/splatoon-vr.apk

# un run (salva e ripristina settings.ini e vr.ini)
RUNS=1 WARMUP=20 MEASURE=40 scripts/quest-bench.sh <nome> "RBREW_OFFLINE=1;RBREW_X=1"
PROFILE=1 ...                                   # anche simpleperf e report dei frame lenti
scripts/quest-ab-table.py <prefisso>            # media e dispersione per configurazione (run <prefisso>-<config>-rN)
scripts/quest-spike-report.py --average run1.csv run1.samples.txt   # ms/frame per thread e funzione
scripts/quest-profile-lines.py run1.samples.txt <libSplatoon.so> <frame> funzione...   # righe calde
scripts/quest-offcpu-report.py off.samples.txt <secondi> <tid>...   # dove aspettano i thread

# controllo visivo su più avvii (frame del gioco, non del compositor)
FROM=1000 TO=1800 EVERY=400 scripts/quest-shots.sh "a1 a2 a3 a4 a5" "RBREW_OFFLINE=1"
```

Metodo che ha funzionato oggi: A/B **alternati** (vecchio, nuovo, vecchio, nuovo...), 3+3 o 4+4 run, confrontando il **tempo CPU della funzione e del render thread** nel profilo. Tra run della stessa build gli FPS variano di ±1–2%.

## Trappole incontrate oggi

- **Non ricompilare mentre gira un `PROFILE=1`**: `report-sample` simbolizza con la libreria su disco. Per l'analisi riga per riga, copiare `build/quest/game-runtime/libSplatoon.so` prima di ricompilare.
- `quest-bench.sh` **riusa le cartelle** con lo stesso nome: se si aspetta `run1.txt`, cancellare prima la cartella, altrimenti si leggono i dati vecchi.
- `pgrep -f "<pattern>"` dentro un comando che contiene lo stesso pattern trova sé stesso: un'attesa così non finisce mai.
- `sched_yield` nel profilo viene dal backoff interno di `std::atomic::wait` di libc++, non dai cicli scritti a mano.
- Lo screenshot di Meta (`am startservice -n com.oculus.metacam/.capture.CaptureService -a TAKE_SCREENSHOT`) è un ritaglio centrale: utile per l'immagine, non per i bordi.
- I frame "stale" del compositor sono bimodali tra run (~0 oppure ~24/s nella rotazione continua) e non dipendono dal bordo né dal lock della coda.
