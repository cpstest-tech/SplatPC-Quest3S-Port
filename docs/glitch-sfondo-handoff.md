# Passaggio di consegne: glitch "sfondo sfocato" all'avvio

8 dicembre 2026, mattina. Branch `draw-reuse`. Contesto della notte: [notte-prestazioni-2026-12-07.md](notte-prestazioni-2026-12-07.md); numeri in [perf-log.md](perf-log.md) (sezione "Glitch scena lontana sfocata").

## 8 dicembre, primo pomeriggio: sparito dopo il reset dei dati del visore

Con l'utente che gioca, il glitch usciva a ogni avvio (2 su 2), nella metà bassa della vista. Riprodotto con avvii automatici e rotazione simulata (`RBREW_VR_TEST_TURN=30`, catture `screencap` a 50/75/100 s), con circa 1 avvio su 3–6 col glitch su **ogni** build provata:

| Build | Avvii col glitch |
|---|---|
| attuale (`3e343be`, PGO) | sì |
| `apk-base` (7 dicembre sera, prima del codice generato nuovo) | 1/3 |
| `vr-final` (7 dicembre, 03:50) | 1/4 |
| `vr-before-antialias` (3 dicembre) | 2/6 |
| attuale con `vulkan_cache` vuota | 1/6 |

Quindi **non era il codice di questo branch**: anche la build del 3 dicembre lo faceva, mentre il 6 l'utente non l'aveva mai visto.

Poi, tutto insieme:
- tutti i dati dell'app cancellati tranne i file del gioco (servono `files/content` **e** `files/meta`, altrimenti `Cannot read title metadata`);
- riavvio del visore, che ha installato un aggiornamento di sistema (`…21300610` del 30 novembre → `…22500610` del 3 dicembre);
- passaggio alla **revisione 288**: build in `build/quest-288/`, `content` e `meta` da `Splatoon v288 combined`. Il pacchetto per gli amici del 6 dicembre era già la 288, mentre tutte le build della notte erano la 1.0.

Da lì il gioco funziona, provato dall'utente **sia con la 1.0 sia con la 288**: la revisione non c'entra. Restano due cause possibili, non separate: il **riavvio del visore** con l'aggiornamento di sistema, che l'utente ritiene la più probabile, e i **dati vecchi dell'app**, salvataggio compreso. Per distinguerle basta rimettere `quest-data-full.tar`: se il glitch non torna, era il riavvio.

Backup in `build/quest/profiles/backup-2026-12-08/`: `quest-data-full.tar` (dati vecchi, senza `files/content`) e `quest-data-new-288.tar` (dati nuovi, funzionanti).

Note per le build 288:
- lo script crea una nuova chiave di firma per ogni cartella di output. Per aggiornare l'app senza disinstallarla, copiare `build/quest/runtime-probe-debug.jks` nella nuova cartella e rifirmare;
- il profilo PGO è stato registrato sulla 1.0 e sulla 288 non corrisponde al codice del gioco.

## Il sintomo

In circa **1 avvio su 8** la vista della piazza resta così per tutta la sessione:
- **la parte vicina è normale:** gradino, HUD (livello e monete), ombra;
- **la scena lontana è sostituita** da un'immagine sfocata e stirata, con una fascia nera sopra;
- **si vedono ancora** le etichette con i nomi dei giocatori e gli oggetti molto vicini.

L'immagine sfocata è la **mappa della piazza del GamePad** (vista dall'alto: strada gialla, torre verde, riquadri rosa) disegnata al posto dello sfondo della TV. Il gioco disegna normalmente: ~6.400 chiamate GX2 per frame, come negli avvii puliti. Quindi è un problema del **renderer**, non della logica del gioco.

Screenshot di confronto: `build/quest/bench/shots/gl16-frame_01000…01600.bmp` (glitch dal primo frame in piazza) e `gl16-gamepad_*.bmp`; avvii puliti `gl03-*`. I dump sono capovolti: per vederli dritti, `magick <file> -flip -flop`.

## Come riconoscerlo in automatico

La luminosità media del frame del gioco è ~0,29–0,31 con il glitch e ~0,41 senza:

```bash
magick build/quest/bench/shots/<tag>-frame_01600.bmp -colorspace gray -format '%[fx:mean]' info:
```

Ogni avvio di `scripts/quest-shots.sh` dura ~1,5–2 minuti; con un tasso di 1 su 8 servono ~24 avvii per avere una risposta statistica.

## Cosa è già escluso (24 avvii per prova, frame 1600)

| Prova | Avvii con glitch |
|---|---|
| Build normale | 3/24 |
| Sovrapposizione dei frame accesa | 3/24 (più 0/12) |
| Pressioni ZL+ZR del benchmark fermate prima della piazza | 3/24: **non è l'input** |
| Modifiche del renderer del 7 pomeriggio spente (`RBREW_VBO_MRU=32;RBREW_PIPELINE_MRU=64;RBREW_UBO_MRU=256;RBREW_UBO_PUBLISH_EPOCH=0;RBREW_DL_MRU=64;RBREW_XFB_ALL_BINDINGS=1;RBREW_SWEEP_SCALAR=1;RBREW_IDX_MRU=16`) | 1/24 |
| Telecamera VR del 7 pomeriggio spenta (`RBREW_VR_LATE_HEAD=0;RBREW_VR_PREDICT=0;RBREW_VR_OVERSCAN=0`) | 2/24 |
| Riconoscimento delle telecamere principali (`gx2_camera_hooks.cpp`) tracciato su 24 avvii | stesse due telecamere, stessi conteggi in avvii puliti e col glitch: **non è il gancio della telecamera** |
| Post-processo del port (meteo, DOF, motion blur) | spento nelle impostazioni dell'utente (`shader_quality=0`): **non è lui** |

