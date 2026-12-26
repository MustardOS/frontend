# Technical Notes

These technical notes describe how the pieces documented elsewhere in [`docs/`](.) fit together at runtime and build time. You do not need to read them to use
or extend a single feature. Start here if you need to understand the whole lifecycle of a running Pickles session.

## Startup Sequence

Install SIGUSR1/SIGUSR2 (sleep/wake) signal handlers > load the device and configuration > call
`init_module`/`init_theme`/`init_display` > call `board_init`/`mux_input_open` > call `core_open` (`dlopen`) > call
`state_saves_init` (per-core save-state gate) > call `core_load_content` (archive extraction or VFS streaming, with soft patching first) > initialise the SRAM,
cheat and overlay bridges > call `gamestate_init` > call
`options_capture_baseline` > call `session_settings_init` (three-tier settings INI) > configure the hardware render target if the core negotiated one > open
audio and initialise video > select and automatically load the most recent compatible save state (unless `--fresh` is used). No emulation warm-up occurs when
there is no state. The default resume path restores immediately; a core that requires initial frames before deserialisation can set
`.state_warmup_frames = N` in `retro/coreinfo/cores.c` > call `pause_menu_init`. Startup logs report the time spent loading content, setting up the
renderer, performing an optional warm-up, reading the state and deserialising it. _That's it._

## Main Loop

Poll input > handle idle and suspend signals (which may trigger an automatic save and toggle pause) > service the periodic status and SRAM-flush timers > when
paused, tick the pause-menu UI; otherwise, run the hotkey dispatcher and determine the frame batch (a fast-forward batch or audio catch-up frames granted from
measured headroom) > call `run_core_batch` (GL context bracket, per-frame Frame Delay wait, late input poll, optional run-ahead preparation and `retro_run`) >
flush the video frame, refresh the interface only when the HUD is dirty, composite and present > apply pacing sleeps for audio headroom, 50 Hz content and slow motion
_after_ presentation.

The gameplay-governor policy monitors both core pressure and effective FPS. Four consecutive frames whose core-time EMA uses at least 75% of the frame budget
select the performance governor immediately, as do two consecutive one-second windows below 99% of the core target. After three one-second windows at full speed
the measured core time decides the lowest clock that leaves headroom, `scaling_min_freq` is raised to it and the session governor returns. Later pressure or
misses raise that floor one step or more, and it is lowered again only while the next step down is still enough. Full speed is kept when no lower step will do
and on devices with more than one CPU policy, where eight stable windows end it. Planned rests on still pictures never count as late frames. Fast-forward
requests the boost directly, while pause and slow motion release it. Save, load and startup boosts use the same nested ownership so none of these paths can
restore the governor out of order.

When play starts on a device with one CPU policy, `scaling_min_freq` begins at the middle clock step, so the first heavy scene does not arrive while the clock is
still low. After four quiet two-second windows it goes back to its saved value, or steps down one at a time from any higher step.

Half-rate pacing applies only to cores that drop to half the picture rate by design: Flycast, and PPSSPP with adaptive frame skip. Every other core keeps its own
rate through a slow scene, so audio and pacing do not switch back and forth.

Hidden frames (fast-forward intermediate frames, audio catch-up and run-ahead replays) skip the video path entirely and report video disabled via
`RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE`, so cooperating cores skip their own rendering too. When the gameplay HUD is hidden, the compositor also omits the
interface, its shadow layer and theme chrome; explicit Pickles content overlays remain controlled by the session overlay settings. On the dedicated-context direct
presentation path, the hardware quad captures SDL's GL restore state once and reuses it without synchronous state queries. Render targets, rotation, mirroring,
colour passes, overlays, animations, fades or visible UI automatically select the full state-preserving path and invalidate the cached state.

## Shutdown

Tear down the pause menu, run-ahead system, video (including the hardware render target), overlay, audio and rumble bridges >
flush SRAM one last time > unload the content and core > close input > call `sdl_cleanup`.

## Settings Persistence

The `session_settings_t` structure (in `settings/settings.h`) holds every per-session setting: video (scaling, rotation, mirroring, aspect ratio, integer
scaling, texture filter, shimmer fix and border); viewport; colour grading, filters and shaders; overlays; sound (volume, sample rate, latency profile and
filter); input (rumble and analogue tuning); performance (FPS limit, frame delay and run-ahead); screen information; hotkey enablement and speeds;
automatic-save mode; and SRAM flush interval.

Settings are stored in three INI tiers under `RETRO_SET_PATH` (`<share>/retro/settings/`):

```
settings/core/<core_name>.ini
settings/directory/<crc32-of-content-directory>.ini
settings/content/<content_basename>.ini
```

Pickles applies them in the order **core > directory > content**, so the most specific tier wins. Each tier stores only a **delta**: saving writes the keys that
differ from the tiers beneath it and removes the file entirely when nothing differs. This approach ensures that a content-level override never pins unrelated
settings against later core-level or directory-level changes. `session_settings_init` captures a baseline immediately after loading. Comparing changes against
that baseline drives the 'Save Changes?' dialogue when the user leaves a settings screen, and saving writes only the selected tier.

## Content Loading

The `core_load_content` function prefers to stream archive members directly to `need_fullpath` cores through the VFS (`archive#member` convention, backed by a
persistent extraction cache keyed by path, entry, size and modification time), with extraction as a fallback. The soft patch (`patch.c`) is applied before the
final path or data reaches
`retro_load_game`. Save-state, SRAM and settings paths derive from the core name, content base name and directory. This prevents collisions between cores and
directories, especially when content shares a name or directory structure.

## Build

The build produces `../bin/muxretro` through `retro/Makefile` (_sources listed per subdirectory_). It links against the shared
`libmuxcom`/`libmuxmod`/`libui` libraries plus `plutosvg`, `z`/`lzma` and `bz2`, and compiles the bundled
`common/libarchive` sources directly into the binary.
