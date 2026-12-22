# Codename: Tenka — Recompiled

A small personal project to bring **Codename: Tenka** (Psygnosis, 1997;
*Lifeforce Tenka* in Europe), the PlayStation first-person shooter, up to date
with modern FPS standards: mouselook with full keyboard and mouse controls, no
aim assist, widescreen, high resolutions, and steady 3D graphics without the
wobbling, warping polygons of the original hardware.

It is a native PC version built with
[PSXRecomp](https://github.com/RetroPortingToolKit/psxrecomp), which
translates the game's original PlayStation code into a native program. The
game itself is unchanged: same levels, enemies and story.

**No game data is included.** You need your own copy of the game (see below).

**An honest note:** this port is not perfect. There are stutters, busy rooms
still drop to 20 fps as they did on the PlayStation, and the game would benefit
from more work (see [Known issues](#known-issues) and [TODO.md](TODO.md)). But
even with its limitations, it is probably the best way to play Codename: Tenka
today.

Version 0.1.1.

| | |
|---|---|
| ![A blue-lit corridor in widescreen](docs/screenshots/01-corridor.png) | ![A storage room with a green canister](docs/screenshots/02-storage-room.png) |
| ![Living quarters with red curtains and a wall screen](docs/screenshots/03-quarters.png) | ![A wood-panelled hallway](docs/screenshots/04-hallway.png) |

*Widescreen 16:9, 4× internal resolution, precise geometry on.*

---

## What you need

- **Your own disc image of Codename: Tenka, USA version, Rev 1** (SCUS-94409),
  as a `.cue` file with its `.bin` tracks (all 15). Other versions, such as the
  European *Lifeforce Tenka*, the first USA pressing (before Rev 1), or the
  1997 Windows version, are not supported. The game checks the disc and refuses other
  versions.
- Windows 10 or 11, 64-bit.
- A graphics card with OpenGL support.
- No PlayStation BIOS is needed: the open-source OpenBIOS is included.

## Getting started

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
5. Press Play. Click inside the game window to capture the mouse.

If you change the PGXP settings: keep *PGXP vertex correction*,
*Perspective-correct textures*, *PGXP CPU propagation* and *PGXP color
correction* on. Leave *PGXP depth buffer* off (the floor can show through your
gun) and *PGXP precise culling* off (parts of the hand can vanish).

In the game's own Options menu, keep the controller configuration on
**DEFAULT** (the keyboard strafing relies on it), and leave the game's own
**WIDESCREEN** option off (it only adds black bars).

## Controls

Keyboard and mouse (change them on the launcher's Controls page):

| Action | Keys |
|---|---|
| Look and turn | Mouse |
| Move forward / back | W / S (or Up / Down) |
| Strafe left / right | A / D |
| Fire, and confirm in menus | Left mouse button or E |
| Jump | Space |
| Crouch / slide | Left Ctrl or C |
| Run | Left Shift |
| HUD; hold for the weapon and item panel | Right mouse button or Q |
| Look up / down with the keyboard | Page Up / Page Down |
| Pause | Enter |
| Select | Tab |
| Release the mouse | Escape (click the window to capture it again) |

If you played 0.1.0 without changing its keys, this version switches you to
the keys above; keys you changed yourself are kept.

Turning is done with the mouse. To turn with the keyboard too, bind Left and
Right on the Controls page.

**Using items.** There is no separate "use" key. When you need to use an item,
for example inserting a cube into a console, the game plays an alarm-like
beep. Hold **Q** (or the right mouse button) to open the weapon and item
panel, choose the item, and use it with the fire button.

**Gamepads** work with the original PlayStation layout (d-pad to move and
turn). There is no analogue-stick aiming yet, and gamepad play has not been
tested.

## Enhancements

All of these are in the launcher under **Mods → Tenka Enhancements**, and each
can be switched off.

| Option | Default | What it does |
|---|---|---|
| Mouselook | On | Aim and turn with the mouse. Settings: sensitivity, vertical/horizontal ratio, invert vertical look. |
| WASD strafing | On | A and D strafe while the mouse turns. |
| Even strafe speed | On | The original strafe starts with a sudden double-speed burst. Strafing now accelerates and moves like walking forward. |
| Normalize diagonal speed | Off | Moving diagonally is faster than straight, as in the original. Turn this on to make it the same speed. |
| Disable aim assist | On | The original pulls your aim up or down onto a locked target. That suits a PlayStation pad, but with a mouse it makes the game far too easy and keeps dragging your aim off the head, so headshots are hard to land. Target lock-on and its box still appear. If a fast-moving target seems impossible to hit, try switching this option off. |
| Skip FMVs | Off | Skips the publisher logos and the opening movie (intro only), or every movie. |
| Precise near geometry | On | Fixes kinks, cracks and swimming textures on walls and floors close to you, and the warping floor texture at the bottom of the screen. Works with the PGXP settings, which are on by default. |
| Widescreen | On | Shows more of the world at the sides instead of stretching the picture. 16:9 (default), 21:9 or fit to window. Menus and movies stay 4:3. |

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

- **Stutters:** the game occasionally stutters during play.
- **The game drops to 20 fps in busy rooms**, and when many enemies are on
  screen. The original PlayStation did the same; this version runs the game's
  code at the original speed. Speeding up the emulated CPU was tried but made
  things worse on typical PCs (see the project notes).
- **Widescreen:** some objects at the edges of the screen may appear late. The
  HUD stays in its original 4:3 position.
- Possible texture glitches while the game highlights an object (door, pickup,
  enemy), reported once but not reproduced.
- An ammo pickup at your feet can flicker against your hand.
- Only Windows has been tested.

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

The last command packages the build as a zip in `dist/`. It is used instead of
the framework's `package_title_release.py`, which always compiles Sony's retail
BIOS into the program; this project ships the open-source OpenBIOS only.

Put your disc image (the `.cue` and its `.bin` tracks) in `disc/`; that folder
is never committed.

`--mode debug` builds a diagnostic version with a local debug server. It runs
much slower.

Where things are:

- `src/tenka_mouselook.c`: all the game-specific code (controls, aim assist,
  FMV skip, precise geometry, widescreen, and an unfinished 60 fps
  mode that is not offered in the menu).
- `mods/preloaded/packages/scus-94409.controls/`: the options shown in the
  launcher.
- `game.toml` and `title.toml`: game and build configuration.
- `patches/psxrecomp-local.patch`: changes to the framework itself.
- `packaging/make_release.py`: builds the release zip.
- `docs/PROJECT_NOTES.md`: how each feature works, with the game addresses
  involved and what was tried.
- `TODO.md`: open work, for anyone who wants to help.

## Credits and legal

- Codename: Tenka © 1997 Psygnosis. This project is not affiliated with or
  endorsed by Sony Interactive Entertainment or the rights holders of the
  game. It contains no game data: you must own the game.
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
