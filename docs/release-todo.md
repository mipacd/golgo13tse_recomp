# Initial release status and TODO

- Scope: Windows x64, Linux x64 and macOS Intel/Apple Silicon.
- No-argument startup reads a supported ROM beside the executable. Optional
  external patch: `decensor.ips`. No extracted assets are shipped.
- Project-authored code is MIT licensed; dependency notices ship separately.
- [Validation results](desktop-validation.md) distinguish executed builds from
  the cross-compiled universal macOS package that still needs runtime verification.
- Before publishing: complete playthrough acceptance and test rendering, audio,
  input, saving and patch switching on clean target machines.
- macOS signing/notarization and installers are not configured.
- Settings/saves currently require a writable folder beside the executable.
- Dreamcast release work is **TODO/deferred**: scrolling seams, missing/wrong
  cutscene blocks, trap performance and pending r6 physical tests. Preserve the
  `docs/dreamcast-*` diagnostics. The existing CDI is not an accepted release.
- The console builder supports Dreamcast and Vita. Vita native/16:9 gameplay has
  passed hardware testing near 60 FPS; 3D mazes are disabled on Vita. Dreamcast
  retains the rendering/performance limitations above.
- 3DS, Switch and Win98/32-bit releases remain TODO.
