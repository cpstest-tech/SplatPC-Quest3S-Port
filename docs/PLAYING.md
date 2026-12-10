# Controls and settings

SplatQuest has two ways to play: **first person** (the default), where your head is the camera, and **theater mode**, where the game runs on a big virtual screen. Switch between them in the launcher (**Theater mode**, from the next start) or on the **VR** page of the settings menu.

## The launcher

Starting **SplatQuest** from **Apps → Unknown Sources** opens the launcher panel. It shows whether the game is installed and up to date, and has:

- **Play**, which starts the game in VR;
- **Game language** and **Launcher language** (the game language applies from the next start);
- **Theater mode** (from the next start);
- **Check for updates automatically**, for the signed runtime updates.

When the launcher says an update needs your computer, open the latest SplatQuest Builder and choose **Update Quest** (see [Updating](INSTALL.md#updating)).

## First person

| Controller | Game |
|---|---|
| Weapon-hand trigger | Fire (ZR), or touch the wrist map |
| Off-hand trigger, or crouch | Squid form (ZL) |
| Off-hand grip (throw gesture), weapon-hand grip | Sub weapon (R) |
| Weapon-hand stick | Turn (30° snaps by default) |
| Weapon-hand stick click | Special (R3) |
| Off-hand stick, its click | Move, L3 |
| A, B, X, Y | A, B, X, Y. Hold Y to re-centre the view |
| A real jump | Jump (B) |
| Left menu button (tap) | + |
| Left menu button (hold) | Settings menu |
| Both stick clicks together | GamePad panel |

The right hand holds the weapon unless **Left-handed** is on.

- **Aiming.** Point the weapon hand. The white dot shows where the game aims. Shots, ink and range follow the game's own rules.
- **Squid form.** Crouch a little (a slight knee bend is enough) or hold the off-hand trigger. Stand up to return. The standing height follows your head, so there is nothing to calibrate; hold Y to re-centre.
- **Jumping.** Jump for real, or press B. Rising slowly onto your toes does not count. Turn real jumps off with **Jump when you jump** on the VR page.
- **Weapons.** Choose the weapon class on the VR page. *Shooter*: the trigger. *Roller* and *brush*: the trigger, or lower the hand to roll and swing it to flick. *Charger* and *splatling*: hold the trigger to charge and release it to fire.
- **Bombs.** Hold the off-hand grip: a bomb appears. Release it with a throwing motion to throw along the hand's motion, or without one to throw where the hand points.
- **Wrist map.** Turn the inside of your off-hand wrist towards your eyes to see the GamePad map. A trigger press that starts on the map touches the GamePad, for example to super jump to a teammate.
- **Ink and special.** A small gauge on the back of the weapon-hand wrist shows the ink level: white, amber below 30 %, red below 10 %. The game learns where the ink tank and the special gauge are during your first minutes of play.
- **Vibration.** Shots, charging, squid form, bombs, map touches, low ink and a ready special vibrate.
- **Buttons only.** Turn off **Gestures** on the VR page to play without crouching, jumping, swings and throws.

Not done yet: stereo depth (both eyes see the same image), the character's arms following the controllers, per-weapon special gestures, and vibration for enemy hits.

## Theater mode

The game appears on a screen in front of you, and the controllers work like the GamePad:

| Controller | GamePad |
|---|---|
| A, B (right), X, Y (left) | A, B, X, Y |
| Left and right trigger | ZL, ZR |
| Left and right grip | L, R |
| Thumbsticks and their clicks | Sticks, L3 and R3 |
| Left menu button | + |

The screen size and distance are on the VR page.

## The settings menu

Hold the left menu button (≡) for about half a second to open or close the menu. It appears where you are looking. Point at it with either hand: the trigger clicks and the stick scrolls. While it is open the game gets no buttons, but you can still look around.

Click both sticks together to open the **GamePad panel**, the GamePad screen in front of you. Point and pull the trigger to touch it.

The **VR** page has the headset options. Changes apply at once and are kept on the headset in `vr.ini`.

| Option | Default | What it does |
|---|---|---|
| Theater mode | off | Big virtual screen instead of first person (next start) |
| Field of view | 95° | The game camera's field of view |
| Square view | on | A square render target that matches the lenses better |
| Spatial upscaling | on | Scales and sharpens the image for the headset |
| Smooth jagged edges | on | Softens jagged edges |
| HUD follows your head smoothly | on | Draws the HUD at the display rate instead of the game's |
| Texture filtering | 1 (as the game asks) | Sharper textures at an angle; 4x costs about 3–5 % |
| Your eye height | 1.6 m | Where the view sits above the ground |
| Snap turn / smooth speed | 30° / 120°/s | 0 for smooth turning |
| Lean distance | 0.4 m | How far the head can move from the play centre |
| Squid distance from walls | 0.4 m | Keeps the squid view out of walls |
| Aim speed, smoothing, stick deadzone | 0.85, 1.5 Hz, 0.12 | Aiming feel |
| Gestures, left-handed, weapon | on, off, shooter | See above |
| Refresh rate | 120 Hz | Display refresh rate |
| Maximum clocks | on | Runs the headset's CPU and GPU at their boost level |
| Theater screen width / distance | 2.4 m / 2.2 m | Theater mode screen |

The **Display** page has the render resolution (540p or 720p, after a restart) and the frame rate target. Higher settings cost frame rate.

## Online play

Open **Online Account** in the menu, type a name with the on-screen keyboard (point and pull the trigger) and choose **Connect & Save Tokens**. The **Friends** page shows who is online. See [Online play](ONLINE.md) for the server, privacy and the rules.

## Performance

Measured on a Quest 3S at 720p and 120 Hz, the plaza runs at about 36 FPS and Octo Valley levels at close to 60 FPS. The first time a new effect appears, the game can pause briefly while its shaders compile. The project is working on both; [the performance log](perf-log.md) records every measured change. If the game stutters, lower the render resolution on the Display page.