Il glitch c'era già nella prima run della sera del 7 dicembre, prima delle modifiche alle prestazioni: **non è stato introdotto da questo branch**. Due notti fa era stato attribuito alla sovrapposizione dei frame (`57b16f5`, "0 su 21 senza"), ma era quasi certamente un caso statistico.

## 8 dicembre, tarda mattina: cosa è stato escluso con le tracce

Lavoro messo in pausa per scelta dell'utente: il glitch è raro (4 avvii su 37 in questa sessione) e sparisce riavviando il gioco.

- **Alias delle render target di colore (l'ipotesi di sopra): SMENTITA.** Al primo avvio con `RBREW_ALIAS_NEWEST=1` il glitch c'era, con `ambiguous 0`: nessuna texture ha mai più di una render target candidata. Correzione e contatore tolti dal codice.
- **Render target, copie e letture delle render target: identiche.** Una traccia di due frame (1150–1151: ogni `GX2SetColorBuffer`/`DepthBuffer`, `GX2CopySurface`, copia allo scan buffer e ogni texture legata a una render target) dà la stessa sequenza negli avvii puliti e in quelli col glitch. La TV disegna la scena in `F4385000` (1280x720, fmt 816) con profondità `F4000800`, poi la catena di riduzioni a 320x180 e il GamePad in `F5AE6000` dopo la TV.
- **Texture vecchie rispetto alla memoria: nessuna.** Negli stessi due frame, per ogni texture legata, l'hash dei byte in memoria guest è uguale a quello dell'ultimo caricamento sulla GPU, sia negli avvii puliti sia in quelli col glitch.
- **Telecamere: identiche.** Ogni `LookAtCamera` dei frame 1150–1151 (indirizzo, principale sì/no, posizione, proiezione) è uguale negli avvii puliti e in quelli col glitch: telecamere principali `3CB4CD58` e `3CB4224C`, più la telecamera della mappa del GamePad (`3CB4CEC0`/`3CB43908`, a quota 3.256, 15°). Quindi la mappa viene davvero disegnata in 3D a ogni frame, e il gancio della telecamera VR non c'entra.

Le tracce sono archiviate nel tag `archive/glitch-sfondo-traces` (`RBREW_BIND_TRACE=<file>`, `RBREW_BIND_TRACE_FRAME=<n>`, `RBREW_CAM_TRACE=<file>`).

## Pista successiva: gli export stream-out

Restano i dati che la GPU calcola da sola e che il gioco riusa: gli export stream-out (`gx2_render_vk_draw.cpp`, `publish_streamouts`, `RBREW_XFB_DEFER`). Se un draw della TV legge un export scritto dal passaggio della mappa del GamePad, la geometria lontana esce vista dall'alto: è il sintomo. Indizi: una scorciatoia legata agli export ("1b" nel perf-log) dava la stessa fascia sfocata in 2 avvii su 5, e il tasso del glitch cambiava con la sincronizzazione degli export (`57b16f5`).

Prova iniziata e interrotta: `RBREW_XFB_DEFER=0;RBREW_STREAMOUT_EAGER=1`, 0 glitch su 5 avvii (non significativo). Per una risposta servono ~30 avvii (0 su 30 succede per caso solo nel ~2% dei casi con un tasso di 1 su 8). Se il glitch sparisce, la colpa è della pubblicazione ritardata degli export; poi va trovato quale export legge la TV, aggiungendo alla traccia gli indirizzi degli export (`entry.addresses`) e i vertex buffer dei draw.

**Passa muovendosi? No, camminando no.** Il visore è rimasto fermo nella stessa posizione in tutti gli avvii, puliti e col glitch, quindi l'angolazione non è la causa. In un avvio col glitch (trovato al 20° tentativo, `build/quest/bench/shots/move/`) il personaggio ha camminato in un altro punto della piazza (frame 1800–2000): la parte vicina cambia, ma lo sfondo oltre ~10 m resta la mappa del GamePad. Lo stick destro non gira la vista in VR, perché la vista segue il visore. Resta da provare il **cambio di scena**: il tocco sul Battle Dojo (534, 331) funziona, B non riporta in piazza (TV nera fino al frame 4200). Va trovato come tornare in piazza, per esempio passando da Octo Valley.

Metodo veloce per trovare un avvio col glitch: riavviare finché il frame 1000 ha luminosità < 0,36, scartando gli avvii puliti dopo ~45 s, e lasciare andare solo quello col glitch.

Ciclo di test usato (da rifare, era nello scratch): per `i` da 1 a N, `FROM=1200 TO=1200 scripts/quest-shots.sh bt$i "RBREW_OFFLINE=1;<variabili>"`, luminosità del frame 1200, stop al primo valore < 0,36.

## Stato del visore

Dall'8 dicembre, primo pomeriggio: build 288 di questo branch (`build/quest-288/splatoon-vr.apk`), dati dell'app nuovi. Quello che segue descrive la situazione della mattina.

Sul Quest è installata la build del branch senza diagnostica. Per giocare col livello CPU 8, dopo ogni riavvio lanciare `scripts/quest-awake.sh`, col cavo attaccato.
