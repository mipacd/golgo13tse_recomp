# Experimental Dreamcast build

The KallistiOS target remains under development. Scrolling artifacts, cutscene
blocks and maze trap performance still need real-hardware verification and fixes.
It is not part of the accepted desktop release. Filters and FM audio are disabled
for this reduced target; the optional 3D maze uses the hardware renderer.

## Console release builder (Linux/WSL)

Console releases provide **`Golgo13-<version>-console-builder.py`** and its SHA256
checksum. The script is self-contained: download that one script, install
Python 3.8+, Git, and Docker Engine/Desktop with Linux containers, then run it
from Linux or WSL. Docker must already be running and usable by your account.
In WSL, enable Docker Desktop integration for your distribution.

```sh
python3 Golgo13-<version>-console-builder.py \
  --rom '/path/to/golgo13tse.nes' --dreamcast

# Optionally include the supported decensor IPS on your personal disc:
python3 Golgo13-<version>-console-builder.py \
  --rom '/path/to/golgo13tse.nes' --ips '/path/to/decensor.ips' \
  --dreamcast --jobs 4 --output './my-console-builds'
```

Replace `<version>` with the downloaded filename. WSL can use `/mnt/c/...` paths
or quoted Windows paths. Paths with spaces are supported. The ROM must be the
unmodified North American iNES release; the script validates it before building.
It also validates the optional IPS against the content supported by the game.

The builder fetches the project from GitHub at its embedded release commit,
downloads the pinned KallistiOS Docker image and required source dependencies,
extracts PRG/CHR data locally, and builds a Dreamcast CDI. No separate SDK, CMake,
compiler, asset extractor, pip packages, or project checkout is required on the
host. Host prerequisites are checked; the script does not install system packages
or change Docker permissions.

Outputs go into a fresh `dreamcast-<commit>-...` folder under `console-builds/`
(or `--output`), including `Golgo13-Native.cdi`, ELF/map files, licenses,
`BUILD-INFO.txt`, and `SHA256SUMS.txt`. Workspaces and logs are retained under
`~/.cache/golgo13-console/`, or `--work-dir`. The dependency cache is reused;
source and input staging are fresh on every invocation. Your original files are
never modified. Without `--ips`, no patch is staged or included. With it,
`decensor.ips` is available on the disc; enable **Decensor** in the remaster menu.

The same builder also supports `--vita` for a [ROM-free Vita VPK](vita-builds.md);
combine `--dreamcast --vita` to build both. `--ref` selects another tag/commit/branch, and
`--repository` supports a fork or local development repository. Source overrides
must support the builder protocol; older incompatible revisions are rejected.
The repository
copy at `tools/build-consoles.py` defaults to `main`; release copies default to
the exact commit from which they were packaged.

The generated CDI contains your game data and optional patch. Public console
release assets are the **builder script and checksum**, without a ROM, IPS,
prebuilt disc, SDK, or third-party source.

## Maintainer packaging

```sh
python3 tools/package_console_builder.py --ref "$(git rev-parse HEAD)"
```

This writes the standalone script and checksum into `out/packages/`, without
compiling a game or reading a ROM/IPS. The console-builder workflow attaches
those two files to an already published release. Manual workflow runs produce
an Actions artifact only; neither path creates a release. All console targets
share this single release deliverable.
Commit and push the selected source revision before distributing a builder;
the script fetches that revision from GitHub rather than bundling the checkout.

## Building from an existing checkout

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
Set `GOLGO_NATIVE_DC_IPS=/path/to/patch.ips` to include an optional patch when
using that lower-level script directly. The standalone builder validates and
stages this input automatically.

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
