# Codename Tenka — enhanced PC port: project notes

Working notes on what has been achieved so far. They are the raw material for
the eventual README and release notes. Last updated 2026-12-20.

The project is a native PC build of **Codename Tenka** (PlayStation,
SCUS-94409, USA Rev 1). It is made with the PSXRecomp static recompilation
framework, which recompiles the game's MIPS code to C. The goal is a
"G-Police Recommissioned"-style treatment: modern mouse-and-keyboard controls,
widescreen, high resolution, and clean 3D graphics, with the original game
logic left as it was.

The player supplies their own disc image. Nothing from the disc is
redistributed.

---

## 1. Player-facing features (current state)

All the game-specific features are in one mod package,
`mods/preloaded/packages/scus-94409.controls` ("Tenka Enhancements"). Each
feature can be switched on or off in the launcher.

### Controls

| Feature | Default | What it does |
|---|---|---|
| Mouselook | on | Click the window to capture the mouse; Escape releases it. The mouse turns the player and looks up and down (the game's own pitch). Options: sensitivity, vertical/horizontal ratio, invert Y. The game only accepts a digital pad, so it is taught to accept a DualShock ID. |
| WASD strafing | on | L3/R3 become Strafe Left/Right (the game's Strafe modifier plus Left/Right), so A/D strafe while the mouse turns. Needs the game's DEFAULT controller configuration. |
| Even strafe speed | on | The original strafe runs at double speed for its first ~10 frames, which makes short sidesteps jerky. Strafing now accelerates and moves like walking forward, and like running or crouching when those are active. |
| Normalize diagonal speed | off | Optional. Classic behaviour (forward plus strafe ≈ 1.4× speed) is the default. |
| Disable aim assist | on | While a target is locked, the game pulls the view up or down onto it (`0x8008F934`: pitch += target - aim when within 24, every frame). The option zeroes that pull; lock-on and the lock box remain. Shots never bent sideways. |
| Laser sight from the start | on | The laser sight is a weapon upgrade: each green power cube adds 2 to `0x80019DF8`, and the recompute at `0x800113C4` sets the laser flag `0x80019DF0` once that total reaches 20 (the second cube in level 1); `0x80096330` draws the beam and dot when the flag is set. The option makes only that comparison (`0x80011558`) see at least 20, so the later cube tiers (40/60/80) and the gun's green skin still come from the cubes. The recompute runs on a new game, on a restart and on every cube pickup, so a save state made before the option was added gets the laser at the next cube. |
| Mouse auto-capture | — | The mouse is captured again automatically when gameplay resumes. This uses a local framework addition (see §4). |

A crosshair option (green ticks drawn after the gameplay frame's DrawOTag at `0x800869F8`) was built and then removed: the laser sight already shows the aim point. Lesson from it: allocating mod GPU or guest memory changes the save-state memory layout, and every existing state then fails to load.

A CPU overclock option (the 60 fps gate with the 30 fps cap kept) was also built and removed, together with the `[timing] guest_cycle_scale = 4` block in game.toml. This PC emulates the PS1 CPU only about 1.6 times faster than real time, so at 2x and above emulation fell behind (26 fps at 2x, 20 at 4x, one core maxed). Worse, save states store the gate: a state saved with the gate open reopened 4x after loading even with the option off, and without the scaled v_wait timeout the game then stopped waiting for VBlank, which caused audio dropouts and slow motion. With no `[timing]` block the multiplier is always 1, and old states load at normal speed (tested on such a state). The 60 fps code remains, off, but without a multiplier it cannot help.

Default keyboard layout (release `keybinds.ini`):
- W/S or arrow keys: forward and back. A/D: strafe.
- Space: jump. Left Ctrl or C: crouch. Left Shift: run.
- Left mouse or E: fire / use. Middle mouse or Q: HUD and inventory.
- PageUp/PageDown: look up/down (keyboard). Enter: pause. Tab: select.

### Presentation

| Feature | Default | What it does |
|---|---|---|
| Skip FMVs | on (intro only) | Skips the publisher logo and the opening movie up to the main menu. Story cutscenes still play. |
| Widescreen (Hor+) | off in the package; on in our release settings | Renders more of the world at the sides instead of stretching. 16:9 and 21:9 are available. Menus and movies stay 4:3. Leave the game's own WIDESCREEN option off: it is a 160-line letterbox. |
| High resolution | framework | Internal resolution scaling from the framework's OpenGL renderer. |

### Graphics: PGXP-quality 3D

With the framework's PGXP options on (geometry correction, perspective-correct
texturing, CPU mode), plus Tenka-specific work, these are fixed:
- **Polygon wobble / jitter:** 100% of world and weapon triangles get
  sub-pixel positions and depth.
- **Kinks, cracks and swimming textures on nearby walls and floors.** The game
  splits near polygons and projects their new corners with its own integer CPU
  routine (`0x800C1518`). A function replacement computes those corners exactly
  and gives them depth.
- **Floor texture warping at the bottom of the screen**, worst when crouching.
  The game clips triangles that cross screen row 320 in 2D screen space
  (`0x8008392C`). The new corners had no depth, so their texture was affine and
  swam. Each cut is now computed on the true 3D edge, so it also works when one
  end is behind the camera. Depth and UV are perspective-correct, and
  neighbouring triangles always meet (no black wedges).
- **Missing wall triangles at the widescreen edges when hugging walls.**
  Corners behind the camera are clamped by the game. The extra widescreen
  columns showed the folded triangles this produces. Those triangles are now
  clipped by the GPU in homogeneous space (the framework's native-wide
  projection correction, fed by projection data for every vertex).

### Built-in framework features that work with Tenka

- **Save states:** F5 quick save, Shift+F5 quick load, F7 12-slot menu, F8
  rewind. Positions restore exactly, widescreen included.
- **FPS readout:** press **F** to toggle it, or set `PSX_FPS_TELEMETRY=1`. It
  shows the game's real frame rate (display-buffer flips per second), the
  VBlank rate and the speed factor, for example `30 FPS (60 Hz 1.00x)`. Tenka
  renders at 30 fps natively.

---

## 2. Reverse-engineering facts (SCUS-94409 Rev 1)

Engine code lives in the overlay `TENKA/TENKA.BIN` (loaded at `0x80036888`).
The main EXE is below that.

| What | Where |
|---|---|
| Pad accept check (digital pad ID only) | SCUS `0x800138D0`; pad buffers `0x80019958` / `0x80019960`; merged mask read at `0x80013628` |
| Player object pointer | `0x800565F4`. Position: `+0x1C/+0x20` (fixed-point copies at `+0xF0/+0xF8`). Yaw: `+0x26` (1024 faces +x). Pitch: `+0xCC` (positive = down). |
| Frame time (ms; 33 at 30 fps) | `0x80064130` |
| Strafe push site | `0x800A01D8` |
| Pitch = projection-centre shift | cy = (`0x80059CE6`>>1) + `0x80066324`; cx = (`0x800595C6`>>1) + `0x80066322` |
| Projection scale H | `0x80051878` |
| CPU projection of subdivided near points | `0x800C1518` (clamps to ±250 px around the centre; z < 9 = at or behind the camera) |
| Near-polygon midpoint averaging | `0x800C13E0` |
| World triangle emitter / screen-row-320 clipper | `0x8008392C`. Blend helpers: `0x80029A30` (3 bytes: RGB, then UV) and `0x800298C0` (XY). AddPrim `0x8002265C`. |
| Ordering table | 2 × 10 slots at `0x80066214` / `0x8006623C`. World in slot 2; gun and HUD in slot 0. |
| Game's own widescreen option | flag `0x80019DBC`; letterbox set up at `0x80085DCC` (height 0xA0, offset 0x32) |
| Render size | 256×240; width `0x80019E0A`, height `0x80019E08` |
| Widescreen edge culls widened | emitters `0x8007DEEC`, `0x8007E2B4`, `0x8008B2EC`; portal box `0x8007B3F4`; near subdividers `0x8007D064`, `0x8007D508`; object box `0x800C0004`; near-clip classifier `0x800C1618` |

Details and reasoning are in the comments of `src/tenka_mouselook.c`.

---

## 3. Project layout and build

- `game.toml` — title config. Includes `[video] pgxp_preserve_projection = true`,
  the mod instruction sites and the function replacements.
- `title.toml` — `[build] pgxp = true` (the PGXP hook flavour of the
  recompiled code) and `hook_sources = ["src/tenka_mouselook.c"]`.
- `src/tenka_mouselook.c` — all of the game-specific mod code (controls,
  FMV skip, precise geometry, clipper fix, widescreen).
- `mods/preloaded/packages/scus-94409.controls/1.0.0/manifest.toml` —
  feature, option and plugin declarations shown in the launcher.
- `patches/psxrecomp-local.patch` — local changes to the framework (§4).
- `psxrecomp/` — the framework (upstream master `e59d6f7a` plus the local patch).

Build, from the title root, with the bundled toolchain environment:

```
python psxrecomp/tools/title.py build --project-root . --mode release \
    --cmake-arg=-DPSXRECOMP_BIOS_STEMS=OpenBIOS
```

`--mode debug` produces the diagnostic build. It runs at about quarter speed
and has the TCP debug server.

---

## 4. Local framework changes (must ship or be upstreamed)

These are in `patches/psxrecomp-local.patch`. Re-apply it after updating
`psxrecomp/` (`git apply ../patches/psxrecomp-local.patch` inside
`psxrecomp/`).

1. `psx_mod_set_local_mouse_auto_capture` — re-captures the mouse when gameplay
   resumes (`local_mouse_policy.*`, `local_mouse_sdl.cpp`).
2. PGXP mod API (`pgxp.cpp`, `mod_plugins.h`):
   - `psx_mod_pgxp_publish_gpr_vertex`, `..._unclamped` — publish an exact
     projected vertex from a CPU projection replacement.
   - `psx_mod_pgxp_read_word_vertex`, `psx_mod_pgxp_publish_word_vertex` — read
     or attach precise vertices on guest memory words.
   - `psx_mod_pgxp_set_projection_tracking`, `psx_mod_pgxp_projection_tracking`,
     `psx_mod_pgxp_publish_gpr_projection`, `psx_mod_pgxp_read_word_projection`
     — homogeneous (signed-depth) projection data for CPU-projected points.
3. FPS readout shows the title's real frame rate (display-buffer flips per
   second) next to the VBlank rate (`gpu.c`, `main.cpp`).

These touch the framework's precision sources, so each change to them changes
the save-state compatibility key. Save states made with an older build then
refuse to load; memory-card saves are unaffected. For testing,
`PSX_X_STATE_ALLOW_PROFILE_MISMATCH=1` bypasses the check.

---

## 5. Known issues and open work

- **Targeting overlay:** reported texture issues while the game highlights an
  interactable object (door, pickup, enemy). Not yet reproduced; needs a
  screenshot or clip.
- **Widescreen:** some objects at the screen edges may pop in late. The HUD
  stays at its 4:3 positions.
- **Lighting / occasional frame drops** reported once (possibly from
  recording). Not investigated.
- **Ammo-clip pickup z-fighting with the hand:** very minor; dropped.
- **Frame rate:** the game renders at 30 fps. See §6.

## 6. 60 fps (feature "framerate-60": unfinished, no longer offered in the launcher)

Chosen approach: use the engine's own variable timestep and fix the logic
that counts frames. No scene reconstruction.

### How the engine times frames
- The frame end is `0x80086850`. It calls `VSync(2)` at `0x800868BC` (PsyQ
  VSync at `0x80034A88`). That is the 30 fps cap.
- Frame time: `GetRCnt(RCntCNT1)` (HBlanks since the last frame) gives
  `ceil(h/16)` stored at `0x80064130` (33 at 30 fps). It is added to the
  game clock `0x80055BE8`. Two copies: `0x800864B0` and `0x80086850`.
- `0x80018F80` is demo record/replay mode. The frame time is pinned to 32
  there, and the 60 fps patch leaves demos at 30 fps.
- Movement, friction, timers and the game clock use the frame time.

### What the feature changes
| Hook | Why |
|---|---|
| VSync call from the frame end becomes `VSync(0)` | removes the 30 fps cap |
| frame-time rounding carries its remainder | `ceil` per frame would run game time ~3% fast |
| framework guest CPU clock ×4 (`[timing] guest_cycle_scale`, gated on the feature) | a frame's code fits in one VBlank; no dropped frames |
| clock scale gate opened only by gameplay frame ends; closed by any other VSync wait | boot, menus, movies and loading keep hardware speed (the CD driver hangs at boot when the clock is scaled) |
| VSync's wait loop (`0x80034BD0`): spin budget × clock scale | the SDK's VSync timeout counts loop spins, which finish 4× sooner on the faster clock |
| weapon state machines (`0x800B1E10`, dispatch `0x800B1F8C`) on a 30 Hz game-time tick | fire, recoil and reload are frame counts |
| gravity `+150`/frame (`0x800A0EB0`) and near-ground term (`0x800A0EA4`) scaled by dt | jump height and arc |
| eye-height easing (`0x800A0D78`, 1/6 per frame) uses the per-dt factor | crouch / stand speed |
| run stamina block (`0x800A0C5C`–`0x800A0D3C`) and run timer `+2` (`0x800A06F4`) on the tick | running tires the player as at 30 fps |

### Measured (debug build, emulated time, 30 vs 60 fps)
- Frames per VBlank: 0.48 vs 1.00. The original also drops to 20 fps in
  places; the 60 fps mode did not drop a frame in the tested scenes.
- Walk top speed: |v| 895 vs 883 (−1.3%; the per-frame `−1` in friction).
- Fire rate over 4 s: 17 vs 18 shots (was 34 before the fix).
- Jump: peak 442 vs 440, the same landing frame (was 257 before the fix).
- Crouch: eye height at +10 VBlanks 300 vs 310.
- Run fatigue: settles at 160 in both (before the fix it reached 200 and
  locked running).
- With no input, RAM counters that change are time-based except spinning
  pickups or glow effects (+32 per frame, cosmetic).

### Known limits and untested
- Enemy AI, enemy animations, doors and lifts are not measured yet (no
  enemies in the saves tested). They may have more frame-counted logic.
- "Even strafe speed" must stay on: the original strafe push is per frame
  and would double at 60 fps.
- Gun recoil animation and cosmetic per-frame effects (spinning pickups)
  run at 60 fps speed or on the 30 Hz tick.
