# Architecture

Sources are organised by subsystem, with explicit relative-path includes throughout:

```
retro/
  core/      entry point, core hosting, environment callback, runahead
  coreinfo/  Pickles-owned per-core feature and safety overrides
  video/     frame pipeline, hardware render, colour grading, video UI screens
  audio/     audio bridge and sound settings screen
  input/     input/rumble/hotkey bridges and their UI screens
  macro/     macro persistence, playback, editing and Relish scripting
  state/     save states, SRAM, VFS, softpatching, BIOS checks
  settings/  session settings model, submenu engine, settings UI screens
  ui/        pause menu, core options, information, disc control, cheats
```

## core/

| File                        | Purpose                                                                                                                                                                                                                                           |
|-----------------------------|---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| `main.c`                    | Entry point: single-instance runtime lock, startup sequence, main loop (frame batching, pacing, runahead hook), shutdown.                                                                                                                         |
| `core.c` / `core.h`         | `dlopen`s the core `.so`, resolves every `retro_*` symbol into a global `current_core`, wires Pickles' own video/audio/input callbacks in via the core's `retro_set_*_cb` setters, loads content (archives, softpatches).                         |
| `environment.c`             | Implements `mux_retro_environment_cb` - the big `RETRO_ENVIRONMENT_*` switch (pixel format, directories, log, core options v0/v1/v2 + intl, disk control, messages, VFS, rumble, hardware render, AV info, frame time, throttle state, shutdown). |
| `runahead.c` / `runahead.h` | Preemptive-frames runahead (see [Run Ahead](video.md#runahead)).                                                                                                                                                                                  |
| `muxretro.h`                | Shared declarations for every bridge and UI screen.                                                                                                                                                                                               |
| `libretro.h`                | Vendored upstream libretro API header.                                                                                                                                                                                                            |
| `paths.h`                   | Every `RETRO_*_PATH` macro used across the app.                                                                                                                                                                                                   |

## coreinfo/

| File            | Purpose                                                                                                                                                          |
|-----------------|------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| `coreinfo.c`    | Applies the per-core table and exposes feature, state-limit, warm-up and load-compatibility policy.                                                              |
| `cores.c`       | The table of cores that need a feature turned off, a state size limit, warm-up frames or exact state sizes.                                                      |

## compat/

| File         | Purpose                                                                                                                       |
|--------------|-------------------------------------------------------------------------------------------------------------------------------|
| `director.c` | Converts bounded session findings into named, user-approved adjustments and restores only the fields changed by the last fix. |

## video/

| File                                        | Purpose                                                                                                                                                                                                                                                                                                       |
|---------------------------------------------|---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| `video.c`                                   | SDL2 texture pipeline: raw frame upload/conversion, optional Anti-Flicker history/confidence storage, all scaling modes (including native whole-pixel Integer scaling, Fit Screen and the Shimmer Fix snap), rotation, mirroring. Dispatches CPU texture filters to `filters/` rather than implementing them. |
| `interframe_blend.c`                        | Pixel-format-safe A/B/A temporal flicker detection, short per-pixel persistence, and selective blending for software-rendered frames.                                                                                                                                                                         |
| `ui_imagecorrections.c`                     | Image Corrections child page containing Shimmer Fix and software-only Anti-Flicker controls.                                                                                                                                                                                                                  |
| `filters/filters.c` / `filters.h`           | CPU texture filter dispatch layer - the only part of `filters/` video.c talks to (scale factor, CPU-scaled/linear-sample queries, apply).                                                                                                                                                                     |
| `../common/display/scale2x.c` / `scale2x.h` | Scale2x / Scale3x (EPX-style edge-detect upscalers shared with Wasabi).                                                                                                                                                                                                                                       |
| `../common/display/super_eagle.c` / `super_eagle.h` | Super Eagle (2xSaI-family, sharper diagonals than 2xSaI, shared with Wasabi).                                                                                                                                                                                                                         |
| `hw_render.c` / `hw_render.h`               | `RETRO_ENVIRONMENT_SET_HW_RENDER` support for GLES2 cores (see [Hardware render](video.md#hardware-render)).                                                                                                                                                                                                  |
| `colour.c` / `colour.h`                     | GLES2 colour grading (brightness/contrast/saturation/hue/gamma) plus filter/shader preset loading.                                                                                                                                                                                                            |
| `preset_catalogue.c` / `preset_catalogue.h` | Shared online filter/shader manifest, integrity verification, install state and atomic publication.                                                                                                                                                                                                           |
| `overlay_bridge.c` / `overlay_bridge.h`     | Predefined pattern overlays and per-game catalogue overlays, composited into the video content layer.                                                                                                                                                                                                         |
| `frame_pacer.c`                             | Frame Delay: adaptive pre-run wait (p95 of recent frame costs) so input is sampled as late as possible before each frame.                                                                                                                                                                                     |
| `ui_display.c`                              | Display screen (filter/shader pickers, colour grading, overlay).                                                                                                                                                                                                                                              |
| `ui_videosettings.c`                        | Video settings rows (scaling, rotation, mirror, aspect, integer scale, texture filter, shimmer fix, border).                                                                                                                                                                                                  |
| `ui_viewport.c`                             | Display-section rows for Adjustment, Cropping and Reset Viewport, plus dispatch to the two viewport submenus.                                                                                                                                                                                                 |
| `ui_viewportadjust.c` / `ui_viewportcrop.c` | Viewport adjustment (offset, stretch and zoom) and per-edge cropping controls.                                                                                                                                                                                                                                |
| `ui_colfilter.c` / `ui_shader.c`            | Colour filter / shader picker screens.                                                                                                                                                                                                                                                                        |

## audio/

| File                 | Purpose                                                                                                                                           |
|----------------------|---------------------------------------------------------------------------------------------------------------------------------------------------|
| `audio.c`            | SDL audio device, lock-free SPSC sample ring, latency profiles, queued-ms watermarking, underrun fade, mute/pause, one-pole low/high-pass filter. |
| `ui_soundsettings.c` | Sound screen (volume, sample rate, audio latency profile, audio filter).                                                                          |

## input/

| File                                      | Purpose                                                                                                                                                                                                                                                                                          |
|-------------------------------------------|--------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| `input_bridge.c`                          | Input poll/state callbacks with epoch-based snapshotting (deterministic within a frame), analogue deadzone/sensitivity transforms, multi-port support and suppress-until-release.                                                                                                                |
| `hotkeys.c` / `hotkeys.h`                 | Configurable MENU combo dispatcher, including press and hold speed modes (see [Hotkeys](settings.md#hotkeys)).                                                                                                                                                                                   |
| `rumble.c` / `rumble.h`                   | Rumble bridge with board-specific on/off magnitude quirks and menu/replay suppression.                                                                                                                                                                                                           |
| `nav_repeat.c` / `nav_repeat.h`           | Shared d-pad hold-to-repeat helper used by every UI screen.                                                                                                                                                                                                                                      |
| `core_input_meta.c` / `core_input_meta.h` | Captures the core's `SET_CONTROLLER_INFO`/`SET_INPUT_DESCRIPTORS` environment calls, exposing per-port device-type lists and per-button labels to the button mapper.                                                                                                                             |
| `deck.c` / `deck.h`                       | Ketchup Deck layout library - named, reusable layouts in `pickles/deck/`, with deferred saving (see [Ketchup Deck](ketchup-deck.md)).                                                                                                                                                       |
| `ui_hotkeys.c`                            | Hotkey Controls screen.                                                                                                                                                                                                                                                                          |
| `ui_inputsettings.c`                      | Input hub screen (Port 1-4, Auto Assign, Controller Options, Reset Input).                                                                                                                                                                                                                       |
| `ui_inputport.c`                          | Per-port screen, rows built to suit the port - Controller, then either Core Device and Stick to D-Pad, or the three Ketchup Deck rows, then Button Mapping, Macros and Reset Port.                                                                                                               |
| `ui_buttonmapping.c`                      | Per-port physical-input -> RetroPad target mapping, with L/R turbo-rate (ms) cycling per row. `A` captures a button press or a stick push; `X` opens a target picker listing Unbound plus all 24 targets, which is the only route to the 8 stick directions on a pad that has no sticks to push. |
| `ui_controlleroptions.c`                  | Controller Options screen (rumble, analogue deadzone/anti-deadzone/sensitivity/invert Y).                                                                                                                                                                                                        |

## macro/

| File                      | Purpose                                                                                                                                                                     |
|---------------------------|-----------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| `macro.c` / `macro.h`     | Per-port macro definitions, persistence and indexed lookup (see [Macros](macros.md)).                                                                                       |
| `runtime.c` / `runtime.h` | Low-overhead macro playback, timing, looping, conditions, variables and analogue-stick output.                                                                              |
| `relish.c` / `relish.h`   | Compiler for the Relish (`.rls`) scripting language, including includes, tokenisation, label resolution, validation and stable indices (see [Relish scripting](relish.md)). |
| `ui_macros.c`             | Per-port macro list, binding and on device step editor.                                                                                                                     |
| `examples/`               | Ready-to-copy practical and playful Relish scripts, plus their shared include file.                                                                                         |

## state/

| File                                | Purpose                                                                                                                                                  |
|-------------------------------------|----------------------------------------------------------------------------------------------------------------------------------------------------------|
| `core_state.c` / `core_state.h`     | Shared main-thread broker used by normal saves, run-ahead and Network Play for exact capture, restore, limits, rendering context and session quarantine. |
| `state.c`                           | `state_save`/`state_load`, the Pickles state envelope, achievement progress append and validation.                                                       |
| `state_writer.c` / `state_writer.h` | Single bounded worker for state CRC calculation and atomic persistence, with lifecycle flush and shutdown.                                               |
| `gamestate.c` / `gamestate.h`       | Quicksave/autosave/numbered-slot savestate management, screenshot thumbnails, most-recent auto load and the bounded shared resume index.                 |
| `persistent.c` / `persistent.h`     | Libretro SRAM and RTC persistence bridge: dirty-aware, atomic (tmp+rename+fsync), checksummed and written on a background worker thread.                 |
| `memory_cheats.c`                   | Cheats that write to system RAM, through the memory map or `RETRO_MEMORY_SYSTEM_RAM`.                                                                    |
| `vfs.c` / `vfs.h`                   | libretro VFS incl. reading content directly out of an archive member, with a persistent size/mtime-keyed cache.                                          |
| `content_hash.c` / `content_hash.h` | Background-threaded CRC32 of the content file, cached by size+mtime.                                                                                     |
| `patch.c` / `patch.h`               | Softpatch engine - IPS, BPS, and UPS appliers, stacking numbered patches (`.ips`, `.1.ips`, ...).                                                        |
| `bios_check.c` / `bios_check.h`     | Looks up the system's BIOS files in the MustardOS core manifest and checks presence.                                                                     |
| `manual.c` / `manual.h`             | Locates a core/content's bundled manual and tracks read position, font size, and word-wrap preference.                                                   |
| `ui_gamestate.c`                    | Game State screen (slots, naming, preview mode).                                                                                                         |
| `ui_storagesettings.c`              | Storage screen (auto save, SRAM flush interval).                                                                                                         |

## settings/

| File                        | Purpose                                                                                                                                                                                                                                             |
|-----------------------------|-----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| `settings.c` / `settings.h` | `session_settings_t` model, built-in play profiles, bounded user profile loading and atomic creation/deletion, per-content last-working launch recovery, every enum, cycling functions, three-tier ini persistence and shared save-choice dispatch. |
| `submenu.c` / `submenu.h`   | Table-driven engine behind every settings screen (see [Settings screens](settings.md#settings-screens)).                                                                                                                                            |
| `ui_settings.c`             | Section-based Settings hub, profile picker and save-state-style user profile management.                                                                                                                                                            |
| `ui_performancesettings.c`  | Performance settings with manual timing controls and optional diagnostic capture/export, plus the read-only Video Diagnostics child page opened from the Settings hub.                                                                              |
| `ui_hudsettings.c`          | Screen Info screen (FPS counter, header visibility).                                                                                                                                                                                                |

## ui/

| File                      | Purpose                                                                                                                                                              |
|---------------------------|----------------------------------------------------------------------------------------------------------------------------------------------------------------------|
| `ui_pause.c`              | Top-level pause menu: row list, FPS/speed/pause corner indicators (footer-themed), header clock/battery (header-themed), toasts, clean savestate screenshot capture. |
| `options.c` / `options.h` | Core options parsing/persistence with dirty/baseline tracking.                                                                                                       |
| `ui_options.c`            | Core Options screen - categorised libretro core variables.                                                                                                           |
| `ui_information.c`        | Information screen - core/content/AV/BIOS details.                                                                                                                   |
| `ui_diskcontrol.c`        | Disc Control screen (eject/insert + disc selection).                                                                                                                 |
| `cheats.c` / `cheats.h`   | Cheat file (ini) load/apply via `retro_cheat_set`.                                                                                                                   |
| `cheatbook.c`             | Cheat book lookup: title or DS card match, region choice, groups and codes.                                                                                          |
| `ui_cheats.c`             | Cheats screen.                                                                                                                                                       |
| `ui_patch.c`              | Patches screen - enable/disable stacked softpatches per content.                                                                                                     |
| `ui_manual.c`             | Manual screen - renders a core/content's manual with adjustable font size and word wrap.                                                                             |
