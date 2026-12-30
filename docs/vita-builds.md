# PS Vita build

This port requires a homebrew-enabled PS Vita or PlayStation TV and VitaShell.
Native and 16:9 gameplay have been tested on a PS Vita. The tested widescreen
scenes ran at approximately 59?60 FPS; 3D mazes remain disabled on this target.

On Linux or WSL, install Python 3.8+, Git and Docker with Linux containers enabled,
then run the standalone console builder:

```sh
python3 build-consoles.py --rom /path/to/golgo13tse.nes --vita
# Optional user-supplied anticensorship patch:
python3 build-consoles.py --rom /path/to/golgo13tse.nes --ips /path/to/decensor.ips --vita
# Both supported consoles:
python3 build-consoles.py --rom /path/to/golgo13tse.nes --dreamcast --vita
```

The builder checks out the source, downloads a pinned VitaSDK Docker image and
SDL2 sources, and produces `Golgo13-Vita.vpk` under `console-builds/vita-*`.
It extracts the supplied ROM's assets into the package; no separate ROM file is
needed on the Vita. Install the VPK using VitaShell. Packages contain your game
data and should not be redistributed. No ROM or IPS is downloaded by the builder.
The optional IPS remains a separate, switchable file inside the installed app.
Decensor is disabled in the menu when no patch was supplied.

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
also extract `assets/prg.bin` and `assets/chr.bin`, then run
`bash tools/vita/build.sh` with `VITASDK` configured. Build products go into
`dist/console/vita/`. `GOLGO_NATIVE_VITA_IPS` optionally names a patch to package.
Dependencies are fetched into the normal ignored dependency cache, rather than
committed to the repository.

The repository builder fetches `main` by default. For new local changes, commit
and push the matching source before using GitHub, or use `--repository` and
`--ref` to select a local Git checkout/commit. Publishing a release is not required.
