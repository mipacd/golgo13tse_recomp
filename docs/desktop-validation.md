# Desktop release validation

Current release candidate: **0.1.1**. These checks validate packaging and startup;
they do not establish a complete campaign playthrough or full platform parity.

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
The macOS configurations remain unverified on a Mac.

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
