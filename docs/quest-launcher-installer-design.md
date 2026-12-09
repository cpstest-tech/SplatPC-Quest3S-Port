# Design plan: installer (SplatPC Builder) e launcher Quest in stile cartoon a inchiostro

Complemento di `docs/quest-distribution-plan.md`. Riguarda l'aspetto e l'esperienza, non la pipeline
di build.

## Principi

1. **Ispirato, mai copiato.** Atmosfera da sparatutto a inchiostro cartoon (colori acidi, schizzi,
   forme morbide e storte, energia da festival urbano). **Nessun asset, logo, font, personaggio o
   musica Nintendo** e nessun ricalco: tutto originale o con licenza libera. Serve anche a proteggere
   il progetto da DMCA e a rendere pubblicabili launcher e installer (GitHub, eventuale SideQuest).
2. **Tre clic e via.** Ogni schermata ha **un** pulsante principale grande e colorato. Le opzioni
   avanzate stanno in un pannello chiuso.
3. **Linguaggio da giocatore.** Niente "NDK", "adb" o "RPX" nei testi principali: "strumenti di
   build", "il tuo visore", "file del gioco". I termini tecnici restano nei dettagli e nei log.
4. **Multilingua dal primo giorno.** Nessuna stringa scritta direttamente nel codice.

## Identità visiva

### Colori
Coppie complementari "squadra contro squadra", su fondo scuro:

| Ruolo | Colore | Uso |
|---|---|---|
| Inchiostro A | `#FF2D9B` (rosa acido) | pulsante principale, avanzamento |
| Inchiostro B | `#3DF56B` (verde lime) | successo, "pronto" |
| Accento | `#5B3DF5` (viola) | selezioni, link |
| Avviso | `#FFB21A` (arancio) | attenzione |
| Errore | `#FF4B4B` | errori |
| Fondo | `#14121F` + texture a punti/rete | sfondo |
| Superfici | `#221E33`, bordo `#3A3354` 2 px | card |
| Testo | `#F7F5FF` / secondario `#B9B2D6` | — |

Ogni installazione sceglie a caso una **coppia di colori di squadra** (rosa/verde, arancio/blu,
giallo/viola…) per pulsanti e schizzi. È un piccolo tocco di personalità, sempre con contrasto AA.
L'attuale `Builder/ui/theme.go` (navy + turchese) viene sostituito da questi token.

### Forme
- Card e pulsanti con angoli molto arrotondati (14–18 px) e un'**ombra piena sfalsata**
  (4 px in basso a destra, nera al 60%) per l'effetto adesivo cartoon.
- Pulsante principale grande, inclinato di −2°, con bordo bianco spesso. Al clic: schiacciamento
  (scala 0.96) e piccolo schizzo che esce dai bordi.
- Bordi "a inchiostro": SVG di gocce e colature lungo il bordo superiore delle card principali.

### Tipografia (licenza OFL, incluse nei binari)
- Titoli: **Lilita One** o **Bungee** (grassetto, display, leggermente storto con rotazione −2°).
- Testo: **Nunito** o **Baloo 2** (arrotondato, leggibile).
- Alfabeti non latini: **Noto Sans** come fallback per giapponese, cinese, coreano e cirillico.
- I font Cafe scaricati da `Builder/engine/fonts.go` servono al gioco, non all'interfaccia.

### Illustrazioni e mascotte (originali)
- Mascotte originale: un **calamaro-goccia** stilizzato, testa a goccia d'inchiostro, due occhi
  grandi, nessuna somiglianza con personaggi esistenti. Pose: saluto, attesa (rimbalza), lavoro
  (con chiave inglese), festa (fine build), confuso (errore), visore in testa (Quest).
- Set di schizzi SVG (6–8 forme) per sfondi, transizioni e pulsanti.
- Da commissionare a un artista o disegnare in SVG; licenza CC-BY o di proprietà del progetto,
  annotata in `LICENSES/`.

### Movimento
- Transizione tra passi: uno schizzo che copre lo schermo e si ritira (300 ms).
- Barra di avanzamento a **riempimento d'inchiostro**: un tubo che si riempie con onda animata e
  gocce. Mostra percentuale e fase ("Ricompilo il gioco… 42%").
- Fine build: esplosione di schizzi con i colori di squadra + mascotte in posa festa.
- Opzione "Riduci animazioni" (accessibilità, e per PC deboli).

### Suoni (facoltativi, disattivabili)
Pochi effetti originali e brevi: "splat" al clic principale, "blub" a fine fase, fanfara corta a
fine installazione. Spenti di default se il sistema segnala la riduzione del movimento.

