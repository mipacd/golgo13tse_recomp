# Dependency downloads

The repository and source ZIP contain authored code, build instructions and
`dependencies.json`. Third-party implementations are downloaded during CMake
configuration, rather than stored in versioned source directories. Binary packages still
include the license notices required by the libraries they link.

## Normal build

Use the existing desktop presets. Configuration fetches only enabled inputs:
SDL2 for the source-built desktop host, YMFM for FM rendering, and stb for shader
lookup-image decoding. Reduced builds with FM/shaders disabled do not fetch those
libraries. The optional console video module is fetched only for the console
target, and is not a desktop dependency.
An installed SDL2 development package can be selected explicitly with
`-DGOLGO_FETCH_SDL2=OFF` for a development build.

Vita uses its own `sdl2_vita` pin: upstream SDL2 commit
`2956d55797751e9f032a9869ba4461532309cb48` (SDL 2.33 development branch),
which fixes GXM drawing with clipping disabled. The desktop SDL2 2.32.10 pin
is separate. Vita requires the source-built dependency and verifies that the
fix is present during configuration; it never falls back to an SDK copy that
could still have the black-screen bug. See the
[upstream fix](https://discourse.libsdl.org/t/sdl-sdl-render-vita-gxm-c-fixed-the-black-screen-due-to-zero-cliprect/66096).

Each download has a fixed release or full commit ID, an archive layout and a
SHA256 pin. Cached archives are checked again before use. No floating branch
or latest-version lookup is used by the build. `dependencies.json` is the single
source of pins and URLs.

## Prefetch and offline builds

```sh
cmake -P tools/fetch-dependencies.cmake
cmake --preset linux -DGOLGO_DEPENDENCIES_OFFLINE=ON
cmake --build --preset linux --parallel 3
```

The prefetch script defaults to desktop dependencies. For other development
targets, set `-DGOLGO_DEPENDENCY_SET=console`, `vita` or `all` before `-P`.
The `vita` set fetches only its SDL2 source; `console` includes both supported
console dependencies. Python is not required for the fetch step; Vita packaging
uses Python's standard library for launcher images and package validation.

The default cache is `out/dependencies/`, containing verified archives and
extracted source directories. You can copy its `archives/` directory to another
machine and configure offline; extracted sources will be recreated as needed.
To use a shared external cache, pass `-DGOLGO_DEPENDENCY_CACHE=/absolute/cache`
to both prefetch and configure commands. Caches inside the project must stay
under ignored `out/`; outside-project caches are also supported.

Individual pre-downloaded archives can be supplied as `GOLGO_SDL2_ARCHIVE`,
`GOLGO_SDL2_VITA_ARCHIVE`, `GOLGO_YMFM_ARCHIVE`, `GOLGO_STB_ARCHIVE` or `GOLGO_CONSOLE_VIDEO_ARCHIVE`.
They must match the manifest hashes. Missing offline inputs and hash mismatches
fail configuration with the affected archive identified. A failed checksum is
not accepted as a usable cache entry.

## Source control and licensing

`vendor/`, build output and download caches are ignored. The source packager
excludes implementations and checks its output. CI checks the Git index with
`tools/verify_dependency_policy.py --require-git`, rejecting already tracked
dependency/cache files even if an ignore rule was added afterward.

If a repository already tracks these files, removing them from its index is a
separate source-control change; ignore rules alone cannot do it. Do not rewrite
published history just to apply this policy to future commits.

The broader [source allowlist](repository-content.md) also keeps local reference
notes and one-off scripts out of Git and source archives.

The downloaded library licenses are copied into the build's
`dependency-licenses/` directory and used when packaging. Required copyright
and license notices remain in binary distributions. Project-specific console
integration stays in `src/platform/dreamcast/video_module.c`; downloaded source
is kept unmodified in the cache. The existing FM integer-portability additions
are project-owned snippets applied to a private `_deps/ymfm-portable` build copy.
Those snippets preserve the four-byte state format across distinct 32-bit types;
the downloaded header and archive are not edited.
