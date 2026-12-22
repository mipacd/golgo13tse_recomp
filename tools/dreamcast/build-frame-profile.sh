#!/usr/bin/env bash
set -euo pipefail
export PATH="$KOS_BASE/utils/build_wrappers:$KOS_CC_BASE/bin:${DC_TOOLS_BASE:-/opt/toolchains/dc/bin}:$PATH"
label="${1:?Specify baseline or candidate label}"
case "$label" in baseline|candidate) ;; *) exit 2 ;; esac
out="/work/build-dreamcast-native/frame-profile-$label"
mkdir -p "$out"
cmake -S /work -B /work/build-dreamcast-native/console -DCMAKE_TOOLCHAIN_FILE="$KOS_BASE/utils/cmake/dreamcast.toolchain.cmake" \
  -DCMAKE_BUILD_TYPE=Release -DGOLGO_BACKEND=native -DBUILD_TESTING=OFF -DGOLGO_NATIVE_DC_FRAME_PROFILE=ON
cmake --build /work/build-dreamcast-native/console --target golgo13-native-frame-profile --parallel 4
cp /work/build-dreamcast-native/console/src/native/dreamcast/golgo13-native-frame-profile.elf "$out/matching.elf"
cp /work/src/native/sidescroll_sprites.cpp "$out/sidescroll_sprites.cpp"
mkdcdisc -e "$out/matching.elf" -f /work/assets/prg.bin -f /work/assets/chr.bin \
  -f /work/build-native-game/native-captures.bin \
  -f /work/build-native-game/src/native/dialogue-restore/native-dialogue-conversation.g13s \
  -f /work/build-native-game/src/native/dialogue-restore/native-dialogue-sign.g13s \
  -n 'NATIVE FRAME PROFILE' -m -I -o "$out/probe.cdi"
