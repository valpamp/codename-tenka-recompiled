# To do

Open work on Codename: Tenka — Recompiled, for anyone who wants to help.
How each feature works, with the game addresses involved, is in
[docs/PROJECT_NOTES.md](docs/PROJECT_NOTES.md). Game-specific code is in
`src/tenka_mouselook.c`, and its comments explain the reverse-engineering.

All addresses refer to the USA Rev 1 disc (SCUS-94409).

## Before a public release

- [ ] **Test the official release packager**
      (`psxrecomp/tools/package_title_release.py` with
      `packaging/release.toml`). All builds so far used `title.py build`.
  - Check that the packaged build keeps the PGXP hook flavour
    (`title.toml` `pgxp = true`). `release.toml` still passes
    `-DPSX_PGXP_VARIANT=OFF`, which nothing in the current build reads.
  - Check that the profile-guided optimisation it enables works with the mod
    hooks.
  - The Linux icon in `release.toml` still points at the PSXRecomp logo.
- [ ] **Framework changes:** `patches/psxrecomp-local.patch` (mouse
      auto-capture, the PGXP mod API, the FPS readout) must be upstreamed to
      PSXRecomp or shipped with the source. The pinned framework commit is
      `e59d6f7a`.
- [ ] Add screenshots to the README.

## Bugs and unverified behaviour

- [ ] **Texture glitch while an object is highlighted** (door, pickup,
      enemy). Reported once, never reproduced. Needs a screenshot or clip.
- [ ] **Widescreen pop-in:** some objects at the screen edges appear late.
      More edge culls in the engine probably need widening (see the culls
      already widened in `game.toml` `[widescreen.cull]` and in the notes).
- [ ] **Lighting problems and frame drops** reported once after level 1,
      possibly caused by screen recording. Not investigated.
- [ ] **Laser sight:** not yet checked from a brand-new game after a cold
      boot. The code path suggests it works; it was verified with a cube
      pickup.
- [ ] **Aim assist:** one report that some fast-moving targets (laser
      generators in a later level) could not be hit with it disabled.
      Unconfirmed. If true, consider a weaker assist or a hotkey toggle
      instead of all or nothing.
- [ ] **Ammo pickup flickers against the hand** when it lies at the
      player's feet. Minor.
- [ ] **Gamepad play** is untested.
- [ ] **Linux build** is untested.

## Improvements

- [ ] **Performance.** On the development PC, the recompiled game runs only
      about 1.6 times faster than a real PlayStation, on one core. Things to
      try:
  - `title.py` always builds with `--no-pgo`; measure a profile-guided build.
  - Measure what the PGXP hook flavour (`pgxp = true`) costs per instruction.
  - With a clearly faster build (more than 2× PlayStation speed), a CPU
    overclock could remove the 20 fps drops in busy rooms. Read "Lessons
    learned" first.
- [ ] **Gamepad aiming:** right-stick look, like mouselook.
- [ ] **HUD in widescreen:** anchor the HUD elements to the screen edges
      instead of the 4:3 area.
- [ ] **HD movies:** the PlayStation movies (STR, 320×192, 30 fps) are the
      best source; the PC version's AVIs are worse. Plan: decode them, upscale,
      and package them for the framework's HD FMV loader (`fmv_hd/`, see
      `psxrecomp/docs/FMV_HD_TIMELINE.md`). No pack-builder tool exists yet.
- [ ] **60 fps.** A first attempt is still in the code (feature
      `framerate-60`, no longer offered in the launcher; it lost its CPU
      multiplier, see "Lessons learned"). Its findings are in the project notes
      (§6). The engine is timed by frame time, but weapon, gravity, crouch and
      stamina logic counted frames and needed fixes. Enemy AI, doors and lifts
      were never checked.
- [ ] **Other versions** of the game (European *Lifeforce Tenka*, Japan).
      Every address in the code is specific to USA Rev 1.

## Lessons learned (read before changing these areas)

- **Don't allocate mod memory for a feature** (`psx_mod_alloc_gpu_dma_memory`,
  `psx_mod_alloc_guest_memory`). It changes the save-state layout, and every
  existing save state then refuses to load. A crosshair needed a small packet
  buffer and used free RAM above the game's heap instead: the heap limit is
  `0x801F7FF8` (stored at `0x80019F10`), and `0x801F8400` is untouched in
  play.
- **Changes to the framework's PGXP code change the save-state compatibility
  key.** Old save states then refuse to load (memory-card saves are fine).
  For testing, `PSX_X_STATE_ALLOW_PROFILE_MISMATCH=1` skips the check.
- **CPU overclock (`[timing] guest_cycle_scale`):**
  - The game's VSync wait gives up after a number of loop spins, so it must be
    scaled with the clock.
  - The CD driver hangs at boot when overclocked, so only switch it on during
    gameplay frames. Always test a cold boot, not just save-state loads.
  - Save states store whether the overclock was on. A state saved while
    overclocked switched it back on even with the option off, and the game
    then ran in slow motion with broken audio. Any new attempt must reset it
    after a state loads.
- **Test runs make sound.** Use the debug build (volume 0 in its settings) or
  `SDL_AUDIODRIVER=dummy` for hidden test instances.
