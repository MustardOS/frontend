# MustardOS Frontend

This is where all the magic of the user interface of MustardOS comes to life.

---

## Building

Roux builds the frontend for devices and images, with its own toolchain and libraries. Clone Roux beside this repository and run its `setup` once.

```sh
cd ../roux
./roux -p h700 frontend                    # build into bin/ for the H700 platform
./roux -p h700 frontend push root@DEVICE   # build, copy onto a device over SSH and restart the frontend
./roux -p h700 frontend push --reboot      # the same, rebooting so the daemons restart too
./roux frontend database                   # compile_commands.json for CLion or clangd
./roux frontend format [--check] [FILE]... # format with the pinned clang-format
```

- `ROUX_PUSH_HOST` in Roux's `config/local.conf` saves typing the device each time.
- The first push backs the device's frontend up to `/mnt/mmc/roux-frontend-backup.tar.gz`. Restore it with `gzip -dc` piped into `tar -xf - -C /opt/muos`.
- A plain restart reloads the modules and libraries the frontend loads; changes to daemons such as `muinput`, `muhotkey` or `muweb` need `--reboot`.
- Roux's README has the full command list.

### What every build does

Before compiling, Roux runs `tooling/prebuild.sh`, which:

1. Sets every file in the repository to `755` and owned by the current user.
2. Refreshes the generated files (`tooling/generate.sh`): `common/generated/language.json`, `thirdparty.h` and `profile_schema.json`.
3. Copies the language template to `../language/mux/en.json` when it changed.
4. Formats any C source you changed or added with the pinned clang-format.
5. Runs `shellcheck -s sh` over changed scripts in `../internal`, when `shellcheck` is installed.

Set `SKIP_CHECKS=1` to skip steps 2 to 5. `make` refreshes the generated files itself as well.

### Native build (x86-64 host)

`DEVICE=NATIVE` builds for the machine you are on, for quick testing without a device. It needs a system `gcc` and the SDL2, SDL2_mixer, SDL2_ttf,
SDL2_image, libcurl and libpng development packages.

```sh
make DEVICE=NATIVE BUILD=release -j"$(nproc)"
```

- Fedora: `sudo dnf install SDL2-devel SDL2_mixer-devel SDL2_ttf-devel SDL2_image-devel libcurl-devel libpng-devel`
- Debian and Ubuntu: `sudo apt install libsdl2-dev libsdl2-mixer-dev libsdl2-ttf-dev libsdl2-image-dev libcurl4-openssl-dev libpng-dev`

### Make variables

| Variable   | Values                                                                                            |
|------------|---------------------------------------------------------------------------------------------------|
| `DEVICE`   | `ARM64_A53` (H700, A133), `ARM64_A53_CRYPTO`, `ARM64`, `ARM32`, `ARM32_A9`, `X86_64`, `RISCV64`, `NATIVE`, `GENERIC` with `ARCH_FLAGS` |
| `BUILD`    | `release` for shipping, `test` (default) keeps test-only code                                     |
| `DEBUGSYM` | `1` keeps symbols for gdb and backtraces                                                          |
| `DEBUG`    | `2` prints every compiler command                                                                 |

- Builds are incremental, with header dependencies under `.deps/`. `make clean` starts again.
- Changing `DEVICE`, `BUILD`, `OPT_LEVEL` or `DEBUGSYM` cleans automatically; the current set is in `.build-config`.
- Cross builds take `CROSS_COMPILE` and `SYSROOT` from the environment, which Roux sets.

### Compilation database

`./roux frontend database` writes `compile_commands.json` from a clean build with the real compiler arguments. It is local metadata and ignored by Git. In
CLion, enable the bundled **Compilation Database** plugin, close any Makefile project for this folder, then **Open** `compile_commands.json` as a project
and pick the compiler under **Build, Execution, Deployment → Compilation Database**.

### Formatting

Sources use clang-format 21.1.8, matching CLion. `tooling/format.sh` installs that version into `.cache` when it is missing, or uses `CLANG_FORMAT`.
Builds format only the files you changed.

```sh
sh tooling/format.sh                # everything tracked by Git
sh tooling/format.sh --check        # report only, as CI does
sh tooling/format.sh retro/ui/ui_manual.c
```

---

### External Dependencies

Some third party libraries are not kept in this repository. They are fetched from upstream, checksum verified, built static and installed into
`external/prefix/$DEVICE` by `external/build.sh`, which the build calls for you. Each library stamps what it built, so repeat runs cost nothing.

```sh
# Rebuild one of them after bumping its pinned version
DEVICE=ARM64_A53 EXT_ARCH_FLAGS="-mcpu=cortex-a53" ./external/build.sh ffmpeg
```

