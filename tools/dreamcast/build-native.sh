#!/usr/bin/env bash
# GOLGO_CONSOLE_BUILDER_PROTOCOL=1
# Native semantic build: extracted data only, no ROM generator/reference runtime.
set -euo pipefail
root="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$root"
export PATH="$KOS_BASE/utils/build_wrappers:$KOS_CC_BASE/bin:${DC_TOOLS_BASE:-/opt/toolchains/dc/bin}:$PATH"
build="$root/build-dreamcast-native"
out="$root/${GOLGO_NATIVE_DC_OUTPUT:-dist/Golgo13-Dreamcast-Native}"
jobs="${GOLGO_NATIVE_BUILD_JOBS:-4}"
if ! [[ "$jobs" =~ ^[1-9][0-9]*$ ]]; then echo 'GOLGO_NATIVE_BUILD_JOBS must be positive' >&2; exit 1; fi
cache="${GOLGO_NATIVE_DEPENDENCY_CACHE:-$root/out/dependencies}"
mkdir -p "$build" "$out"
test -f assets/prg.bin && test -f assets/chr.bin
content_files=(-f assets/prg.bin -f assets/chr.bin)
if test -n "${GOLGO_NATIVE_DC_IPS:-}"; then
  test -f "$GOLGO_NATIVE_DC_IPS"
  mkdir -p "$build/content"
  cp -- "$GOLGO_NATIVE_DC_IPS" "$build/content/decensor.ips"
  content_files+=(-f "$build/content/decensor.ips")
fi
demo=OFF
if test "${GOLGO_NATIVE_DC_DEMO:-0}" = 1; then demo=ON; fi
maze_probe=OFF
if test "$demo" = ON && test -f "$root/build-native-game/native-captures.bin"; then maze_probe=ON; fi
dialogue="$root/build-native-game/src/native/dialogue-restore"
sidescroll_probe=OFF
scalar_quads=OFF
if test "${GOLGO_NATIVE_DC_SCALAR_QUADS:-0}" = 1; then scalar_quads=ON; fi
if test "$maze_probe" = ON && test -f "$dialogue/native-dialogue-conversation.g13s" && test -f "$dialogue/native-dialogue-sign.g13s"; then sidescroll_probe=ON; fi
if test "${GOLGO_NATIVE_DC_SKIP_GPU_PROBES:-0}" = 1; then maze_probe=OFF; sidescroll_probe=OFF; fi
aim_probe=OFF
if test "${GOLGO_NATIVE_DC_ACTOR_AIM_PROBE:-0}" = 1; then aim_probe=ON; fi
if test "${GOLGO_NATIVE_DC_SIDESCROLL_ONLY:-0}" = 1; then
  test -f "$root/build-native-game/native-captures.bin"
  test -f "$dialogue/native-dialogue-conversation.g13s" && test -f "$dialogue/native-dialogue-sign.g13s"
  cmake -S . -B "$build/console" \
    -DCMAKE_TOOLCHAIN_FILE="$KOS_BASE/utils/cmake/dreamcast.toolchain.cmake" \
    -DCMAKE_BUILD_TYPE=Release -DGOLGO_BACKEND=native -DBUILD_TESTING=OFF \
    -DGOLGO_DEPENDENCY_CACHE="$cache" \
    -DGOLGO_NATIVE_DC_SIDESCROLL_PROBE=ON -DGOLGO_NATIVE_DC_SCALAR_QUAD_PROBE="$scalar_quads"
  cmake --build "$build/console" --target golgo13-native-sidescroll-probe --parallel "$jobs"
  probe="$build/sidescroll-gpu-probe"
  mkdir -p "$probe"
  cp "$build/console/src/native/dreamcast/golgo13-native-sidescroll-probe.elf" "$probe/matching.elf"
  sh-elf-nm -C "$probe/matching.elf" > "$probe/symbols.txt"
  if grep -E ' [[:alpha:]] (cyc_|hw_|.*NativeMachine::begin_cycle|.*NativePpu::dot|.*NativeApu::clock_cpu_cycle|.*ymfm::|OPLL_)' "$probe/symbols.txt" | grep -v ' hw_to_dma_addr$'; then
    echo 'Composition probe links a reference execution/audio component' >&2
    exit 1
  fi
  mkdcdisc -e "$probe/matching.elf" -f assets/prg.bin -f assets/chr.bin \
    -f "$root/build-native-game/native-captures.bin" \
    -f "$dialogue/native-dialogue-conversation.g13s" -f "$dialogue/native-dialogue-sign.g13s" \
    -n 'GOLGO NATIVE COMPOSITION TEST' -m -I -o "$probe/sidescroll-probe.cdi"
  exit 0
fi
cmake -S . -B "$build/console" \
  -DCMAKE_TOOLCHAIN_FILE="$KOS_BASE/utils/cmake/dreamcast.toolchain.cmake" \
  -DCMAKE_BUILD_TYPE=Release -DGOLGO_BACKEND=native -DBUILD_TESTING=OFF \
  -DGOLGO_DEPENDENCY_CACHE="$cache" \
  -DGOLGO_NATIVE_DC_DEMO="$demo" -DGOLGO_NATIVE_DC_TILE_PROBE=OFF -DGOLGO_NATIVE_DC_MAZE_PROBE="$maze_probe" -DGOLGO_NATIVE_DC_SIDESCROLL_PROBE="$sidescroll_probe" -DGOLGO_NATIVE_DC_SCALAR_QUAD_PROBE=OFF -DGOLGO_NATIVE_DC_ACTOR_AIM_PROBE="$aim_probe" \
  -DGOLGO_NATIVE_DC_DIAGNOSTICS="${GOLGO_NATIVE_DC_DIAGNOSTICS:-0}"