## Lingue

### Lingua dell'interfaccia (installer e launcher)
- Prima schermata dell'installer: **"Scegli la lingua"**, con bandiere non usate (le lingue non
  sono paesi): nome nativo grande ("Italiano", "English", "Español"…). Preselezionata quella del
  sistema.
- Lingue iniziali: italiano, inglese. Poi spagnolo, francese, tedesco, portoghese.
  File di traduzione JSON per lingua (Fyne `lang`/go-i18n nell'installer, `res/values-xx` nel
  launcher) aperti ai contributi della community.
- Cambiabile in qualsiasi momento dall'icona del globo in alto a destra.

### Lingua del gioco
- Il Quest richiede il **dump europeo** (EUR v16 + update 288). La lingua del gioco si sceglie
  separatamente, tra quelle del dump europeo: inglese, francese, tedesco, italiano, spagnolo,
  olandese, portoghese, russo (ID di `Builder/settings/config.go`; verificare l'elenco esatto con
  il dump).
- Preselezionata la lingua dell'interfaccia, se disponibile nel gioco.
- Va in `settings.ini` (chiave `console_language`). **Da fare nel runtime:** oggi `main.cpp` legge la
  lingua da `settings.ini` solo in modalità online, offline solo da `RBREW_CONSOLE_LANGUAGE`.
  Il runtime deve leggere `console_language` anche offline. La voce va aggiunta anche nel menu
  impostazioni del visore e del launcher (effetto al prossimo avvio).

## Installer: SplatPC Builder (Windows, Linux, macOS)

Resta in Go + Fyne, che funziona sui tre sistemi. Tema, font e asset sono incorporati nel binario.

### Flusso
1. **Ciao!** Mascotte che saluta, scelta della lingua, pulsante "Iniziamo".
2. **Dove vuoi giocare?** Due card grandi illustrate: **PC** e **Meta Quest**. Su macOS si vede
   solo Quest (nessun port desktop per Mac).
3. **I tuoi file del gioco.** Area grande "Trascina qui le cartelle": dump base e update 288.
   Ogni cartella riconosciuta diventa un **adesivo** con spunta verde ("Gioco base EUR v16 ✓",
   "Aggiornamento 288 ✓"). Errori in linguaggio semplice, con la mascotte confusa:
   "Questa è la versione americana: per il Quest serve quella europea." / "Manca l'aggiornamento
   288". Per il Quest non si va avanti senza EUR + 288.
4. **Lingua del gioco e qualche scelta.** Lingua del gioco, nome giocatore, server online. Il resto
   sta in "Avanzate".
