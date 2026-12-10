# Design: the Builder and the Quest launcher

How SplatQuest looks and feels to players: the installer on the computer (SplatQuest Builder) and the launcher on the headset. This is the design direction. The colours, fonts, languages and flows below are implemented in the Builder and the launcher; the items under "Not done yet", the styling of the headset menu and the accessibility goals are not, or not fully.

## Principles

1. **Inspired, never copied.** The mood of a cartoon ink shooter: acid colours, splats, soft and slightly crooked shapes, the energy of an urban festival. **No Nintendo asset, logo, font, character or music**, and no tracing: everything is original or freely licensed. This also protects the project from takedowns and keeps the launcher and installer publishable.
2. **Three clicks and go.** Each screen has **one** large, colourful main button. Advanced options sit in a closed panel.
3. **Players' language.** No "NDK", "adb" or "RPX" in the main texts: "build tools", "your headset", "game files". Technical terms stay in details and logs.
4. **Every text translatable.** No user-facing string is written directly in the code.

## Visual identity

### Colours

Complementary "team against team" pairs on a dark background:

| Role | Colour | Use |
|---|---|---|
| Ink A | `#FF2D9B` (acid pink) | Main button, progress |
| Ink B | `#3DF56B` (lime green) | Success, "ready" |
| Accent | `#5B3DF5` (violet) | Selections, links |
| Warning | `#FFB21A` (orange) | Attention |
| Error | `#FF4B4B` | Errors |
| Background | `#14121F` | Window background |
| Surfaces | `#221E33`, border `#3A3354` 2 px | Cards |
| Text | `#F7F5FF`, secondary `#B9B2D6` | — |

Text always meets WCAG AA contrast, and colour is never the only signal: there is always an icon or text too.

### Shapes

- Cards and buttons with very rounded corners (14–18 px) and, eventually, a solid offset shadow (4 px down and right, black at 60 %) for a cartoon sticker look.
- One large main button per screen.

### Type

Both fonts are under the SIL Open Font Licence and ship inside the Builder and the launcher (`LICENSES/`):

- Titles: **Lilita One**.
- Body text: **Nunito**.

The Cafe fonts the Builder downloads (`Builder/engine/fonts.go`) are for the game, not the interface.

### Not done yet

- An original mascot (a stylised ink-drop squid, unlike any existing character) in a few poses: hello, waiting, working, celebrating, confused, wearing a headset. To be drawn in SVG or commissioned, with its licence in `LICENSES/`.
- A set of 6–8 splat shapes for backgrounds, transitions and buttons.
- An ink-filling progress bar, a splat transition between steps (300 ms) and a celebration at the end, with a **Reduce motion** option.
- A few short original sounds, off when the system asks for reduced motion.

## Languages

- **Interface:** English and Italian in the Builder (`Builder/ui/i18n/*.json`) and the launcher (`res/values-*`). Each language is one file, open to community translations. The Builder starts in the system's language and can be switched on its first page.
- **Game:** chosen separately, among the languages of the European game (`Builder/settings`), and written to `settings.ini` as `console_language`. The launcher can change it too, from the next start.

## The Builder (Windows, Linux, macOS)

Go and Fyne, with the theme, fonts and assets built into the program.

1. **Welcome.** Interface language and **Get started**. A returning player also gets **Manage the installed Quest**.
2. **Choose how to install.** **Build from your game dump**, or **Install from a ready ZIP** exported earlier.
3. **Game files.** A large drop area for the base game and update 288 folders. Each recognised folder shows a check mark. Errors say what is wrong in plain words ("Add the European update 288 to continue") and the player cannot go on without EUR v16 + 288.
4. **Game settings.** Game language, player name, online.
5. **Connect your Quest.** The state of the connection in plain words (developer mode, cable, **Allow USB debugging** in the headset), **Check connection**, and the main **Install** button. **Advanced** has the compile jobs, a clean rebuild and the migration from a developer build.
6. **Installing.** Clear phases (download the tools, recompile, copy to the headset, install), file and byte counts, an estimate of the time left, and a collapsible technical log with **Copy Logs**.
7. **Done.** "Put on your headset and open SplatQuest from Apps → Unknown Sources", the summary, save backup and restore, export, and freeing disk space.

Every error says **what happened** and **what to do**, and the troubleshooting guide is one click away in the top bar. A stack trace is never shown first.

On macOS the app is not notarised (that needs a paid Apple developer account). Gatekeeper blocks the first start until the player chooses **Open Anyway** in **System Settings → Privacy & Security**; the guides explain it.

## The Quest launcher

The launcher APK has two activities:

1. **2D panel** (`HubActivity`), the app the player opens from the library. Plain Android views, styled like the Builder: same colours and fonts.
   - Status: ready, preparing, update downloaded, rolled back, or "Update available: connect your headset and open SplatQuest Builder".
   - The large **Play** button that starts the VR activity.
   - Game language, launcher language, theater mode, automatic update checks, version.
   - Without a game library: "Install your game files from SplatQuest Builder on your computer" instead of a crash.
2. **VR activity** (`SplatoonActivity`), in its own process, which loads the runtime and the game.

The panel is plain Java inside the APK, so it works even when a downloaded runtime is broken: the player always sees a clear message, and a rollback is visible.

The settings menu in the headset should use the same colour tokens and title font (not done yet).

## Accessibility (goals)

- At least AA contrast for every text; colour never the only signal.
- Scalable interface (Fyne scale in the Builder, `sp` units in the launcher); text at least 14 px.
- Full keyboard navigation in the Builder.
