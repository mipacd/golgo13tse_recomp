# Desktop release validation

Current release candidate: **0.1.3**. These checks validate packaging and startup;
they do not establish a complete campaign playthrough or full platform parity.

## 0.1.3 console builder and Vita validation

- The standalone Linux/WSL console builder supports Dreamcast and PS Vita with
  pinned container toolchains and dependency hashes. Users supply their own ROM
  and optional IPS; the release distributes the builder rather than game data.
- PS Vita hardware testing confirmed the integer-resolution GPU canvas removes
  the reported vertical seams. Across 136 diagnostic reports, sustained widescreen
  ground gameplay measured 59.0?59.9 FPS; aerial and underwater gameplay measured
  59.9 FPS. No renderer errors were recorded. One early mixed menu/gameplay
  interval measured 43 FPS; these interval statistics do not measure every frame.
- Vita batches scene tiles once, scales the finished canvas once, and skips the
  unused native software raster on extended frames. Independent GPU/CPU picture
  comparisons include 960x544 scaling and verify that presentation does not alter
  game saves. Native fallback, display, input, settings and save checks passed.
- Vita defaults NES A/B to Cross/Circle and restricts settings to its capabilities:
  Native/16:9, Mono/Stereo, no GLSL filters, no FM audio and no 3D mazes. Release
  builds omit the performance logger and framebuffer sampler; error-only logging
  remains available. Indexed LiveArea images are checked before VPK completion.
- macOS runtime testing, signing and notarization remain outstanding. Dreamcast
  retains its documented hardware rendering/performance limitations.

## 0.1.2 pause rendering and VSync

