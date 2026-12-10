# Piano: distribuzione Quest (installer PC + aggiornamenti nel visore)

Stato: la prerelease firmata `v0.1.0` è disponibile e la prima installazione è stata provata sul visore.
Restano da verificare la ripresa dell’installazione, l’aggiornamento del runtime, il rollback e le prestazioni.
Leggi anche `AGENTS.md` e la regola globale
"niente compilazione in locale": ogni verifica di build/test passa da GitHub Actions
(`gh run view --log-failed`); le prove sul visore le fa l'utente.

## Test da completare su Quest 3S

Prima di iniziare, annota la versione di Horizon OS e il commit o il run CI degli artefatti.
Per provare l’installazione completa, usa il Builder e la distribuzione di test dello stesso commit.
Scarica l’artefatto `splatpc-quest-test-distribution` e imposta `SPLATPC_QUEST_DIST_DIR` sulla cartella
estratta prima di aprire il Builder. [Installazione con gli artefatti CI](android-runtime.md#distribution-build-and-installation)

| Prova | Risultato da registrare |
|---|---|
| [APK di prova della Fase 0](android-runtime.md#quest-distribution-feasibility) | Il pannello 2D apre la VR, compare il pannello magenta e si torna all’hub. Annota separatamente l’esito di `dlopen`, SDL diretto, `System.load()` e copia ADB con APK non debuggable. |
| [Benchmark della libreria separata e dello storage](android-runtime.md#game-benchmarks-for-tests-3-and-4) | Con lo stesso dump EUR v288, confronta build unica e separata, poi memoria interna ed esterna. Registra tempo per arrivare in piazza, FPS, p95/p99, scatti oltre 50 ms e stato termico. |
| Prima installazione dal Builder | Seleziona base EUR v16 e update EUR 288, autorizza il debug USB e premi **Installa**. Il launcher conferma l’importazione, **Gioca** apre il titolo in VR e la lingua scelta si applica anche offline. |
| Reinstallazione e salvataggi | Ripeti **Aggiorna il Quest** con gli stessi file. Controlla che i contenuti restino invariati, che il trasferimento incrementale salti i file immutati e che salvataggi e impostazioni del visore vengano conservati. Prova anche il ripristino da un backup su dati di prova. |
| Ripresa e riparazione | Durante una copia di prova, scollega il cavo prima dell’applicazione. Controlla che il gioco precedente si avvii. Ricollega, ripeti l’installazione e verifica il riuso dei file temporanei. Rimuovi un file di contenuto su un’installazione di prova e controlla che il Builder lo ripristini. |
| Migrazione da una build di sviluppo | Con un salvataggio di prova in un APK di sviluppo debuggable, abilita la migrazione nelle opzioni avanzate. Verifica che il backup in `quest-backups/` sia disponibile e che il salvataggio si apra nel launcher appena installato. |
| Aggiornamento del runtime | Con un feed di prova HTTPS e la chiave di test incorporata nel launcher, pubblica un runtime compatibile e verifica che entri in uso al prossimo avvio. Un feed incompatibile deve mostrare il messaggio che chiede il Builder. Una firma non valida deve lasciare attiva la versione corrente. |
| Rollback e interruttore degli aggiornamenti | Con un runtime candidato di prova che si arresta prima del primo frame OpenXR, verifica che dopo due tentativi il launcher torni a una versione utilizzabile. Disattiva poi gli aggiornamenti automatici e verifica che una nuova versione del feed non venga scaricata. |

Il controllo della firma in CI usa un programma PowerPC sintetico e chiavi temporanee. Le prove del feed
e del rollback sul dispositivo richiedono un ambiente di test firmato con una chiave sotto il tuo controllo.
[Feed e firma](android-runtime.md#runtime-updates-and-rollback)

## Obiettivo

- **Prima installazione:** il giocatore apre SplatPC Builder sul PC (Windows/Linux), sceglie
  "Meta Quest", trascina dump v16 (+ update 288), collega il visore e preme Installa.
- **Aggiornamenti:** il visore si aggiorna da solo quando cambia solo il nostro codice. Quando serve
  ricompilare il codice del gioco mostra "Aggiornamento disponibile: serve il tuo PC".
- **Sul Quest serve il dump europeo con la v288** (gira meglio): il giocatore fornisce dump base
  EUR v16 **e** update EUR 288. USA e JPN non sono supportati sul Quest. La lingua del gioco si
  sceglie a parte (vedi `docs/quest-launcher-installer-design.md`).
- **Installer per Windows, Linux e macOS.** Su Mac solo la destinazione Quest. Il Builder rifiuta la destinazione Quest senza EUR + update 288 (`title_version` 0x120 in
  `meta/meta.xml`, rilevato come già fa `Builder/roms`). Il desktop resta com'è (v16 o 288).
- Non distribuiamo mai codice o asset Nintendo: tutto ciò che deriva dall'RPX resta prodotto sul PC
  del giocatore.

## Architettura

Tre pezzi, con ciclo di vita separato:

| Pezzo | Contenuto | Chi lo produce | Dove vive sul Quest | Aggiornato da |
|---|---|---|---|---|
| **Launcher APK** | Java (`SplatoonActivity`), SDL2 nativo, `libc++_shared`, loader OpenXR, `libsplatpc_loader.so`, un **runtime di riserva** | CI, firmato con la chiave del progetto | APK installato | Builder (adb), raramente |
| **Runtime** `libsplatpc_runtime.so` | `gambit_runtime`, hook, VR, renderer, online, ImGui | CI, firmato ed25519 | `files/runtime/<versione>/` (interno) | **Il visore da solo** |
| **Game lib** `libGambit.so` | C++ generato dall'RPX del giocatore | Builder sul PC | copiata in `files/game/` (interno) | Builder, solo se cambia il generatore |
| **Dati** | `content/`, `meta/`, `mlc01/` (salvataggi), `settings.ini`, `vr.ini`, cache | Builder (una volta) + gioco | `/sdcard/Android/data/org.rebrewu.splatoon/files/` | — |

Il launcher carica il runtime (quello scaricato se valido, altrimenti quello di riserva nell'APK),
poi la game lib, ne controlla la compatibilità e chiama l'entry point. Il confine esiste già in
`recompiler/port/main.cpp` (`rbrew_launch` / `rbrew_runtime_abi`, sotto `RBREW_DISTRIBUTABLE_RUNTIME`).
Il vecchio target Windows `splport_host` è stato rimosso (progetto solo VR): il codice resta come base
da portare su Android, con le direzioni invertite.

### Perché non auto-aggiornare l'APK

Installare un APK dall'interno di un'app sul Quest è fragile: `PackageInstaller` si è rotto con vari
firmware (v74, v81) e Meta rimuove dallo store le app che installano altre app. Il runtime scaricato
come libreria nativa evita del tutto il problema. Un nuovo APK serve solo se cambiano Java, manifest,
SDL o il loader: in quel caso vale la stessa regola della ricompilazione ("serve il PC").

### Compatibilità (impronte)

La game lib esporta `rbrew_game_info()`:
`{ abi, revision, region, codegen_id }`. Sul Quest deve essere 288 / EUR; il launcher rifiuta il
resto con un messaggio chiaro.

- `abi`: hash calcolato **automaticamente** in CMake sugli header che il codice generato usa
  (`CPUState`, helper chiamati dal codice generato, dispatch). Mai incrementato a mano.
- `codegen_id`: hash del binario `rebrewu`/versione del generatore + contenuto dei manifest usati.
  `rebrewu` lo stampa (`rebrewu fingerprint --manifest ...`), così CI e Builder calcolano lo stesso valore.
- Il runtime dichiara quali `abi` e `codegen_id` accetta. Il launcher carica solo se combaciano;
  altrimenti usa il runtime precedente/di riserva compatibile e mostra il banner "serve il PC".

### Feed degli aggiornamenti

Asset `update.json` in ogni GitHub Release (URL base configurabile, così si può spostare su un mirror):

```json
{ "channel": "stable", "version": "1.4.0", "version_code": 10400,
  "runtime": { "url": "...", "sha256": "...", "sig": "<ed25519>", "abi": "...", "codegen_ids": ["..."] },
  "min_launcher_version_code": 10200 }
```

Il launcher (Java, prima di caricare il nativo) a ogni avvio, con timeout breve e senza bloccare:
1. Scarica `update.json`. Controlla di poter usare il runtime: `abi`/`codegen_id` compatibili con la
   game lib installata e launcher abbastanza nuovo. Se va bene, lo scarica in background.
2. Verifica sha256 e firma ed25519 (chiave pubblica nel launcher) e lo installa in modo atomico in
   `files/runtime/<ver>/`. Imposta i file in sola lettura (requisito Android 14 sul codice caricato
   dinamicamente) e lo attiva al **prossimo avvio**.
3. Se è incompatibile, scrive uno stato che il menu ImGui del runtime mostra come banner
   ("Aggiornamento disponibile, collega il visore al PC e apri SplatPC Builder").
4. **Rollback:** contatore di avvii falliti. Due crash di fila col nuovo runtime fanno tornare a
   quello precedente e lo segnano come difettoso.
5. Impostazione per disattivare il controllo (in `settings.ini`, pagina del menu).

Canali `stable`/`beta` facoltativi (asset diversi).

## Fasi

### Fase 0: prove di fattibilità sul visore (prima di tutto)
L’APK e il protocollo di prova sono descritti in [Android runtime](android-runtime.md#quest-distribution-feasibility).

Piccole build di prova via CI, provate dall'utente sul Quest 3S:
0. Hub 2D (attività di avvio a pannello) che avvia l'attività VR immersiva dello stesso package.
1. `dlopen` di una `.so` copiata in `files/` (targetSdk 34, file in sola lettura) su Horizon OS attuale.
2. `SDLActivity` con `getMainSharedObject()` che punta a una libreria fuori dall'APK
   (oppure loader nell'APK che fa `dlopen` del runtime e gli passa `SDL_main`).
3. Runtime e game lib in due `.so` separate: confronto delle prestazioni con `scripts/quest-bench.sh`
   rispetto alla build unica. Rischio: chiamate tra librerie via PLT. Se costano, passare una tabella
   di puntatori a funzione all'avvio (come `rbrew_launch`) e usare `-fvisibility=hidden`.
4. Game root su `/sdcard/Android/data/<pkg>/files`: tempi di caricamento e stutter rispetto alla
   memoria interna (FUSE). `adb push` lì con app non-debuggable.

Se il punto 1 o 3 fallisce, ripiego: APK completo firmato dal progetto senza runtime scaricabile.
Ogni aggiornamento passa allora dal PC (pulsante "Aggiorna" nel Builder).

### Fase 1: lingua del gioco e strumenti host precompilati
Con EUR + 288 obbligatori il runtime Android si compila **solo** con `RBREW_GAME_REVISION=288` e il
manifest EUR, che ha già i due hook VR (`0x0200E410`, `0x028E6D2C`). Niente lavoro sulle regioni
(i manifest USA/JPN 288 non hanno gli hook VR: restano solo desktop).
- **Lingua del gioco offline:** `main.cpp` oggi legge `language` da `settings.ini` solo online, offline
  solo da `RBREW_CONSOLE_LANGUAGE`. Leggere `console_language` da `settings.ini` anche offline
  (l'ambiente vince ancora), voce nel menu impostazioni/VR. Test nativo.
- **`rebrewu` precompilato** dalla CI per Windows, Linux e macOS, incluso nei pacchetti del Builder.
  Per la destinazione Quest l'utente non deve compilare il ricompilatore: servono solo NDK e adb.

### Fase 2: separazione Android in launcher / runtime / game lib
- Launcher con **due attività**: hub 2D di avvio (Java/Views, stile in
  `docs/quest-launcher-installer-design.md`) e attività VR. Da verificare nella Fase 0 che Horizon
  OS permetta l'avvio della VR dal pannello 2D nello stesso package.
- Nuovi target CMake: `splatpc_runtime` (SHARED), `Gambit` come game lib (SHARED, linka contro il
  runtime), `splatpc_loader` (piccolo, nell'APK).
- `rbrew_game_info()`, calcolo automatico di `abi` in CMake, `rebrewu fingerprint`.
- `SDL_main` Android (`main.cpp`): game root su storage esterno dell'app, librerie in `files/`.
  **Migrazione:** al primo avvio sposta i dati da `files/` (vecchie installazioni) alla nuova root.
- Il launcher sceglie il runtime (scaricato valido > di riserva) e controlla la compatibilità.
  Se non trova nessuna game lib mostra il messaggio "installa il gioco con SplatPC Builder".
- Aggiornare `scripts/build-android-game-apk.sh` (sviluppo) per produrre i tre pezzi. Gli script
  `quest-*.sh` che usano `run-as` vanno adattati al percorso esterno.

### Fase 3: CI di release
- `release.yml`: build del runtime Android (release, logging disattivato) e dell'APK launcher.
- `versionCode` dal tag (es. `v1.4.0` → `10400`).
- Firma APK con keystore del progetto in GitHub Secrets. Firma ed25519 del runtime con chiave in
  Secrets; la pubblica va nel launcher.
- Asset: `SplatPC-Quest-Launcher.apk`, `splatpc-runtime-android-<ver>.zip` (con header e stub per
  linkare la game lib), `update.json`.
- Varianti VR/flat: da decidere (vedi domande). Stesso package, quindi stesso runtime.

### Fase 4: updater nel visore
- Java: controllo del feed, download, verifica (sha256 + ed25519; libreria Java o implementazione
  minima), installazione atomica, contatore di rollback, file di stato.
- Runtime: banner nel menu ImGui/VR, opzione per disattivare il controllo, voce "versione".
- Test: verifica firma e confronto di compatibilità come funzioni pure, con test nativi/Java.

### Fase 5: Builder con destinazione Meta Quest
- Interfaccia, lingue e flusso: `docs/quest-launcher-installer-design.md`.
- **macOS:** job CI `macos-latest`, `.app` universale in `.dmg`, solo destinazione Quest, guida per
  Gatekeeper (niente notarizzazione all'inizio). NDK e platform-tools per macOS.
- Passo "Destinazione: PC / Meta Quest" nel wizard (`Builder/ui`). Con Quest, il passo ROM chiede
  dump base **e** update 288 (obbligatorio) e li unisce come già fa per il desktop.
- Prerequisiti scaricati in automatico con hash verificato (`Builder/prereq/userspace.go`):
  **solo NDK** (per compilare la game lib) e `platform-tools` (adb). Niente JDK né firma lato
  utente: l'APK arriva già firmato dalla CI.
- Motore (`Builder/engine`): `rebrewu recompile` (già usato per il desktop), compilazione della
  game lib con clang NDK contro il pacchetto runtime della release. Funziona su Windows e Linux:
  niente bash, percorsi host dell'NDK per OS.
- Compilazione incrementale: `rebrewu` riscrive solo i `.cpp` cambiati, così una correzione del
  generatore ricompila poco.
- Passo "Installa sul Quest":
  1. rileva il visore e gestisce `unauthorized`/`no devices` con istruzioni chiare;
  2. **migrazione dalle build di sviluppo** (firma debug diversa): salva i dati con `run-as`
     (le vecchie build sono debuggable), disinstalla e reinstalla;
  3. backup dei salvataggi sul PC;
  4. `adb install -r` del launcher se manca o è più vecchio;
  5. copia dei contenuti solo se cambiati (manifest di hash, come `scripts/integrity.py`), con
     barra di avanzamento;
  6. copia della game lib;
  7. facoltativo: cache shader del desktop (logica di `scripts/quest-push-cache.sh` in Go).
- Pulsante "Aggiorna Quest": stesso percorso, incrementale.
- Il Builder controlla anche se esiste una sua versione più recente.
- Test Go per ogni pezzo (`engine`, `prereq`, `roms`), come quelli già presenti.

### Fase 6: documentazione e canali
- README: guida Quest in pochi passi (modalità sviluppatore dall'app Meta Horizon, cavo, Builder,
  Installa) + errori comuni.
- `docs/android-runtime.md`: nuova architettura, feed, rollback, chiavi.
- Canale principale: GitHub Releases + feed `update.json` (URL configurabile/mirror).
- SideQuest facoltativo, solo per il launcher (niente asset Nintendo, nome e icona neutri).
  Nessuna parte degli aggiornamenti deve dipendere da SideQuest: un DMCA sulla scheda non deve
  bloccare gli aggiornamenti.

## Stato attuale
- Il gioco è **solo VR**. Il Builder gira su Windows, Linux e macOS e installa sul Quest.
- Il Builder usa `rebrewu` per ricompilare il dump EUR v288, crea la game lib con il NDK
  contro l’SDK del runtime e trasferisce dati e libreria al launcher via ADB.
- `--build-recompiler` costruisce solo `rebrewu` (usato da `builder-ci.yml`).
- `linux.yml` ora è "Host tests": runtime e test nativi su Linux, nessun gioco.
- Il Builder salva nome, lingua, regione e opzioni online in `settings.ini`, preservando le altre
  impostazioni. Il runtime legge la lingua anche offline.

## Decisioni prese
- Quest: solo EUR v16 + update 288.
- Installer per Windows, Linux e macOS (Mac solo Quest).
- Scelta della lingua (interfaccia e gioco); stile cartoon a inchiostro originale, vedi design plan.

## Decisioni ancora aperte (chiedere all'utente)
1. Teniamo la variante flat (finestra 2D) o solo VR (che ha già la modalità teatro)?
2. Nome e icona del launcher per release/SideQuest.
3. Gestione delle chiavi: chi conserva keystore APK e chiave ed25519 (GitHub Secrets + backup offline).

## Ordine consigliato
Fase 0 → 1 → 2 → 3 → 5 → 4 → 6. Il Builder (5) prima dell'updater (4): senza il Builder non c'è
nessuna installazione da aggiornare.
