# Notte del 7–8 dicembre 2026: prestazioni sul Quest 3S

Branch `draw-reuse`. Numeri completi in [perf-log.md](perf-log.md) (esperimenti 19–23 e sezioni del 7 dicembre sera). Lavoro autonomo fino a **15 ore** dall'inizio (circa fino alle 14 dell'8 dicembre), finché c'è credito.

## Regole

- **Ogni modifica si misura sul visore**, prima e dopo, alternando le build. Se non migliora in modo misurabile si scarta e si scrive nel perf-log con i numeri.
- **Nessun errore di gioco o grafico.** Le modifiche al ricompilatore o al codice generato si controllano facendo girare il gioco: titolo → piazza → Octo Valley, con gli screenshot automatici.
- Si lavora sul branch `draw-reuse`; gli esperimenti scartati vanno in un tag `archive/*`.
- Risposte all'utente sempre in italiano.

## Cosa sappiamo (misurato stasera)

**I 3 core sono il limite.** Horizon OS mette ogni app VR nel cpuset `immersive`, cioè i core 3–5. È imposto dal kernel e nessuna opzione documentata da Meta ne dà di più. In piazza i 3 core sono occupati all'~86%: in totale ~63 ms di CPU per un frame di ~29 ms.

| Thread | CPU per frame (piazza ferma) |
|---|---|
| Render thread | ~23 ms |
| Thread di gioco (Splatoon ricompilato + runtime) | ~22 ms |
| Recorder (comandi Vulkan) | ~10 ms |
| Audio, XR, sweep e altri | ~8 ms |

Conseguenza: spostare lavoro tra i thread o sovrapporli non accorcia il frame (esperimento 23). Servono **meno lavoro in totale** o **frequenze più alte**.

**Frequenze della CPU** (livelli di Meta per Quest 3/3S): 4 = 1,92 GHz, 5 = 2,05, 6 = 2,21, 8 = 2,36.
- Col cavo USB il visore sale da solo a 2,21 GHz (boost di ricarica): i benchmark girano lì.
- Senza cavo il livello sostenuto è il 4 (1,92 GHz). Il boost che chiede il gioco dura ~10–45 s, poi Meta lo toglie ("CPU 8 -> 4, boost ran for too long").
- `adb shell setprop debug.oculus.cpuLevel 8` forza 2,36 GHz fino al riavvio: +2,6% FPS col cavo, temperatura invariata nelle run da 1 minuto. Senza cavo il guadagno dovrebbe essere molto più grande, ma senza adb via Wi-Fi non si può misurare. **Da fare:** run lunga (10–15 minuti) per controllare il throttling termico, e aggiunta allo script `quest-awake.sh`.

**Draw:** in piazza arrivano a Vulkan ~1.770 draw per frame (non 6.400: quelle sono le chiamate GX2 del gioco). Il 99% ha lo stesso stato del frame prima e il 90% anche lo stesso contenuto (`RBREW_DRAW_REUSE_STATS=1`).

## Fatto stasera

| Modifica | Risultato | Esito |
|---|---|---|
| Contatore dei draw ripetuti | 99% stato, 90% contenuto in piazza | tenuto (diagnostica) |
| Prefetch del draw successivo | il prefetch costa quanto fa risparmiare | scartato (`archive/draw-prefetch`) |
| Cache degli indici 16 → 8192 voci | render thread −0,4 ms, ~+1,5% FPS | **tenuto** |
| Sovrapposizione gioco/render anche con stream-out | +0,7% FPS ma P95 +4 ms | scartato |
| Livello CPU 8 forzato | +2,6% col cavo | manuale, via adb |
| `quest-awake.sh` (una sola esecuzione) e `quest-bench.sh` con `TOUCH`/`SCENE`/`MIN_DRAWS` | | tenuti |

## Risultati della notte (aggiornati man mano)

| # | Modifica | Piazza | Octo Valley | Esito |
|---|---|---|---|---|
| 24 | Codice generato senza controllo `mem != nullptr` | 34,6 → 35,3 FPS, CPU 0,86 → 0,80, meno scatti | **52,0 → 57,5** | tenuto (`cc73a92`) |
| 25 | Fusione confronto+salto e scritture `cr` morte nel ricompilatore | rumore | −2% | scartato (`archive/recompiler-dead-cr`) |
| 26 | Paired single float inline | rumore | **57,0 → 59,2** | tenuto (`dcc7eb5`) |
| 28 | Liste chiamate: condivisa solo la forma baked | render thread −0,25 ms | — | tenuto |
| 29 | Cache compatta per le chiamate indirette | più lenta | più lenta | scartato (`archive/indirect-call-cache`) |
| — | Livello CPU 8 per 10 minuti | 36,2 FPS, nessun throttling | — | in `quest-awake.sh` |
| 30 | **PGO della libreria del gioco** | **34,7 → 37,5 (+8%)** | 58,9 → 59,6 (tetto) | **tenuto** |

Nota: in piazza il limite è il render thread, quindi i miglioramenti al codice del gioco si vedono soprattutto dove il limite è il thread di gioco (Octo Valley, e presumibilmente le partite con molti oggetti).

## Piano della notte: il codice generato del gioco