cmake --build "$build/console" --parallel "$jobs"
executable="$build/console/src/native/dreamcast/golgo13-native.elf"
sh-elf-size "$executable"
sh-elf-nm -C "$executable" > "$build/symbols.txt"
if grep -E ' [[:alpha:]] (cyc_|hw_|.*NativeMachine::begin_cycle|.*NativePpu::dot|.*NativeApu::clock_cpu_cycle|.*ymfm::|OPLL_|.*ShaderPipeline::|.*SdlShaderRenderer::|stbi_)' "$build/symbols.txt" | grep -v ' hw_to_dma_addr$'; then
  echo 'Native Dreamcast unexpectedly links a reference execution/audio component' >&2
  exit 1
fi
# hw_to_dma_addr is a KOS DMA utility, not the reference emulator. Check the
# linked object provenance as well so that the SDK exception stays narrow.
if grep -E 'vendor/nesrecomp|game_cyc|cpu6502_interp|vendor/stb|shader_pipeline.cpp|shader_preset.cpp' "$build/console/golgo13-native.map"; then
  echo 'Native Dreamcast links reference runtime objects' >&2
  exit 1
fi
cp "$executable" "$out/golgo13-native.elf"
cp "$build/console/golgo13-native.map" "$out/golgo13-native.map"
mkdcdisc -e "$out/golgo13-native.elf" "${content_files[@]}" \
  -n 'GOLGO 13 RECOMP' -m -I -o "$out/Golgo13-Native.cdi"
if test "$demo" = ON; then
  cp "$build/console/src/native/dreamcast/golgo13-native-demo.elf" "$out/golgo13-native-demo.elf"
  mkdcdisc -e "$out/golgo13-native-demo.elf" "${content_files[@]}" \
    -n 'GOLGO 13 NATIVE AUTO TEST' -m -I -o "$out/Golgo13-Native-Demo.cdi"
fi
if test "$maze_probe" = ON; then
  probe="$build/maze-gpu-probe"
  mkdir -p "$probe"
  cp "$build/console/src/native/dreamcast/golgo13-native-maze-probe.elf" "$probe/matching.elf"
  mkdcdisc -e "$probe/matching.elf" -f assets/prg.bin -f assets/chr.bin \
    -f "$root/build-native-game/native-captures.bin" -n 'GOLGO NATIVE GPU MAZE TEST' -m -I -o "$probe/maze-probe.cdi"
fi
if test "$sidescroll_probe" = ON; then
  side_probe="$build/sidescroll-gpu-probe"
  mkdir -p "$side_probe"
  cp "$build/console/src/native/dreamcast/golgo13-native-sidescroll-probe.elf" "$side_probe/matching.elf"
  mkdcdisc -e "$side_probe/matching.elf" -f assets/prg.bin -f assets/chr.bin \
    -f "$root/build-native-game/native-captures.bin" \
    -f "$dialogue/native-dialogue-conversation.g13s" -f "$dialogue/native-dialogue-sign.g13s" \
    -n 'GOLGO NATIVE COMPOSITION TEST' -m -I -o "$side_probe/sidescroll-probe.cdi"
fi
if test "$aim_probe" = ON; then
  probe="$build/actor-aim-probe"
  mkdir -p "$probe"
  cp "$build/console/src/native/dreamcast/golgo13-native-aim-probe.elf" "$probe/matching.elf"
  sh-elf-nm -C "$probe/matching.elf" > "$probe/symbols.txt"
  if grep -E ' [[:alpha:]] (cyc_|hw_|.*NativeMachine::begin_cycle|.*NativePpu::dot|.*NativeApu::clock_cpu_cycle|.*ymfm::|OPLL_|.*ShaderPipeline::|.*SdlShaderRenderer::|stbi_)' "$probe/symbols.txt" | grep -v ' hw_to_dma_addr$'; then
    echo 'Actor aim probe links a reference execution/audio component' >&2
    exit 1
  fi
  mkdcdisc -e "$probe/matching.elf" -f assets/prg.bin -f assets/chr.bin \
    -n 'GOLGO NATIVE ACTOR AIM TEST' -m -I -o "$probe/aim-probe.cdi"
fi
cp docs/dreamcast-builds.md "$out/README.md"
mkdir -p "$out/licenses"
cp "$build/console/dependency-licenses/console-video.txt" "$out/licenses/DreamHAL.txt"
for license in "$KOS_BASE/doc/license/LICENSE.KOS" "$KOS_BASE/doc/LICENSE" "$KOS_BASE/LICENSE" "$KOS_BASE/LICENSE.md" "$KOS_BASE/README.license" "$KOS_BASE/COPYING"; do
  if test -f "$license"; then cp "$license" "$out/licenses/KallistiOS.txt"; break; fi
done
artifacts=(golgo13-native.elf Golgo13-Native.cdi)
if test "$demo" = ON; then artifacts+=(golgo13-native-demo.elf Golgo13-Native-Demo.cdi); fi
(cd "$out" && sha256sum "${artifacts[@]}" > SHA256SUMS.txt)
