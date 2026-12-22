# Experimental Dreamcast build

The KallistiOS target remains under development. Scrolling artifacts, cutscene
blocks and maze trap performance still need real-hardware verification and fixes.
It is not part of the accepted desktop release. Filters and FM audio are disabled
for this reduced target; the optional 3D maze uses the hardware renderer.

## Build a local CDI

Install Docker and Python 3 on the host. Supply your supported, unmodified ROM
and extract local test/build data:

```sh
python3 extract_assets.py golgo13tse.nes assets
```

On Windows, run from the project root in PowerShell:

```powershell
./tools/build-dreamcast.ps1
```

The script uses a pinned KallistiOS toolchain image and produces
`dist/Golgo13-Dreamcast-Native/Golgo13-Native.cdi`, the ELF/map, license notices
and checksums. The toolchain image must provide KOS, its CMake wrappers, and
`mkdcdisc`. With those tools installed directly, run
`bash tools/dreamcast/build.sh` from the project root instead.

The CDI includes your extracted game data and is for your local use. It is
excluded from Git and the public source package.

## Diagnostics

`tools/build-dreamcast.ps1 -Diagnostics` enables hardware diagnostics. The native
wrapper also supports `-Demo`, `-SkipGpuProbes`, and focused GPU/actor probes.
GPU probes that require annotated storage also need local captures and connected
dialogue fixtures; those private files are not supplied in the repository.
The CMake diagnostic targets and their C++ sources are retained.

Keep 480p as the baseline for testing. 720p output remains unverified and may
lose signal with some display adapters. VMU output and controller feedback are
implemented, but hardware compatibility and performance still require testing.