Il thread di gioco esegue Splatoon tradotto da PowerPC a C++. Guardando l'assembly ARM di una funzione calda (`Gambit_fn_02829C54`) si vedono due sprechi:

1. **Controllo `mem != nullptr` su ogni accesso alla memoria del gioco.** Con `HYPER_OPTIMIZE` è l'unico controllo rimasto. Se fallisse chiamerebbe una funzione esterna (`rbrew_read32_checked`), e quella chiamata, mai eseguita in pratica, costringe il compilatore a rileggere e riscrivere in memoria i registri del gioco a ogni giro dei cicli. **Primo esperimento:** `RBREW_GUEST_MEM_NONNULL` (opzione CMake, solo per il codice generato), dove `mem` non viene più controllato.
2. **Flag di confronto (`cr`) salvati in memoria a ogni confronto.** Il compilatore C++ unisce già da solo confronto e salto (`cbz`, `b.hs`), ma la scrittura di `cpu->cr[n]` resta. La fusione del ricompilatore (`fuse_compare_branches`) non scatta mai: il bit SO viene generato come `so = xer; so = so >> 31` e il riconoscitore accetta solo `xer >> 31`. Correggerla non toglie la scrittura del CR, quindi il guadagno atteso è piccolo: **non prioritaria**.

Altri candidati, in ordine:
- registri del gioco in variabili locali dentro le funzioni (spill solo alle chiamate);
- eliminare le scritture di `cr`/`xer` che vengono sovrascritte prima di essere lette (analisi di vitalità nel ricompilatore);
- lato runtime del thread di gioco: `count_list_queries` (~0,9 ms), `bake_commands` (~0,56), mutex (~0,64);
- render thread: bind delle texture (~2,5 ms con gli alias), replay delle display list (~4,5 ms).

## Come si lavora

**Tempi sul PC (Ryzen 7 7700, 16 thread):** ricompilare tutto il codice del gioco richiede ~38 minuti di CPU, cioè ~3–6 minuti con `JOBS=16`. Un tentativo completo (modifica → build → A/B sul visore) sta in 35–45 minuti.

```bash
# build con un'opzione del codice generato
GUEST_MEM_NONNULL=ON JAVA_HOME="$HOME/.jdks/jdk-17.0.21+9" VR=1 JOBS=16 \
  scripts/build-android-game-apk.sh '/home/paolo/Scaricati/SPT_ziperto.com/Splatoon [AGMP01]/code/Gambit.rpx'

# A/B tra due APK: installare a turno, poi una run per volta
adb -s 340YC10G8B09ZC install --no-incremental -r <apk>
RUNS=1 WARMUP=20 MEASURE=40 scripts/quest-bench.sh <nome>-<a|b>-r<N> "RBREW_OFFLINE=1"
scripts/quest-ab-table.py <nome>

# Octo Valley
TOUCH="1100:512:54" SCENE=3 MIN_DRAWS=1000 scripts/quest-bench.sh <nome> "RBREW_OFFLINE=1"
```

Dopo ogni riavvio del Quest: indossarlo un attimo per sbloccarlo (lo storage resta cifrato fino allo sblocco), poi `scripts/quest-awake.sh`.

## PGO: come si usa e come migliorarla

La build Android usa da sola il profilo nel repo (`recompiler/port/pgo/splatoon-quest.profdata.xz`). Il profilo è stato preso in piazza (ferma e in rotazione) e andando in Octo Valley. Il codice che durante l'addestramento non è mai stato eseguito, per esempio le **battaglie** e le **missioni di Octo Valley**, il compilatore lo considera "freddo": lì la PGO aiuta meno e può persino pesare un po'. Il Battle Dojo non si può automatizzare perché chiede un secondo controller ("Waiting for opponent to connect a controller").

**Per un profilo migliore basta giocare:**

```bash
PGO=generate JAVA_HOME="$HOME/.jdks/jdk-17.0.21+9" VR=1 \
  scripts/build-android-game-apk.sh '/home/paolo/Scaricati/SPT_ziperto.com/Splatoon [AGMP01]/code/Gambit.rpx'
adb install --no-incremental -r build/quest/splatoon-vr.apk
# giocare 15-20 minuti dal menu del visore: partite, missioni, piazza (il gioco va a ~24 FPS: è normale)
scripts/quest-pgo-train.sh --merge      # scarica files/pgo.profraw e aggiorna il profilo nel repo
JAVA_HOME=... VR=1 scripts/build-android-game-apk.sh '...Gambit.rpx'   # build normale con il profilo nuovo
```

La build strumentata scrive `files/pgo.profraw` ogni 3.000 frame, quindi basta chiudere il gioco quando si vuole. Dopo grandi modifiche al codice, `scripts/quest-pgo-train.sh '<Gambit.rpx>'` rifà da solo gli scenari automatici.

## Fine della sessione (8 dicembre, mattina)

Ci siamo fermati per scelta dell'utente: la chat era satura, non perché mancassero cose da provare. Lavoro aperto: il glitch dello sfondo sfocato all'avvio ([glitch-sfondo-handoff.md](glitch-sfondo-handoff.md)) e i candidati elencati sopra (render thread: bind delle texture e replay delle display list; compilazioni sincrone degli shader nelle partite).
