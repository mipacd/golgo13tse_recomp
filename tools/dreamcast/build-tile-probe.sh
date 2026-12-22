#!/usr/bin/env bash
# Optional diagnostic; keeps the game distributions and their ELFs untouched.
set -euo pipefail
export PATH="$KOS_BASE/utils/build_wrappers:$KOS_CC_BASE/bin:${DC_TOOLS_BASE:-/opt/toolchains/dc/bin}:$PATH"
label="${GOLGO_TILE_PROBE_LABEL:-baseline}"
[[ "$label" =~ ^[a-z0-9-]+$ ]] || exit 1
out="/work/build-dreamcast-native/tile-probe/$label"
mkdir -p "$out"
cmake -S /work -B /work/build-dreamcast-native/console \
  -DCMAKE_TOOLCHAIN_FILE="$KOS_BASE/utils/cmake/dreamcast.toolchain.cmake" \
  -DCMAKE_BUILD_TYPE=Release -DGOLGO_BACKEND=native -DBUILD_TESTING=OFF \
  -DGOLGO_NATIVE_DC_TILE_PROBE=ON
cmake --build /work/build-dreamcast-native/console --target golgo13-native-tile-probe --parallel 4
cp /work/build-dreamcast-native/console/src/native/dreamcast/golgo13-native-tile-probe.elf "$out/matching.elf"
mkdcdisc -e "$out/matching.elf" -n 'NATIVE GPU TILE PROBE' -m -o "$out/probe.cdi"