5. **Collega il visore** (solo Quest). Guida illustrata in 3 card che si spuntano da sole man mano
   che l'installer rileva lo stato:
   - modalità sviluppatore attiva (con link alla guida dell'app Meta Horizon);
   - cavo collegato e visore acceso (`adb devices` vede il visore);
   - "Consenti debug USB" accettato nel visore (stato `unauthorized` → animazione che indica di
     guardare dentro il visore).
6. **Si parte!** Pulsante enorme "Installa". Barra a inchiostro con fasi chiare: scarico gli
   strumenti → ricompilo il gioco → copio i file sul visore → installo l'app. Tempo stimato e
   "puoi lasciarmi lavorare". Il log tecnico sta in un pannello richiudibile.
7. **Fatto!** Festa di schizzi, "Metti il visore e cerca SplatPC in App > Origini sconosciute",
   pulsanti "Apri cartella" / "Gioca" (PC).

### Ritorni successivi
La schermata iniziale riconosce un'installazione esistente e mostra una **card stato**: versione
installata, versione disponibile e un pulsante principale contestuale ("Aggiorna il Quest",
"Tutto aggiornato ✓", "Ricostruisci il gioco"). "Backup salvataggi" e "Ripristina" sono pulsanti
secondari.

### Errori
Ogni errore mostra **cosa è successo**, **cosa fare** e un pulsante **"Copia rapporto"** che mette
negli appunti versione, sistema operativo e log, pronto per GitHub/Discord. Mai uno stack trace in
primo piano.

### macOS (solo destinazione Quest)
- La Fyne gira su Mac. NDK e platform-tools esistono per macOS (binari universali / Apple Silicon).
- `rebrewu` (ricompilatore host) viene **distribuito precompilato** dalla CI per Windows, Linux e
  macOS nei pacchetti del Builder. Così nessun sistema deve compilare il ricompilatore, e l'utente
  non deve installare CMake o un compilatore host. Vale anche per Windows/Linux con destinazione Quest.
- Build CI su `macos-latest`: `.app` universale dentro un `.dmg`.
- Firma Apple: senza account sviluppatore (99 $/anno) l'app non è notarizzata. Gatekeeper la blocca
  al primo avvio, finché l'utente non fa tasto destro → Apri, oppure Impostazioni → Privacy →
  "Apri comunque". La guida lo mostra con immagini. La notarizzazione si aggiunge dopo, se c'è
  un account.
- Se qualcosa su Mac si complica (permessi USB, quarantena dei binari scaricati: rimuovere
  l'attributo `com.apple.quarantine` dai tool estratti), il Mac resta "beta" senza bloccare
  Windows/Linux.

## Launcher Quest

Il launcher APK ha **due attività**:

1. **Hub 2D** (finestra pannello di Horizon OS, attività di avvio). È l'app che il giocatore apre
   dalla libreria. Viste Android semplici con risorse compilate da `aapt2`; non serve Gradle.
   Il resto della build APK è già manuale. Stile identico all'installer: stessi colori, font e
   mascotte.
   - **Hero** con illustrazione, titolo e pulsante enorme **"GIOCA"** che avvia l'attività VR.
   - **Card aggiornamenti:** "Aggiornato ✓" / "Scarico l'aggiornamento… 63%" (barra a inchiostro)
     / "Aggiornamento disponibile: collega il visore al PC e apri SplatPC Builder" (con la mascotte
     col visore e un QR code verso la guida).
   - **Lingua del gioco** e **lingua dell'interfaccia**.
   - **Modalità:** Prima persona / Teatro (scrive `vr.ini`).
   - **Novità della versione** (dal changelog in `update.json`).
   - Piccole voci: controllo automatico aggiornamenti on/off, versione, crediti e licenze.
   - Se manca la game lib: schermata "Il gioco non è ancora installato. Usa SplatPC Builder sul PC"
     invece di un crash.
2. **Attività VR** (l'attuale `SplatoonActivity`), che carica runtime e game lib.

L'hub funziona anche se il runtime scaricato è rotto: è Java puro nell'APK. Così il giocatore vede
sempre un messaggio chiaro e il rollback è visibile ("Sono tornato alla versione precedente").

**Da verificare nella Fase 0:** in Horizon OS, un'app con attività di avvio 2D che apre un'attività
immersiva VR nello stesso package (categoria VR solo sull'attività VR, `AndroidManifest.vr.xml`).

### Dentro il visore
- Schermata di caricamento VR: logo SplatPC e schizzi animati nel pannello (runtime, ImGui),
  invece del nero.
- Il menu ImGui del visore (`render_vr_menu`) riprende i token di colore e il font titoli,
  per coerenza con hub e installer.

## Accessibilità
- Contrasto almeno AA su tutti i testi. I colori di squadra non sono mai l'unico segnale: ci sono
  sempre anche icona e testo.
- "Riduci animazioni" e "Suoni" disattivabili.
- Interfaccia scalabile (Fyne scale / `sp` su Android). Testo minimo 14 px.
- Navigazione completa da tastiera nell'installer.

## Implementazione (ordine)
1. **Token e asset:** colori, font OFL, SVG schizzi, mascotte (bozza → finale), in
   `Builder/ui/assets/` e `recompiler/port/android/game/res/`. Licenze in `LICENSES/`.
2. **i18n installer:** estrarre le stringhe attuali in `Builder/ui/i18n/{it,en}.json`, passo lingua,
   test che verifica che ogni chiave esista in ogni lingua.
3. **Nuovo tema Fyne** + widget personalizzati: pulsante principale inclinato con ombra, card
   adesivo, barra a inchiostro, area di trascinamento. Test di rendering con `fyne/test`.
4. **Flusso installer** (passi 1–7 + card stato), insieme alla Fase 5 del piano di distribuzione.
5. **Lingua del gioco offline** nel runtime (`console_language` letto anche offline) + voce di menu.
6. **Hub 2D del launcher**, insieme alle Fasi 2 e 4 del piano di distribuzione.
7. **macOS:** job CI, `.dmg`, guida Gatekeeper.
8. Rifiniture: suoni, transizioni, schermata di caricamento VR.

## Decisioni aperte
1. Mascotte: disegnata da un artista della community o fatta da noi in SVG?
2. Nome visibile dell'app nel visore ("SplatPC"? altro nome neutro per SideQuest).
3. Lingue dell'interfaccia oltre a italiano e inglese al lancio.
