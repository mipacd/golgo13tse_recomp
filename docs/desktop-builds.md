# Desktop builds and release packaging

## Requirements

Use CMake 3.21+, Ninja and a C++17 compiler. Windows supports current MSVC or
MinGW-w64; Linux uses GCC or Clang; macOS uses Xcode command-line tools.
The initial presets target 64-bit systems (Windows 10+ for the Windows package).
Run Windows commands in a developer
terminal for MSVC, or with MinGW-w64 on PATH. Win98/32-bit remains separate TODO.

Release presets fetch SDL2 **2.32.10** from its official release and validate its
SHA256. For offline builds, configure with
`-DGOLGO_SDL2_ARCHIVE=/absolute/path/SDL2-2.32.10.tar.gz`.
The FM synthesizer and shader image decoder are fetched in the same way, at the
exact revisions/hashes in `dependencies.json`. See [dependency downloads](dependencies.md)
for prefetching, cache reuse and offline configuration.
SDL2, YMFM and the C++ runtime are linked statically in release builds. Linux
still requires its system C library and desktop/audio drivers. No ROM or IPS
is needed to build. Developer builds can use an installed SDL2 package instead.

## Native builds

Choose `windows`, `linux` or `macos` for these commands:

```sh
cmake --preset linux
cmake --build --preset linux --parallel 3
cpack --config out/linux/CPackConfig.cmake
python3 tools/verify_desktop_release.py --checksums out/packages/*.tar.gz
```

Windows packages are ZIP; Linux/macOS packages are tar.gz. Packages and SHA256
sidecars go in `out/packages/`. CPack installs an explicit list of release inputs;
do not zip the working directory. The macOS preset produces a universal
Intel/Apple Silicon executable targeting macOS 11+. Builds are unsigned;
signing/notarization is not configured.

On Ubuntu 22.04, install the dependencies listed in
[`tools/desktop/Dockerfile`](../tools/desktop/Dockerfile), or use that container:

```sh
docker build -t golgo-desktop-builder:22.04 -f tools/desktop/Dockerfile tools/desktop
docker run --rm --init -v "$PWD:/work" golgo-desktop-builder:22.04 cmake --preset linux
docker run --rm --init -v "$PWD:/work" golgo-desktop-builder:22.04 cmake --build --preset linux --parallel 3
docker run --rm --init -v "$PWD:/work" golgo-desktop-builder:22.04 cpack --config out/linux/CPackConfig.cmake
```

Docker Desktop supports the same workflow from Windows. In PowerShell use
`${PWD}` if your Docker CLI needs it. Do not reuse CMake output directories
between host toolchains or different source locations. Keep `--init` when running
Xvfb in Docker: its readiness notification expects a parent process other than
PID 1.

## Cross-compilation

Linux to Windows uses MinGW-w64, included in the container above:

```sh
cmake --preset windows-cross
cmake --build --preset windows-cross --parallel 3
cpack --config out/windows-cross/CPackConfig.cmake
```

Linux to macOS requires an installed
[OSXCross toolchain](https://github.com/tpoechtrager/osxcross) and an Apple SDK
you are permitted to use. Neither is redistributed here. Set:

```sh
export OSXCROSS_ROOT=/opt/osxcross/target
export OSXCROSS_TARGET=x86_64-apple-darwin23 # match your installed wrapper
export OSXCROSS_SDK=/opt/osxcross/target/SDK/MacOSX14.sdk
cmake --preset macos-cross
cmake --build --preset macos-cross --parallel 3
cpack --config out/macos-cross/CPackConfig.cmake
```

Use an `arm64-apple-darwin...` wrapper for an arm64-only build. With an OSXCross
installation supporting both architectures, the convenience script produces a
universal Intel/Apple Silicon package:

```sh
bash tools/build-macos-cross.sh
```

It uses the three environment variables above, verifies both architectures in
the binary, and writes the package/checksum to `out/packages/`. Set
`GOLGO_MACOS_ARCHITECTURES=x86_64` or `arm64` for a single architecture.
Native macOS CI also produces a universal package. The toolchain file does not
include an SDK or replace runtime testing on a Mac.
Linux Clang also needs its Darwin compiler runtime. Complete OSXCross's
`build_compiler_rt.sh` setup and follow the installation commands it prints;
otherwise SDL's availability checks may fail to link with a missing
`__isPlatformVersionAtLeast` symbol. The cross toolchain uses Darwin libtool to
create universal static archives; ordinary ar archives of fat objects do not
provide the required architecture-specific symbol indexes.

Windows builds from macOS may use an installed MinGW-w64 toolchain with the
same preset; pass `-DGOLGO_MINGW_ROOT=/path/to/target/sysroot` if installed
outside `/usr` and put the cross-compiler wrappers on PATH.

## Tests and startup acceptance

```sh
cmake --preset desktop-tests
cmake --build --preset desktop-tests --parallel 3
ctest --preset desktop-tests
```

Tests requiring private extracted data are disabled when `assets/prg.bin` and
`assets/chr.bin` are absent; synthetic tests still run. Visual/input tests need
a desktop context; Linux CI uses Xvfb. ROM validation also runs if the supported
`golgo13tse.nes` is present at the source root.

Extract each release into a clean folder. Check `--help`/`--version` without a
ROM, then put a supported ROM beside the executable and launch from a different
current directory. `--hidden --realtime --frames 120` is a bounded startup/audio
smoke run. Verify Decensor is unavailable without a patch and selectable with a
valid `decensor.ips`; confirm its saved preference and unchanged ROM contents.
Never include the test ROM/IPS in the final archive.

The GitHub workflow builds native desktop packages and a Linux to Windows cross
build, runs ROM-free tests, verifies archives and uploads artifacts. It does not
publish a GitHub Release. It runs once this tree is in a Git repository pushed
to your chosen remote.

## Source archives and local files

`python3 tools/package_desktop_source.py` creates a source ZIP using the same
`source-files.json` allowlist as Git. It includes code, maintained documentation,
and required build/test tools. Local reference notes, one-off analysis scripts,
ROMs, patches, extracted assets, saves, binaries, dependencies and SDKs are
excluded. See [repository contents](repository-content.md) for the policy and
how to add a necessary file. A source archive downloads its dependencies when
configured, just like a checkout.
CPack's recursive source generator is explicitly blocked; it does not honor
`.gitignore` and must not be used to archive a tree containing private game data.
Use CPack for public desktop binary releases.
