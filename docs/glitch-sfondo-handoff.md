# Passaggio di consegne: glitch "sfondo sfocato" all'avvio

8 dicembre 2026, mattina. Branch `draw-reuse`. Contesto della notte: [notte-prestazioni-2026-12-07.md](notte-prestazioni-2026-12-07.md); numeri in [perf-log.md](perf-log.md) (sezione "Glitch scena lontana sfocata").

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

## Causa probabile (da confermare)

`gx2_render_upload_texture` (`recompiler/port/os/gx2/gx2_render_vk.cpp`, ramo "Render-to-texture"): quando la memoria di una texture coincide con quella di una render target di colore, il renderer lega **la prima candidata compatibile** in `entry.color_candidates`. Le candidate vengono da `S.cb_map`, una `std::map` ordinata per chiave (indirizzo, formato, dimensioni, pitch...).

Il gioco riusa la memoria tra passate diverse: in alcuni avvii la render target della mappa del GamePad finisce allo stesso indirizzo dello sfondo della TV. Se la sua chiave viene prima nell'ordinamento, la TV legge la mappa. L'indirizzo cambia da avvio ad avvio con i tempi di allocazione, e questo spiega l'1 su 8. Per la profondità c'è già la regola giusta (vince l'immagine con `content_generation` più alto, cioè scritta per ultima); per il colore manca.

## Correzione pronta, non verificata

Nel working tree (commit WIP sul branch), **spenta di default**:
- `RBREW_ALIAS_NEWEST=1`: tra le candidate compatibili lega quella scritta più di recente (`content_generation` più alto). `refresh_bound_render_texture` passa dalla stessa funzione, quindi è coperto anche il rebind a ogni draw.
- `RBREW_ALIAS_TRACE=<file>` (diagnostica temporanea, da togliere): ogni 300 frame scrive quante volte una texture ha avuto più candidate (`ambiguous`) e quante volte la scelta "più recente" è diversa dalla prima (`changed`).

## Verifica veloce da fare

1. Installare la build del branch (`JAVA_HOME=... VR=1 JOBS=16 scripts/build-android-game-apk.sh '<Gambit.rpx>'`).
2. Fare ~20 avvii alternando `RBREW_ALIAS_NEWEST=0` e `=1`, con `RBREW_ALIAS_TRACE=/data/data/org.rebrewu.splatoon/files/alias.txt`, screenshot al frame 1200 e lettura di `files/alias.txt`. Ogni avvio dice da solo se il caso si è presentato.
3. Atteso:
   - avvii senza sovrapposizione: `ambiguous 0` e frame pulito;
   - con la sovrapposizione e la correzione spenta: `changed > 0` e glitch;
   - con la correzione accesa: frame pulito anche quando `changed > 0`.
4. Se confermato: correzione accesa di default, contatore tolto, controllo visivo in Octo Valley (`TOUCH=1100:512:54`) e A/B degli FPS (non dovrebbero cambiare), poi commit e riga nel perf-log.

**Passa muovendosi? No, camminando no.** Il visore è rimasto fermo nella stessa posizione in tutti gli avvii, puliti e col glitch, quindi l'angolazione non è la causa. In un avvio col glitch (trovato al 20° tentativo, `build/quest/bench/shots/move/`) il personaggio ha camminato in un altro punto della piazza (frame 1800–2000): la parte vicina cambia, ma lo sfondo oltre ~10 m resta la mappa del GamePad. Lo stick destro non gira la vista in VR, perché la vista segue il visore. Resta da provare il **cambio di scena**: il tocco sul Battle Dojo (534, 331) funziona, B non riporta in piazza (TV nera fino al frame 4200). Va trovato come tornare in piazza, per esempio passando da Octo Valley.

Metodo veloce per trovare un avvio col glitch: riavviare finché il frame 1000 ha luminosità < 0,36, scartando gli avvii puliti dopo ~45 s, e lasciare andare solo quello col glitch.

Il ciclo di test già pronto (scratch, da rifare): per `i` da 1 a 20, `INPUT=<input con ZL+ZR fino al frame 870> FROM=1200 TO=1200 scripts/quest-shots.sh al$i "RBREW_OFFLINE=1;RBREW_ALIAS_NEWEST=$((i%2));RBREW_ALIAS_TRACE=..."`, poi `adb exec-out run-as org.rebrewu.splatoon cat files/alias.txt`.

## Stato del visore

Sul Quest è installata la build buona della notte: PGO v2, `f97a57f`, senza diagnostica. Per giocare col livello CPU 8, dopo ogni riavvio lanciare `scripts/quest-awake.sh`, col cavo attaccato.