Linking them statically means the version shipped in a device rootfs never matters, and their symbols are hidden with
`--exclude-libs` so libretro cores keep their own copies.

---

### Dependency

* `common`: Common Libraries and Functions
* `emmc`: TrimUI internal eMMC probe module
* `external`: Third party dependencies fetched and built from source
* `input`: Input service and per device input drivers
* `module`: Frontend menu system modules
* `mugl`: 32-bit GLES2 forwarder for TrimUI devices
* `mux`: Display library that draws every menu through SDL, see [`mux/README.md`](mux/README.md)
* `retro`: LibRetro core host
* `terminal`: Mustard Terminal emulator, settings menu and on-screen keyboard
* `tooling`: Build and development helpers
* `vendor`: Bundled third party source and licence files
* `video`: Wasabi media player

The `common` source tree is grouped into `base`, `compat`, `config`, `content`, `display`, `generated`, `platform`,
`runtime`, `saver`, `storage`, `tooling`, and `ui`. See [`common/README.md`](common/README.md) for ownership and migration rules. Its Makefile uses explicit
source groups so adding a file does not silently alter `libmuxcom.so`.

### Independent

* `mubattery`: Background battery monitor daemon
* `mucredits`: Supporter Credits
* `mudisp`: Display and HDMI output control
* `mudns`: Local network discovery over multicast DNS
* `mufbset`: Customised framebuffer resolution switcher
* `muhotkey`: Global Hotkey System
* `muinput`: Input service and remote input socket
* `mulink`: Direct Link daemon for cable connections between devices
* `mulog`: System log viewer
* `mulookup`: Content Name Lookup
* `muremap`: Background input remap daemon
* `murgb`: RGB LED and MCU controller daemon
* `muscreen`: Remote View screen streamer
* `musplash`: Standalone PNG splash screen
* `mususpend`: Suspend and wake helper
* `muswitch`: Launches content directly
* `mutop`: SUSHI, a read-only process and system monitor for terminals
* `muvarctl`: Configuration value store control
* `muverify`: Signed manifest verification
* `muwarn`: First Install Disclaimer Message
* `muweb`: Landing page web server, catalogue and save management API
* `muxcharge`: Charging Information Screen
* `muxfrontend`: Main Frontend Specific Runner
* `muxmedia`: Wasabi media player
* `muxmessage`: Information and Progress Screen
* `muxretro`: Pickles, the LibRetro core host
* `muxterm`: Mustard Terminal

### Modules

* `muxactivity`: Activity Tracker Information
* `muxapp`: Application List
* `muxappcon`: Application Control Manager
* `muxarchive`: Archive Manager
* `muxassign`: Assignable System/Core for Content
* `muxbackup`: Device Backup Menu
* `muxbtall`: Bluetooth Device List
* `muxbtcon`: Bluetooth Connection Manager
* `muxbtdev`: Bluetooth Device Information
* `muxcollect`: Content Collection Manager
* `muxconfig`: Configuration Menu
* `muxconnect`: Connectivity Menu
* `muxcontrol`: Content Control Scheme Selector
* `muxcore`: Core Management
* `muxcustom`: Customisation Menu
* `muxdanger`: Dangerous Settings
* `muxdetail`: Device Details
* `muxdevice`: Device Settings
* `muxdistemp`: Display Colour Temperature
* `muxgov`: System Governor Selector
* `muxhdmi`: HDMI Configuration
* `muxhistory`: Content History Menu
* `muxinfo`: Information Menu
* `muxinstall`: First Time Install Menu
* `muxkiosk`: Kiosk Mode Management
* `muxlanguage`: Language Selector
* `muxlaunch`: Main Menu
* `muxlink`: Direct Link Settings
* `muxlogo`: Boot Logo Selector
* `muxnetadv`: Advanced Network Settings
* `muxnetprofile`: Network Profile Manager
* `muxnetproxy`: Network Proxy Settings
* `muxnetscan`: Network SSID Scanner
* `muxnetwork`: Network Configuration
* `muxoption`: Content Explorer Options
* `muxorder`: Content Sort Order
* `muxpass`: Passcode Screen
* `muxpasscfg`: Passcode Configuration
* `muxpicker`: Customisation Package Selector
* `muxplore`: Content Explorer
* `muxpower`: Power Settings
* `muxprofile`: Settings Profiles
* `muxraopt`: RetroArch Options
* `muxremap`: Button Remapping
* `muxrgb`: RGB LED Settings
* `muxrgbzone`: RGB LED Zone Settings
* `muxrtc`: Date and Time
* `muxsearch`: Content Search
* `muxshare`: Shared Frontend Module State
* `muxshot`: Screenshot Viewer
* `muxsort`: Sorting Settings
* `muxsoundfont`: Soundfont Selector
* `muxspace`: Disk Usage Information
* `muxsplash`: Simple PNG Based Splash Screen
* `muxstorage`: Storage Migrate/Sync Information
* `muxtag`: Content Tag Manager
* `muxtask`: Task Toolkit
* `muxtester`: Input Tester
* `muxtext`: Basic Text File Viewer
* `muxtheme`: Theme Picker
* `muxthemedown`: Custom Theme Download
* `muxthemefilter`: Custom Theme Filter
* `muxthird`: Third Party Licences
* `muxtimezone`: Timezone Selector
* `muxtweakadv`: Advanced Settings
* `muxtweakgen`: General Settings
* `muxwebcode`: Web Dashboard Code
* `muxwebserv`: Web Services

