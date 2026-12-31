# PS Vita build

This port requires a homebrew-enabled PS Vita or PlayStation TV and VitaShell.
Native and 16:9 gameplay have been tested on a PS Vita. The tested widescreen
scenes ran at approximately 59?60 FPS; 3D mazes remain disabled on this target.

## Install and supply game data

Install `Golgo13-Vita.vpk` using VitaShell. The VPK contains the executable,
launcher artwork and licenses, with no ROM, extracted PRG/CHR or IPS patch.
Create this directory using VitaShell or FTP and copy your own files into it:

```text
ux0:data/Golgo13Recomp/
  golgo13tse.nes    required: unmodified North American NES ROM
  decensor.ips     optional: supported anticensorship IPS
```

The game reads and validates the ROM at startup without writing extracted assets
to storage. A missing or unsupported ROM displays a ROM-independent error screen;
release the launch button, then press Cross or Circle to close the app, correct
the file, and launch again. No game data is loaded
from the installed app's `app0:` directory. Existing saves and settings in the
separate data directory are preserved when installing this VPK over an older build.

The optional patch is read from `ux0:data/Golgo13Recomp/decensor.ips` and applied
in memory when Decensor is On. The setting is disabled when no valid patch is
available. Keep the ROM unpatched. Files added or replaced while the app is open
are loaded on the next launch. No ROM or IPS is downloaded by the app or builder.

## Build on Linux or WSL

Install Python 3.8+, Git and Docker with Linux containers enabled, then run the
updated standalone console builder. A Vita-only build needs no ROM or patch:

```sh
python3 build-consoles.py --vita
# Optional convenience copies, outside the VPK, ready to transfer to ux0:
python3 build-consoles.py --rom /path/to/golgo13tse.nes --ips /path/to/decensor.ips --vita
# Dreamcast still requires the ROM because its CDI contains game data:
python3 build-consoles.py --rom /path/to/golgo13tse.nes --dreamcast --vita
```

The builder checks out the source, downloads a pinned VitaSDK Docker image and
SDL2 sources, and produces `Golgo13-Vita.vpk` under `console-builds/vita-*`.
If `--rom` or `--ips` is supplied, convenience copies are placed separately under
that output folder's `ux0/data/Golgo13Recomp/`; copy those files to the Vita's
matching data directory. The VPK itself remains ROM-free. Output folders with
these optional user-supplied files contain game data and should not be redistributed.
The updated builder rejects source revisions that predate ROM-free Vita packaging.
Previously released builders retain the behavior of their pinned source versions.

## Controls

| Action | Default |
| --- | --- |
| Move / menu navigation | D-pad or left stick |
| NES A / menu accept | Cross |
| NES B | Circle |
| Start / Select | Start / Select |
| Remaster menu | Triangle |
| Map | L |
| Autofire | R |
| Menu back | Circle |

Controller buttons can be remapped in Button Mapping. Keyboard mapping is disabled.
The PS button retains its system function. Rumble is unavailable on the handheld;
the setting is enabled only if SDL reports a connected controller with rumble.

## Vita settings and storage

The display uses 960x544 output. Side-scrolling scenes offer Native or 16:9;
maze and assassination views remain centered. There is no 21:9 option, window
mode selector or variable refresh matching. VSync is available and starts enabled.
Audio offers NES rendering in Mono or Stereo; FM synthesizers and GLSL filters
are excluded from the executable and cannot be enabled in the menu.
3D mazes and their resolution selector are disabled on Vita for now, including
when loading preferences from an older build. Mazes use their original 2D view.
Widescreen side-scrolling tiles use a cache bounded to 4,096 tiles; only newly
needed tiles are decoded/uploaded. One GPU batch draws the 427x240 canvas at
integer tile coordinates, and the completed picture is scaled to the display
once to avoid fractional seams between tiles. No frame-history copies or
three-pass color masks are used. The unused native software picture is skipped
on extended frames; native scenes retain their original rendering.
Frame batching is explicitly enabled before renderer creation: selecting GXM
by name disables SDL's automatic batching otherwise, causing a GPU scene
submission for every tile copy.

Settings and saves are written to `ux0:data/Golgo13Recomp/`. Release builds
omit performance logging and framebuffer sampling. An error-only `log.txt` is
created if SDL reports an error or startup fails. Old default Square bindings
for NES B migrate to Circle;
other custom B bindings are preserved.
Removing or updating the app does not remove this separate data directory.
If reporting a problem, include any error log, the build's `BUILD-INFO.txt`, whether
you used Vita or PSTV, the scene/mode and the selected graphics/audio settings.

An earlier testing VPK used incompatible RGBA launcher images and could fail
installation with `0x8010113D`. Builds now generate 8-bit indexed PNGs and check
the actual packaged images before completing. Use the rebuilt VPK if you have
that earlier test package; no game-data or system-database changes are needed.

If an earlier VPK runs with audio but no game or menu video, use the rebuilt
VPK with the [upstream SDL GXM clipping fix](https://discourse.libsdl.org/t/sdl-sdl-render-vita-gxm-c-fixed-the-black-screen-due-to-zero-cliprect/66096).
The pinned renderer could replace its viewport with an empty clipping rectangle
even when clipping was disabled, hiding all draws. The release uses the corrected
renderer with frame batching enabled.

## Building an existing checkout

The standalone builder is the recommended route. Developers with VitaSDK can
also run `bash tools/vita/build.sh` with `VITASDK` configured. No ROM, extracted
assets or patch is required to compile or package. Build products go into
`dist/console/vita/`; game data must be copied to ux0 separately.
Dependencies are fetched into the normal ignored dependency cache, rather than
committed to the repository.

The repository builder fetches `main` by default. For new local changes, commit
and push the matching source before using GitHub, or use `--repository` and
`--ref` to select a local Git checkout/commit. Publishing a release is not required.
