# Golgo 13: Top Secret Episode Recomp

Play **Golgo 13: Top Secret Episode** with widescreen stages, exploration maps,
customizable controls, and optional visual and audio upgrades. This native C++17
recreation uses the graphics, sound, and other game data from your own NES ROM.

**Preview release:** the initial desktop release targets Windows, Linux, and
macOS. Campaign coverage and visual accuracy are still being improved.

## Remaster features

- **Widescreen stages:** choose 16:9 or 21:9 for ground, flying, and underwater
  sidescrolling, with extra scenery and a fixed HUD. Maze and pan/zoom gameplay
  keep their original proportions. Fill Screen restores scenery along the
  original masked edges.
- **Exploration maps:** uncover connected overworld rooms as you travel. Maze
  maps show explored passages, doors, stairs, traps, enemies, and your facing
  direction. Open a paused overlay or keep the maze map in the widescreen sidebar.
- **Optional 3D mazes:** hardware-rendered corridors with ceilings, lighting,
  and shading, while retaining the original 2D view as an option.
- **Standalone Maze Mode:** choose an original maze or a generated maze with
  Easy, Normal, or Hard difficulty. Timed runs have shareable passwords;
  Challenge Mode disables cheats and maps and remembers destroyed walls.
- **Play your way:** keyboard and controller remapping, an optional autofire
  button, supported controller vibration, difficulty options, a health bar,
  stage selection, and cheats. Remember Destroyed Maze Walls keeps blasted
  drop walls passable when backtracking.
- **Save and resume:** save slots, load slots, and optional autosaving.
- **Display and sound options:** windowed, borderless, and fullscreen display;
  separate VSync and Match Refresh options without speeding up gameplay; RetroArch-compatible
  GLSL shaders and multipass presets; original NES or FM audio rendering;
  mono, stereo, 5.1, and 7.1 output; and an optional maze turn audio fix.
- **Optional decensor patch:** switch patched text and graphics on or off
  without changing your ROM file.

## Screenshots

**Stage 1 ground gameplay in 16:9 widescreen**

![Stage 1 ground gameplay with an expanded widescreen view](docs/images/stage-1-widescreen.png)

**Original 2D maze rendering with the explored map in the 21:9 sidebar**

![Original 2D maze view centered in widescreen, with the maze map on the right](docs/images/maze-map-sidebar.png)

## Getting started

1. Extract the package for your operating system into a writable folder.
2. Place your **unmodified North American NES ROM** beside `golgo13.exe`
   (Windows) or `golgo13` (Linux/macOS). The recommended filename is
   **`golgo13tse.nes`**; other supported `.nes` filenames are also detected.
3. Launch the executable. On macOS, you can also use `Play Golgo 13.command`.
4. Press **Escape** to open the remaster menu and customize your settings.

Game data is loaded directly from the ROM. You do not need to extract assets,
install Python, or pass command-line arguments to play. Keep the supplied
`shaders/` directory beside the executable to use its shaders and presets.

Settings are stored in `native-input.cfg`, and saves are stored in
`native-saves/`, beside the executable. Keep this folder writable and back up
`native-saves/` when moving your installation.

### Optional decensor patch

Download the [Golgo 13 anticensorship IPS patch from Zophar's Domain](https://www.zophar.net/hacks/nes/golgo-13-top-secret-episode/Golgo-13-Top-Secret-Episode-anticensorship-IPS-ver--1287.html),
extract it if necessary, and rename the IPS file **`decensor.ips`**. Place it
beside the executable, then set **Decensor** to **On** in the remaster menu.
Leave your original ROM unpatched.

Without a supported `decensor.ips`, the setting is grayed out. The patch is
optional and is not included with the game or required to build the project.

A typical Windows installation looks like this:

```text
Golgo13/
  golgo13.exe
  golgo13tse.nes      <- your ROM
  decensor.ips        <- optional patch
  shaders/
```

### Default keyboard controls

| Action | Key |
| --- | --- |
| Move / NES D-pad | Arrow keys |
| NES A | Z |
| NES B | X |
| Start | Enter |
| Select | Right Shift |
| Remaster menu | Escape |
| Map overlay | Tab |

Use **Button Mapping** to change keyboard or controller bindings, including
the menu, map, and optional autofire button. To reproduce the maze screenshot,
select a widescreen **Aspect Ratio**, choose **Sidebar** for the maze map,
and leave 3D maze rendering off.

## Building from source

Install **CMake 3.21 or newer**, **Ninja**, and a **C++17 compiler**. Use an MSVC
developer terminal or MinGW-w64 on Windows, GCC/Clang on Linux, or the Xcode
command-line tools on macOS. Linux also needs the desktop development packages
listed in the [build guide](docs/desktop-builds.md).

Choose the preset matching your host: `windows`, `linux`, or `macos`.
For example, on Linux:

```sh
cmake --preset linux
cmake --build --preset linux --parallel 3
cpack --config out/linux/CPackConfig.cmake
```

Packages are written to `out/packages/`. Configuration downloads the enabled
third-party dependencies at pinned versions and verifies their hashes; their
source stays in the ignored build cache. No ROM or IPS is needed to compile.
See the [build guide](docs/desktop-builds.md) for platform requirements and
cross-compilation, or [dependency setup](docs/dependencies.md) for offline builds.
Contributor file selection is covered in [repository contents](docs/repository-content.md).

### Console builds

Console releases provide a standalone Python builder for Linux/WSL. Supply your
ROM for Dreamcast, an optional decensor IPS, and `--dreamcast`, `--vita`, or both;
it fetches the source, downloads the required toolchains/dependencies, and creates
your local Dreamcast CDI or ROM-free Vita VPK. Updated Vita-only builds need no
ROM at compile time; place `golgo13tse.nes` and optional `decensor.ips` in
`ux0:data/Golgo13Recomp/` before playing. See the [Dreamcast instructions](docs/dreamcast-builds.md)
and [Vita build instructions](docs/vita-builds.md) for prerequisites,
installation and controls. Native and 16:9 Vita gameplay have been tested on
hardware; 3D mazes remain disabled on Vita.

## Project status and license

Windows and Linux builds have been tested. A universal Intel/Apple Silicon
macOS 11+ package has been cross-compiled; runtime testing on a Mac is still
needed. Dreamcast and Vita builds are provided through the console builder.
Dreamcast has known rendering/performance issues; 3DS, Switch, and legacy Windows
releases remain work in progress. See [release status](docs/release-todo.md) and
[validation results](docs/desktop-validation.md) for current limitations.

Project-authored code is released under the [MIT License](LICENSE).
[Third-party notices](THIRD_PARTY_NOTICES.md) cover dependencies separately.
Game data and the optional patch are separate works; ROMs, extracted game assets,
and IPS patches are not distributed with this project.
