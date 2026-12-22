#!/usr/bin/env bash
set -euo pipefail
export PATH="$KOS_BASE/utils/build_wrappers:$KOS_CC_BASE/bin:${DC_TOOLS_BASE:-/opt/toolchains/dc/bin}:$PATH"
out=/work/build-dreamcast-native/video-probe
cmake -S /work -B "$out/console" -DCMAKE_TOOLCHAIN_FILE="$KOS_BASE/utils/cmake/dreamcast.toolchain.cmake" \
  -DCMAKE_BUILD_TYPE=Release -DGOLGO_BACKEND=native -DBUILD_TESTING=OFF -DGOLGO_NATIVE_DC_VIDEO_PROBE=ON
cmake --build "$out/console" --target golgo13-native-video-probe --parallel 4
cp "$out/console/src/native/dreamcast/golgo13-native-video-probe.elf" "$out/matching.elf"
cp "$out/console/dependency-licenses/console-video.txt" "$out/DreamHAL-LICENSE"
mkdcdisc -e "$out/matching.elf" -n 'NATIVE GPU 720P PROBE' -m -o "$out/probe.cdi"