### Shared parts of a screen

These keep every screen working the same way, so use them in place of your own:

| Function         | Header                 | What it does              |
|------------------|------------------------|---------------------------|
| `setup_nav`      | `common/ui/footer.h`   | Lists the footer buttons  |
| `nav_show_text`  | `common/ui/footer.h`   | Changes one footer button |
| `dialogue_ask`   | `common/ui/dialogue.h` | Asks a question           |
| `leave_settings` | `module/muxshare.h`    | Closes a settings screen  |
| `toast_message`  | `common/ui/common.h`   | Shows a short notice      |

A acts, B goes back, X resets or removes and Y is the second action.

Text on screen is listed in `common/display/language.c`. Labels and buttons use
Title Case, notices use sentence case and neither ends with a full stop.

---

## SUSHI

SUSHI (System Usage, Statistics, and Hardware Insight) is a read-only process and system monitor for terminals.

- The executable is `mutop`.
- The frontend build places it in `bin/mutop`.
- It installs to `/opt/muos/frontend/mutop`.
- It is one C file with no library beyond the C library.
- It needs a terminal, such as SSH or Mustard Terminal.
- It does not draw to the framebuffer or the frontend.
- It never changes settings, sends signals or writes to `/proc`, `/sys` or MustardOS state files.

### Running

```sh
mutop
mutop -s mem
mutop -1
mutop -e /dev/input/event3
```

- `-1` prints one plain-text snapshot without a terminal.
- `-s cpu|mem|pid|name` sets the first sort.
- `-e` reads a controller from an evdev node without grabbing it.

### Keys

- Space refreshes the counters and the process list.
- `c`, `m`, `p` and `n` sort by CPU, memory, PID and name.
- `r` reverses the sort.
- Up, Down, `j` and `k` move the selection.
- Page Up, Page Down, `g` and `G` move by a page or to the top and bottom.
- Enter or `d` shows the selected process details.
- `x` switches between process names and full command lines.
- `o` switches between all processes and MustardOS processes only.
- `t` shows more or fewer per-core CPU bars.
- `h` opens help.
- `q` quits.
- Esc closes the details or help, then quits.

### Controller keys

- The D-pad Up and Down move the selection.
- The D-pad Left and Right and the shoulder buttons change the sort.
- A shows the details.
- B goes back or quits.
- Start refreshes.
- Select switches the MustardOS filter.

### Figures

- The process count covers process leaders only.
- Kernel threads are left out.
- Threads are counted in a separate total.
- 100% CPU means one fully busy core.
- A multi-threaded process can go above 100%.
- The first snapshot compares against a 200 ms baseline.
- Each refresh compares against the previous snapshot.
- RAM use is `MemTotal - MemAvailable`.
- Process memory is RSS.
- Shared pages mean process memory does not add up.
- The MustardOS filter matches `/opt/muos/` programs and the `mux`, `muvar`, `muhotkey` and `pickles` names.

### Status line sources

- `/run/muos/is_idle` gives the idle flag.
- `/run/muos/overlay.disable` gives the overlay flag.
- `/run/muos/network.status` gives the network status.
- `/run/muos/storage/theme/active` gives the active theme.
- `/opt/muos/config/system/debug_mode` gives the debug flag.
- `/sys/firmware/devicetree/base/model` gives the device name, with the hostname as a fallback.
- `/sys/class/power_supply/*` gives the battery level and status.
- `/sys/class/thermal/thermal_zone0/temp` gives the temperature of the first thermal zone.
- `/sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq` gives the CPU0 frequency.
- Missing values show as `--`.
- Small terminals hide some core bars and table columns.

## Third Party Libraries

### Bundled In This Repository

#### [PlutoSVG](https://github.com/sammycage/plutosvg)

