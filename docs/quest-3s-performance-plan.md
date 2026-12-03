# Piano prestazionale per Quest 3S

L'obiettivo è raggiungere 60 FPS di gioco stabili su Meta Quest 3S con Splatoon EUR v16 a 540p. Verificare almeno 60 secondi a shader caldi in piazza e in un livello attivo. Misurare i frame guest e quelli presentati con FPS medi, P95 e P99.

## Punto di partenza

- **Piazza, 300 frame dopo il riscaldamento.** 26,0 FPS medi, P95 di 41,74 ms, circa 1.246 draw call per frame e attesa media di presentazione di 2,58 ms.
- **Profilo a gioco attivo.** 11.637 campioni `simpleperf`, circa il 41% sul thread Vulkan e il 23% sul thread di gioco. Sul renderer emergono hashing delle texture, validazione dei vertex buffer, letture dell'orologio e reset dei command buffer. ADPF risultava attivo con target di 16,67 ms.
- **Iterazione 1.** L'APK è stato compilato e firmato. Le modifiche eliminano le letture dell'orologio per l'interpolazione quando la cattura è inattiva, correggono lo spegnimento del profiling dell'overlay e aggiungono `-Bsymbolic-functions` su Android. L'impatto sul Quest è ancora da misurare. Sul visore è stata ripristinata la build precedente e sono stati verificati salvataggi e impostazioni.

I file `build/quest/profiles/baseline-warm-plaza.csv` e `build/quest/profiles/active-baseline.data` sono disponibili nella copia locale originale. La procedura per compilare il runtime e l'APK è in [Android ARM64 runtime](android-runtime.md).

- **Iterazione 2 (branch `quest3s-perf-overhaul`).** Tracciamento delle scritture guest tramite protezione delle pagine, al posto dell'hashing e dei confronti per texture, vertex e uniform. Clear differiti come `LOAD_OP_CLEAR`, per non scaricare e ricaricare i tile di Adreno. Priorità dei thread e sessione ADPF unica per game, render, recorder e traduttore shader. `-O3` effettivo sul runtime. Rigenerazione automatica del C++ del gioco. Ogni modifica ha un interruttore: `RBREW_WRITE_TRACK=0`, `RBREW_DEFERRED_CLEARS=0`, `RBREW_THREAD_ROLES=0`. I dettagli sono in [Android ARM64 runtime](android-runtime.md#tile-gpu-and-android-specific-paths). Va ancora misurata sul visore: confrontare la piazza con e senza ciascun interruttore.

- **VR, fase 1 (branch `quest3s-vr`).** Modalità cinema OpenXR: il gioco viene mostrato su uno schermo virtuale disegnato dal compositor e i controller Touch fanno da GamePad. Dettagli in [Android ARM64 runtime](android-runtime.md#vr-theater-mode). Prossimo passo: lo stereo e poi Application SpaceWarp, cioè 60 FPS di gioco mostrati a 120 Hz.

## Iterazioni da completare

1. **Rendere ripetibile il test.** Usare lo stesso punto e la stessa inquadratura della piazza, con preset e overlay identici. `python3 recompiler/tools/measure_quest_surface.py build/quest/profiles/run.csv --seconds 60` legge le presentazioni da SurfaceFlinger. Affiancare il CSV guest tramite `RBREW_BENCHMARK_CSV`. L'APK diagnostico con `wrap.sh`, installato in modalità incrementale, non ha prodotto il CSV. Riprovare con `adb install --no-incremental -r` e verificare che lo script venga eseguito. Usare l'input script di `benchmark_input.h` se serve automatizzare il passaggio dalla schermata iniziale.
2. **Confrontare la baseline con l'iterazione 1.** Ripetere la misura con il solo overlay semplice per quantificare il costo del pannello prestazioni. Acquisire un nuovo `simpleperf` mentre l'Activity è in primo piano e SurfaceFlinger registra nuove presentazioni. Tenere la libreria locale con simboli e lo stesso build ID dell'APK installato.
3. **Ridurre il costo del renderer.** Misurare separatamente `RBREW_RENDER_SPLIT=0` e `RBREW_GX2_ASYNC=0` per valutare l'impatto di sincronizzazioni e risvegli. Ottimizzare `texture_content_hash` e `cached_vertex_buffer` conservando gli hash dei texture pack e la visibilità degli aggiornamenti durante il frame. Aggiungere una regressione per le scritture tra draw.
4. **Riprofilare prima di cambiare il codice guest.** Se il thread di gioco domina, partire da `Gambit_fn_02829C54` e dal dispatch indiretto. Valutare ThinLTO selettivo su poche unità. La build ThinLTO sull'intero corpus aveva fatto fallire `lld`. Collocare le modifiche specifiche del gioco in `Manifest/` o `recompiler/port/hooks/`.
5. **Verificare il risultato finale.** Installare la build migliore e ripetere i test a caldo. `native_timing`, `native_queue` ed `efficiency_queue` sono passati. `native_queries` era passato sulla baseline e nell'ultimo run è fallito mentre era attivo il layer implicito `lsfg-vk`. Ripetere con quel layer disattivato per distinguere una regressione da un problema dell'ambiente.
