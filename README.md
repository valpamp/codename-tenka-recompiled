# Codename: Tenka — Recompiled

**Codename: Tenka** (Psygnosis, 1997; *Lifeforce Tenka* in Europe), the
PlayStation first-person shooter, as a native Windows and Linux game that plays
like a modern FPS: mouselook, 60 fps, widescreen, high resolutions, almost no
loading, and solid 3D without the wobbling polygons of the original hardware.

It is a small personal project built with
[PSXRecomp](https://github.com/RetroPortingToolKit/psxrecomp), which translates
the game's original PlayStation code into a native program. Levels, enemies and
story are the original ones.

**No game data is included.** You need your own copy of the game (see below).

> **Version 0.2.1** adds a Linux version (experimental). Features marked **new**
> came with 0.2.0.

[![A line sweeps across three scenes, changing them from the original PlayStation look to sharp widescreen](docs/screenshots/00-comparison.webp)](https://valpamp.github.io/codename-tenka-recompiled/)

**[Drag the slider yourself](https://valpamp.github.io/codename-tenka-recompiled/)**:
eight scenes, each the same moment with the *PlayStation* and the *Enhanced*
[preset](#presets). Both sides are this port, not a recording of a real console.

| | |
|---|---|
| ![A control room, with rows of lights and a sealed hatch](docs/screenshots/01-control-room.jpg) | ![A corridor lit in purple](docs/screenshots/02-purple-corridor.jpg) |
| ![A floating machine attacks in a red-floored corridor](docs/screenshots/03-red-corridor.jpg) | ![A brick hall with stacked metal crates](docs/screenshots/04-brick-hall.jpg) |

*Enhanced preset: widescreen 16:9, 4× internal resolution, precise geometry on.*

## What's better than on the PlayStation

| | PlayStation | This version |
|---|---|---|
| Aiming | D-pad, with aim assist | Mouse, no aim assist |
| Frame rate | 30 fps, 20 in busy rooms | Steady 30 (**new**), or 60 as an option (**new**) |
| Loading a level | 7–8 seconds | Under 1 second (**new**) |
| Picture | 4:3, low resolution | 16:9 or 21:9, up to your screen's resolution |
| 3D graphics | Wobbling polygons, warping textures | Steady polygons, straight textures |
| Rooms seen from a distance or through doors | Walls, floors or whole rooms can be black | Drawn in full (**new**) |
| Choosing a level | Not offered in the main menu | Level select in the main menu (**new**) |

*Frame rate and loading were measured on the development PC, the frame rate in a
room full of enemies at the end of the first level.*

**Missing walls and floors, fixed (new).** The original game can only draw a
limited number of wall and floor pieces at a time and skips the rest, which
leaves black holes, often behind an open door. It also relies on a hand-made
list of the rooms visible from each room, and some lists miss a room, which
leaves a black hole at the end of a long corridor. Both are fixed, and so are
some wall textures that bend and shift as you move.

| Original | Fixed |
|---|---|
| ![A doorway with a black floor behind it and most of the ceiling missing](docs/screenshots/05-doorway-original.jpg) | ![The same doorway with the floor and ceiling visible](docs/screenshots/06-doorway-fixed.jpg) |

**Level select and the developers' own cheats (new).** Start any of the 28
levels from the main menu. The pause menu can also show two entries the
developers left hidden in the game: *Level Warp* and *All Weapons*.

| | |
|---|---|
| ![The main menu with a level name to choose](docs/screenshots/07-level-select.png) | ![The pause menu with Level Warp and All Weapons](docs/screenshots/08-pause-menu.png) |

**Two unreleased levels (new, experimental).** *Airduct A* and *Temple* were
cut before release: the PlayStation disc still has their textures, but their
map files are empty. The 1997 PC version still has the maps. If you own that
version, you can walk through both levels here: see
[The unreleased levels](#the-unreleased-levels).

| Airduct A | Temple |
|---|---|
| ![A ventilation shaft ending in a large spinning fan](docs/screenshots/11-airduct-a-fan.jpg) | ![Golden, organic-looking walls opening onto a large hall](docs/screenshots/12-temple-hall.jpg) |
| ![A worn green ventilation corridor](docs/screenshots/10-airduct-a-corridor.jpg) | ![A ruined street with brick walls and red doors](docs/screenshots/13-temple-street.jpg) |

This port is not perfect: see [Known issues](#known-issues) and
[TODO.md](TODO.md).

---

## What you need

- **Your own disc image of Codename: Tenka, USA version, Rev 1** (SCUS-94409),
  as a `.cue` file with its `.bin` tracks (all 15). Other versions, such as the
  European *Lifeforce Tenka*, the first USA pressing (before Rev 1), or the
  1997 Windows version, are not supported. The game checks the disc and refuses other
  versions.
- Windows 10 or 11, 64-bit; or 64-bit Linux (x86-64) from 2022 or later (glibc
  2.35), for example Ubuntu 22.04 or Linux Mint 21. Linux support is experimental.
- A graphics card with OpenGL support.
- No PlayStation BIOS is needed: the open-source OpenBIOS is included.

## Getting started

On Linux, follow [Linux](#linux) for steps 1 and 2, then continue with step 3.

1. Download `Codename-Tenka-Recompiled-v<version>-windows-x64.zip` from the
   [Releases page](https://github.com/valpamp/codename-tenka-recompiled/releases)
   and unpack it into a folder of its own (Windows' *Extract All* does this).
   Your settings and saves are kept in that folder. It can also be installed
   through [RecompLauncher](https://recomplauncher.com), which sets up the disc
   for you.
2. Run `Codename_-_Tenka__USA___Rev_1_.exe`. The launcher opens.
3. Choose your disc's `.cue` file when asked.
4. Optionally pick a higher *Internal resolution* under **Settings →
   Display**, for example 1440p. Everything else is set up already:
   widescreen, the modern controls, and the graphics settings that remove the
   wobbling polygons and swimming textures.
   The game fills the screen; to play in a window, set *Fullscreen* to **Off**
   there and pick a *Window size*.
5. Optionally pick a [preset](#presets): the original PlayStation look, or
   everything on.
6. Press Play. Click inside the game window to capture the mouse.

If you change the PGXP settings: keep *PGXP vertex correction*,
*Perspective-correct textures*, *PGXP CPU propagation* and *PGXP color
correction* on. Leave *PGXP depth buffer* off (the floor can show through your
gun) and *PGXP precise culling* off (parts of the hand can vanish).

In the game's own Options menu, keep the controller configuration on
**DEFAULT** (the keyboard strafing relies on it), and leave the game's own
**WIDESCREEN** option off (it only adds black bars).

### Linux

1. Download `Codename-Tenka-Recompiled-v<version>-linux-x64.tar.gz` from the
   [Releases page](https://github.com/valpamp/codename-tenka-recompiled/releases)
   and unpack it into a folder of its own, somewhere you can write to.
2. Double-click `Codename_-_Tenka__USA___Rev_1_`, or run it in a terminal opened
   in that folder:
   ```
   ./Codename_-_Tenka__USA___Rev_1_
   ```

It has been tested on Pop!_OS with an Nvidia card and on Linux Mint with an AMD
card. RecompLauncher installs the Windows version only.

### Upgrading

**From 0.2.0:** unpack the new version over the old folder. Saves, save states,
settings and keys are kept.

**From 0.1.1:** unpack the new version over the old folder. Your
memory-card saves and settings are kept. If you never changed the keys, you get
the new menu keys (*Escape* and the arrows) automatically. If you did, your keys
stay as they are, and you can add the new ones on the launcher's Controls page.
Save states from 0.1.1 do not load.

## Controls

Keyboard and mouse (change them on the launcher's Controls page):

| Action | Keys |
|---|---|
| Look and turn | Mouse |
| Move forward / back | W / S (or Up / Down) |
| Strafe left / right, and change a setting in menus | A / D (or Left / Right: **new**) |
| Fire, and confirm in menus | Left mouse button or E |
| Jump | Space |
| Crouch / slide | Left Ctrl or C |
| Run | Left Shift |
| HUD; hold for the weapon and item panel | Right mouse button or Q |
| Look up / down with the keyboard | Page Up / Page Down |
| Pause | Enter |
| Select | Tab |
| Go back in menus, close the pause menu (**new**) | Escape |
| Release the mouse while playing | Escape (click the window to capture it again) |

If you played 0.1.0 without changing its keys, this version switches you to
the keys above. The same goes for the new menu keys if you played 0.1.1. Keys
you changed yourself are kept.

Turning is done with the mouse. To turn with the keyboard too, bind the
PlayStation's Left and Right buttons to keys of your choice on the Controls page.

**Shield and health.** The blue bar is your shield, the orange one your health.
Damage uses up the shield first. Shield pickups refill it; nothing is known to
refill your health during a level.

**Using items.** There is no separate "use" key. When you need to use an item,
for example inserting a cube into a console, the game plays an alarm-like
beep. Hold **Q** (or the right mouse button) to open the weapon and item
panel, choose the item, and use it with the fire button.

**Gamepads** work with the original PlayStation layout (d-pad to move and
turn). There is no analogue-stick aiming yet, and gamepad play has not been
tested.

## Presets

**Mods → Preset** in the launcher changes the picture and performance options
in one go (**new**):

| | PlayStation | Enhanced |
|---|---|---|
| Internal resolution | Original | High (4x; a higher one you chose is kept) |
| Dithering and texture filtering | Original look | Smooth |
| Geometry fixes, missing walls and floors | Off | On |
| Widescreen | Off (4:3) | On |
| Frame rate | Original 30 fps | 60 fps (experimental, needs a fast PC) |
| Loading screens | Original speed | Fast |
| Level select, cheats in the pause menu | Off | On |

![The same doorway with the PlayStation preset (left) and the Enhanced preset (right)](docs/screenshots/09-presets.jpg)

*The same moment with the PlayStation preset (left) and the Enhanced preset
(right). [Compare more scenes with a slider](https://valpamp.github.io/codename-tenka-recompiled/).*

A new installation starts like *Enhanced*, but at 30 fps and without cheats. The menu then shows
*Custom*, as it does whenever your options match neither preset. Presets leave
the controls, movie and logo skipping, sound and full-screen setting as you have
them, and you can still change every option afterwards.

The *Faithful* and *Best* buttons under **Settings → Display** come with the
launcher. They only change the picture settings, not widescreen, 60 fps or the
other Tenka options, so use the presets above instead.

## All options

All of these are in the launcher under **Mods → Tenka Enhancements**, and each
can be switched off.

### Controls

| Option | Default | What it does |
|---|---|---|
| Mouselook | On | Aim and turn with the mouse. Settings: sensitivity, vertical/horizontal ratio, invert vertical look. |
| WASD strafing | On | A and D strafe while the mouse turns. |
| Even strafe speed | On | The original strafe starts with a sudden double-speed burst. Strafing now accelerates and moves like walking forward. |
| Normalize diagonal speed | Off | Moving diagonally is faster than straight, as in the original. Turn this on to make it the same speed. |
| Disable aim assist | On | The original pulls your aim up or down onto a locked target. With a mouse, that makes the game far too easy and drags your aim off the head. Target lock-on and its box still appear. If a fast-moving target seems impossible to hit, try switching this option off. |

### Performance

| Option | Default | What it does |
|---|---|---|
| 60 fps (**new**, experimental) | Off | Gameplay at 60 fps with the original game speed. Enemies still move in 30 fps steps. Needs a fast PC: if the sound breaks up or everything slows down, check that *Settings → Display → Render thread* is on (the default), or turn this off. |
| Steady 30 fps (CPU boost) (**new**) | Off | Extra processor speed for the emulated PlayStation, in case rooms with several enemies still drop below 30 fps. Not needed together with 60 fps. |

### Graphics

| Option | Default | What it does |
|---|---|---|
| Widescreen | On | Shows more of the world at the sides instead of stretching the picture. 16:9 (default), 21:9 or fit to window. Menus and movies stay 4:3. |
| Precise near geometry | On | Fixes kinks, cracks and swimming textures on walls and floors close to you. Works with the PGXP settings, which are on by default. |
| Fix missing walls and floors (**new**) | On | Draws walls, floors and distant rooms that the original leaves black, and straightens wall textures that bend as you move. |

### Quality of life

| Option | Default | What it does |
|---|---|---|
| Fast loading screens (**new**) | On | Loads as fast as your PC allows. Also removes the one-second freeze before the main menu's options slide in: the game was waiting for the memory card, on the console too. Movies, music and gameplay keep their normal speed. |
| Reliable enemy attack sound (**new**) | On | In the original, the spiked enemies often attack without a sound. Now you hear them. |
| Skip FMVs | Off | Skips the publisher logos and the opening movie (intro only), or every movie. |
| Skip the Tenka logo (**new**) | Off | Skips the logo and copyright screen after the first loading screen. |

### Cheats

| Option | Default | What it does |
|---|---|---|
| Level select in the main menu (**new**) | Off | Choose a level with left and right, then confirm. You start with the equipment of a new game, so later levels are hard without *All Weapons*. |
| Cheats in the pause menu (**new**) | Off | Shows the hidden *Level Warp* and *All Weapons* entries. A warp restores full health and shield; you keep your weapons. |

In the game's menus, the mouse wheel moves the selection and a direction held
down repeats. On *Level select* in the main menu, the wheel changes the level.

### The unreleased levels

The maps are not included in this project: you need your own copy of the 1997
PC version (*Lifeforce Tenka* / *Codename: Tenka*).

1. Create a folder called `cutlevels` next to the game's program.
2. Copy `AIRA.BIN` and `TEMPLE.BIN` into it, from the `data` folder of the PC
   version.
3. Turn on *Level select in the main menu*. *AIRDUCT A* and *TEMPLE* come after
   *COLD STORAGE B*, and also in the pause menu's *Level Warp* if *Cheats in the
pause menu* is on.

They are places to explore, not finished levels: there are no enemies, pickups
or working exits, and some ceilings are missing. To leave, use *Quit Game* in
the pause menu. Do not save to the memory card there: it is untested.

## Save states and saves

- **F5** quick save, **Shift+F5** quick load, **F7** save-state menu (12
  slots), **F8** rewind.
- **F** shows a frame-rate counter.
- The game's own memory-card saves work as on the PlayStation and are kept
  between versions.
- Nothing about your sessions is recorded unless you ask for it. **Mods →
  Diagnostics** has two optional recorders, both off by default: *Input
  Recording* (inputs, memory-card copies and timing data in
  `saves/diagnostics`, useful for bug reports) and *Playable Replays*
  (`saves/replays`). Version 0.1.0 had both on; you can delete those two
  folders.
- **Save states may not carry over to a new version** of this project: a new
  version can refuse to load them. Use the game's own saves for anything you
  want to keep.

## Known issues

- **60 fps is experimental:** most of the game has been played without problems,
  but a few levels in the middle have not been checked. Turning with
  the keyboard or a gamepad is about 20 % slower than at 30 fps (the mouse is not
  affected).
- **Stutters:** the game may still stutter occasionally.
- **Widescreen:** some objects at the edges of the screen may appear late. The
  HUD stays in its original 4:3 position.
- An ammo pickup at your feet can flicker against your hand.
- **Linux is experimental:** tested on two PCs only (see [Linux](#linux)). After a
  long stutter, the view can jump if you were moving the mouse.
- With *Mouselook* switched off, Alt+Enter (full screen) can still pause the game
  now and then.

Bug reports are welcome. Please include the version, what you did, a
screenshot or clip, and, if you can, a save state (F7) from just before the
problem.

## Building from source

You need git, the PSXRecomp toolchain (see its *Getting started* guide) and
your own disc image. The framework (`psxrecomp/`) and the launcher
(`recomp-ui/`) are git submodules, pinned to the versions this project was
built with. The framework needs this project's local changes applied:

```
git clone --recursive <this repository>
cd <repository folder>
git -C psxrecomp apply ../patches/psxrecomp-local.patch
python psxrecomp/tools/title.py build --project-root . --mode release \
    --cmake-arg=-DPSXRECOMP_BIOS_STEMS=OpenBIOS \
    --cmake-arg=-DPSX_RELEASE_CHANNEL=public
python -I packaging/make_release.py .
```

The package also needs the game code that loads from the disc during play,
compiled for this build, in `build/release/cache/`. The recipe is
`aot/overlays.json`, used with `psxrecomp/tools/aot_overlay_pipeline.py release`.
Without it that code is interpreted and busy rooms drop to 20 fps.

The last command packages the build in `dist/`: a zip on Windows, a `.tar.gz` on
Linux. A Linux program only starts on systems as new as the one it was built on,
so build on an old one; the script prints the glibc version it needs. It is used
instead of the framework's `package_title_release.py`, which always compiles Sony's retail
BIOS into the program; this project ships the open-source OpenBIOS only.

For the Linux package, `packaging/linux/make_package.sh` does all of this after
the `git apply` step, inside an Ubuntu 22.04 container. It needs Podman and your
disc image in `disc/`.

Put your disc image (the `.cue` and its `.bin` tracks) in `disc/`; that folder
is never committed.

`--mode debug` builds a diagnostic version with a local debug server. It runs
much slower.

Where things are:

- `src/tenka_mouselook.c`: all the game-specific code (controls, aim assist,
  FMV skip, geometry fixes, widescreen, 60 fps, fast loading, level select).
- `mods/preloaded/packages/scus-94409.controls/`: the options shown in the
  launcher.
- `game.toml` and `title.toml`: game and build configuration.
- `patches/psxrecomp-local.patch`: changes to the framework itself.
- `packaging/make_release.py`: builds the release package.
- `packaging/linux/`: builds the Linux package in a container.
- `docs/PROJECT_NOTES.md`: how each feature works, with the game addresses
  involved and what was tried.
- `docs/index.html`: the comparison page with the sliders.
- `TODO.md`: open work, for anyone who wants to help.

## Credits and legal

- Codename: Tenka © 1997 Psygnosis. This project is not affiliated with or
  endorsed by Sony Interactive Entertainment or the rights holders of the
  game. The program is the game's own code translated for Windows and Linux; levels,
  graphics, sound and movies are not included: you must own the game.
- The window and desktop icon is the emblem from the original 1997 Windows
  release of the game.
- This project's own code is released under the
  [PolyForm Noncommercial License 1.0.0](LICENSE), like PSXRecomp and its other
  game projects: free for any noncommercial use, never for sale.
- [PSXRecomp](https://github.com/RetroPortingToolKit/psxrecomp) by mstan and
  the RetroPortingToolkit team, under the same licence plus the additional
  permissions in its
  [PERMISSIONS.md](https://github.com/RetroPortingToolKit/psxrecomp/blob/master/PERMISSIONS.md)
  (donations and advertising are allowed; payment for access is not).
- OpenBIOS is included as the PlayStation BIOS.
- The PGXP technique for precise PlayStation geometry was created by iCatButler.
- Inspired by
  [G-Police Recommissioned](https://github.com/CynicMimic/gpolice-recommissioned).
