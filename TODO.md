# To do

Open work on Codename: Tenka — Recompiled, for anyone who wants to help.
How each feature works, with the game addresses involved, is in
[docs/PROJECT_NOTES.md](docs/PROJECT_NOTES.md). Game-specific code is in
`src/tenka_mouselook.c`, and its comments explain the reverse-engineering.

All addresses refer to the USA Rev 1 disc (SCUS-94409).

## Packaging and framework

- [ ] An OpenBIOS-only option in the framework's official packager would make
      `packaging/make_release.py` unnecessary. The official one always needs a
      retail BIOS image.
- [ ] The Linux icon in `release.toml` still points at the PSXRecomp logo
      (only matters for a Linux package).
- [ ] **Upstream the framework changes** in `patches/psxrecomp-local.patch`
      (mouse capture, PGXP mod API, launcher presets, options that exclude each
      other, one memory card slot, loading windows, frame log). The pinned
      framework commit is `e59d6f7a`.

## Bugs and unverified behaviour

- [ ] **Texture glitch while an object is highlighted** (door, pickup,
      enemy). Reported once, never reproduced. Needs a screenshot or clip.
- [ ] **Widescreen pop-in:** some objects at the screen edges appear late.
      More edge culls in the engine probably need widening (see the culls
      already widened in `game.toml` `[widescreen.cull]` and in the notes).
- [ ] **Lighting problems and frame drops** reported once after level 1,
      possibly caused by screen recording. Not investigated.
- [ ] **Aim assist:** one report that some fast-moving targets (laser
      generators in a later level) could not be hit with it disabled.
      Unconfirmed. If true, consider a weaker assist or a hotkey toggle
      instead of all or nothing.
- [ ] **Ammo pickup flickers against the hand** when it lies at the
      player's feet. Minor.
- [ ] **Gamepad play** is untested.
- [ ] **Full playthrough at 60 fps:** almost the entire game has been played,
      with many weapons and no issues found. A few levels in the middle are left.
- [ ] **Other PCs:** tested on one Windows 10 PC with AMD graphics, on Linux Mint
      on the same PC, and on a Pop!_OS laptop with Nvidia graphics. Reports from
      Windows 11, Intel graphics and other Linux systems are welcome.
- [ ] **Thin seams** between a wall that is drawn whole and one that is cut can
      still show in the busiest views, when the game's space for pieces runs low
      (see "Missing walls and floors" in the code).
- [ ] **Alt+Enter with Mouselook off** can still pause the game: the
      low-latency input path in the framework's `main.cpp` calls
      `SDL_PumpEvents()` without handling the shortcut first. Found by reading
      the code, not reproduced.
- [ ] **Linux, X11:** after a stutter of more than 250 ms, mouse movement made
      meanwhile arrives at once and the view jumps, because events are stamped
      when they are processed (`local_mouse_sdl.cpp`). Not reproduced.

## Improvements

- [ ] **Gamepad aiming:** right-stick look, like mouselook.
- [ ] **HUD in widescreen:** anchor the HUD elements to the screen edges
      instead of the 4:3 area.
- [ ] **HD movies:** the PlayStation movies (STR, 320×192, 30 fps) are the
      best source; the PC version's AVIs are worse. Plan: decode them, upscale,
      and package them for the framework's HD FMV loader (`fmv_hd/`, see
      `psxrecomp/docs/FMV_HD_TIMELINE.md`). No pack-builder tool exists yet.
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