Compact SVG rendering library written in C. Used to parse and render SVG icons for list and grid view glyphs, with scaling driven by the custom image
decoder in `mux`. Bundles [PlutoVG](https://github.com/sammycage/plutovg), the 2D vector graphics canvas and rasteriser it is built on.

- PlutoSVG Version: 0.0.8
- PlutoVG Version: 1.3.3
- Author: Samuel Ugochukwu
- License: MIT
- Location: `vendor/plutosvg/`

#### [mdns](https://github.com/mjansson/mdns)

Header-only multicast DNS and DNS-SD implementation used by the `mudns` local discovery helper.

- Revision: `a569c475`
- License: Public domain
- Location: `vendor/mdns/`

#### [json.c](https://github.com/tidwall/json.c)

Single-file C library for parsing JSON. Used throughout the codebase to read language translation files, configuration data, and API responses.

- Author: Josh Baker
- License: MIT
- Location: `vendor/json/`

#### [minic](https://github.com/univrsal/minic)

Minimal C INI file parser. Used for reading and writing `.ini` configuration files.

- Author: univrsal
- License: BSD 2-Clause
- Location: `vendor/mini/`

#### [QR Code generator](https://www.nayuki.io/page/qr-code-generator-library)

C library that turns text into QR codes. Used for the web dashboard login screen.

- Version: 1.8.0
- Author: Project Nayuki
- License: MIT
- Location: `vendor/qrcodegen/`

#### [miniz](https://github.com/richgeldreich/miniz)

Single-file C library for deflate/inflate, zlib-compatible compression, and ZIP archive reading and writing. Used to extract downloaded ZIP archives.

- Version: 11.3.0
- License: MIT (portions also released as public domain / Unlicense)
- Location: `vendor/miniz/`

#### [xxHash](https://github.com/Cyan4973/xxHash)

Extremely fast non-cryptographic hash algorithm. Used to compute file checksums for content verification.

> **Note:** xxHash is non-cryptographic and is not resistant to deliberate collision attacks. It is suited for detecting
> accidental data corruption (content
> verification) but must not be used for tamper detection or cryptographic integrity verification.

- Version: 0.8.3
- Author: Yann Collet
- License: BSD 2-Clause
- Location: `vendor/xxhash/`

#### [stb_truetype](https://github.com/nothings/stb)

Single-header C library for TrueType font parsing and glyph rasterisation. Used by `mux` to load and draw the menu fonts.

- Version: 1.26
- Author: Sean Barrett
- License: Public domain
- Location: `vendor/stb/stb_truetype.h`

#### [stb_image_write](https://github.com/nothings/stb)

Single-header C library for writing PNG, BMP, TGA, JPEG, and HDR image files. Used to capture and save screenshots from the framebuffer.

- Version: 1.16
- Author: Sean Barrett
- License: Public domain
- Location: `vendor/stb/stb_image_write.h`

---

### Fetched At Build Time

These are not kept in the repository. `external/build.sh` downloads a pinned release, verifies its SHA-256, and builds a trimmed static copy into
`external/prefix/$DEVICE`. Versions and checksums are pinned at the top of each
`external/<name>.sh`.

#### [FFmpeg](https://ffmpeg.org)

Audio and video decoding for theme wallpapers, the screensaver, the boot logo, and content video previews. Built with
`--disable-everything` plus only the MP4 demuxer and the handful of decoders `common/platform/video.c` uses.

- Version: 9.0.1
- License: LGPL 2.1 or later
- Build: `external/ffmpeg.sh`

#### [libarchive](https://libarchive.org)

Multi-format archive reading. Used read-only by muxretro for content stored in archives. Compression codecs are detected per sysroot, since they are not present
everywhere.

- Version: 3.8.9
- License: BSD 2-Clause
- Build: `external/libarchive.sh`

#### [OpenSSL](https://openssl.org)

TLS, hashing and signature verification for Network Play and achievement accounts. Built statically so the 1.1 and 3.x split across device rootfs images stops
mattering.

- Version: 3.5.7 (LTS branch)
- License: Apache 2.0
- Build: `external/openssl.sh`

#### [rcheevos](https://github.com/RetroAchievements/rcheevos)

RetroAchievements client, hashing and libretro memory helper. Desktop integration and the RetroAchievements integration DLL sources are excluded.

- Version: 12.4.0
- License: MIT
- Build: `external/rcheevos.sh`

#### [Mojibake](https://github.com/zaerl/mojibake)

Unicode text processing library covering normalisation, collation, and case mapping without external dependencies. Used for locale-aware, Unicode-correct
natural sorting of content and file lists.

- Version: 0.3.6
- Author: Francesco Bigiarini
- License: MIT
- Build: `external/mojibake.sh`