- Original pause CHR splits now occur at rows 64 and 168, including the serial
  mapper-write settling rows. This removes wrong-bank pixels on row 63 and the
  white line on rows 166–167. The supplied Act 2 pause state was independently
  rendered in FCEUX; native and reference foreground masks agree throughout the
  artwork area (excluding the reference emulator's OSD and masked right edge).
- Connected death/retry/pause checks compare CPU pixels with independent GPU
  tile rendering, then save/load and resume with identical continuation/audio.
- Display settings expose independent VSync On/Off. Match Refresh remains the
  interpolation preference. A fixed update accumulator controls game speed in
  every real-time mode; VSync supplies presentation pacing only.
- V19 settings store VSync explicitly. Older Match Refresh profiles retain their
  formerly implicit VSync. Menu tests exercise independent toggles, rejected
  changes, persistence, migration, and 50–360 Hz simulation cadence.
- Windows: all four focused suites passed (death/retry/pause, refresh, settings,
  and real SDL input/menu integration). The extracted release ran 120 updates
  with audio in about two seconds while presenting 239 frames with Match Refresh,
  demonstrating that extra presentation frames do not advance the game.
- Linux: the curated source archive built and packaged successfully. The native
  executable passed its version check and a 120-update audio/display startup run
  under Xvfb with the supplied ROM.
- The universal Mac package rebuilt successfully and passed architecture,
  macOS 11 deployment-target, system-library, executable-permission, and archive
  checks. Mac runtime testing remains outstanding. All three desktop packages
  have SHA256 sidecars under `out/packages/`.

## 0.1.1 macOS universal cross-build

`out/packages/Golgo13-0.1.1-macos-universal.tar.gz` and its SHA256 sidecar have
been generated from the curated source ZIP in Debian WSL. This is a successful
cross-build and package inspection, not a Mac runtime test.

- Intel `x86_64` and Apple Silicon `arm64` slices are present in one executable.
  Both Mach-O deployment targets are macOS 11.0.
- SDL2, FM rendering and GLSL shaders are enabled. SDL and project libraries are
  linked statically; all 20 dynamic dependencies in each slice are system
  libraries/frameworks. No external SDL or compiler-runtime dylib is needed.
- The executable and `Play Golgo 13.command` preserve executable permissions.
  The 16-file package passes the desktop release-content audit, with no ROM,
  IPS, extracted game data, SDK or development artifacts included.
- Toolchain: LLVM/Clang 19.1.7, OSXCross 3.2.2 at commit
  `76d9dc15fec98fb87ec3dab9701251a8a37f3bd7`, and macOS SDK 13.3 with SHA256
  `518e35eae6039b3f64e8025f4525c1c43786cc5cf39459d609852faf091e34be`.
  The matching LLVM Darwin compiler runtime was built and installed in the
  toolchain. SDK/toolchain sources remain outside the repository/source package.
- Clang caught a keyboard-scancode narrowing conversion; its explicit cast now
  matches the controller-binding conversion. The OSXCross rules now use Darwin
  libtool to create correctly indexed universal libraries.

The package is not Developer ID signed or notarized. Rendering, audio, controller
input, saving and patch switching still need verification on actual Macs.
The native Apple-toolchain CI configuration has not been executed here.

## 0.1.1 graphics corrections

- The SDL window reports `Golgo 13: Top Secret Episode`; the input/window test
  verifies the actual created window title.
- Power-on and death-return titles retain portrait graphics through row 161,
  using the marker's first opaque row. Both rendering paths agree, including
  the previously corrupted lower face/nose.
- The helicopter's original `$0C` palette index is retained and displays as
  blue-teal RGB `(24,60,94)`. All 480 entries outside the cyan family are
  byte-identical to 0.1.0, preserving existing sky and brick colors.
- Windows: fourteen renderer/input/settings/save/display checks and two
  opening/color checks passed. The death-return title regression passed.
- Linux: all **25 ROM-free tests passed**, with 43 data-dependent tests disabled.
  Separate supplied-asset opening and death-return title regressions also passed.
- Extracted Windows/Linux packages completed the 6,000-frame title capture and
  120 paced frames with audio submission. Their title PPM files match exactly.
  The Windows helicopter/title captures also match the integration-test output.
- Source and binary documentation audits found no obsolete component references.
  Original development notes remain in a local archive outside the distribution.

See [opening graphics](opening-graphics.md) for the marker provenance and palette
calibration. Updated packages and SHA256 files are under `out/packages/`.
The macOS package remains unverified at runtime on a Mac.

## Dependency download validation

The source ZIP now excludes dependency implementations. Normal configuration
uses the pins in `dependencies.json` and a verified ignored cache. Validation
for this build-system change includes:

- Successful online prefetch of all pins and reuse with offline mode enabled.
- Four Windows policy tests passing, including missing/corrupt offline archives,
  forbidden cache locations and already tracked vendor files in a temporary Git
  repository. Linux passes three tests; its Git fixture is skipped because that
  build container does not install Git.
- Windows release build/package with the original `vendor/` directory absent.
  FM audio, instruments, shader pipeline and integer-portability tests passed.
- Extracted vendor-free source ZIP compiled and packaged on Linux using only
  the verified archives. Its integer-portability check passed.
- The retained console video library compiled against its fetched module and
  project-owned adapter. This is a compile check, not console release acceptance.

The original vendor copies are preserved only under ignored
`.local/vendor-before-dependency-downloads/`. No Git metadata was present during
that dependency migration. The subsequent source-content audit found an empty
Git index and verified the allowlist against Git's actual ignore behavior.
CI requires both index audits before building release artifacts.

## Original 0.1.0 platform validation

| Build | Result |
| --- | --- |
| Windows x64, native MinGW-w64/UCRT | Built and packaged; extracted game ran 120 paced frames with audio submission, from a different working directory. |
| Linux x64, GCC 11 / Ubuntu 22.04 container | Built from the source-only archive; extracted game ran 120 paced frames with audio submission under Xvfb/Mesa. |
| Windows x64, cross-compiled on Linux with MinGW-w64 | Built and packaged; extracted cross binary ran 120 paced frames with audio submission on Windows. |
| macOS universal, native Apple toolchain | Preset and CI job configured; not executed here. |
| macOS, OSXCross | Toolchain and preset configured; not executed here because no Apple SDK/toolchain is installed. |

All three executed startup runs were approximately 60 FPS. These were short
opening-sequence smoke runs, not measurements of every game mode. Windows imports
were inspected: SDL and GCC runtime DLLs are not dependencies; Windows system
libraries and the Universal CRT remain system requirements.

## Regression evidence

- Linux source-only build: **24 tests passed, zero failed**. Another 42 tests
  were disabled because they require private ROM-derived assets. GPU shader,
  shader preset/pipeline, input, settings, save-format and audio tests ran.
- Windows ROM loader, real-ROM compatibility, optional content, settings and
  input: **5/5 passed**.
- Windows GPU shader and SDL input regressions after portable test fixes:
  **2/2 passed**. The SDL suite covers menu input, pause, mapping, autofire,
  shader chains, refresh timing and persistence.
- External IPS fixture: patched text/graphics, **13 act entries / 7,800 updates**
  and exact cross-setting save continuation passed. SDL host checks also passed
  with the valid external patch, persisted selection and missing-patch fallback.
- Packaged Windows executable started with executable-relative `decensor.ips`
  and an enabled saved preference; the ROM's SHA256 remained unchanged.
- Missing-ROM launch returns an actionable error. Help/version work without a
  ROM. Archive checks confirm no ROM, IPS, extracted assets or runtime DLLs.
- Recursive CPack source packaging is blocked and was tested to fail before
  copying local files; the explicit source archive tool remains the supported path.

## Reproducible inputs and outputs

SDL2 2.32.10 source archive SHA256:
`5f5993c530f084535c65a6879e9b26ad441169b3e25d789d83287040a9ca5165`.
Build commands, native presets, cross toolchains and container dependencies are
documented in [desktop-builds.md](desktop-builds.md).

Current artifacts are under `out/packages/`, with SHA256 sidecars. Superseded
0.1.0 packages, including the cross-compiled Windows artifact and the extracted
test folder, are preserved under `.local/desktop-releases/0.1.0/`.
Build/test logs remain local under `build-cycle-root/`.
The final source ZIP is checked against the source tree used for Linux builds,
excluding generated output directories.

Generated root binaries, DLLs, captures, hashes and the accidental in-source
CMake cache were moved to `.local/root-artifacts/` with a hash manifest. User ROM,
IPS patch, annotated saves and historical build directories were preserved.

## Remaining acceptance

Run the macOS CI job and test on an actual Mac before calling that platform
verified. Complete clean-machine and campaign acceptance before publishing a
stable release. Dreamcast remains deferred as recorded in
[release-todo.md](release-todo.md). Nothing has been published or pushed remotely.
