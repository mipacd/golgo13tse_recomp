#!/usr/bin/env bash
# GOLGO_CONSOLE_BUILDER_PROTOCOL=1
set -euo pipefail
cd "$(dirname "$0")/../.."
: "${VITASDK:?Run inside the pinned VitaSDK container or configure VITASDK}"
jobs="${GOLGO_NATIVE_BUILD_JOBS:-4}"
[[ "$jobs" =~ ^[1-9][0-9]*$ ]] || { echo "Build jobs must be positive" >&2; exit 1; }
build=build-vita
output="${GOLGO_NATIVE_VITA_OUTPUT:-dist/console/vita}"
patch="${GOLGO_NATIVE_VITA_IPS:-}"
if [[ -n "$patch" ]]; then patch="$(realpath "$patch")"; fi
cmake -S src/native -B "$build" -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$VITASDK/share/vita.toolchain.cmake" \
  -DCMAKE_BUILD_TYPE=Release -DGOLGO_PLATFORM=Vita -DVITA=ON \
  -DGOLGO_DEPENDENCY_CACHE="${GOLGO_NATIVE_DEPENDENCY_CACHE:-$PWD/out/dependencies}" \
  -DGOLGO_NATIVE_SDL=ON -DGOLGO_FETCH_SDL2=ON -DGOLGO_LOW_POWER=ON \
  -DGOLGO_NATIVE_FM=OFF -DGOLGO_NATIVE_SHADERS=OFF -DBUILD_TESTING=OFF \
  -DGOLGO_VITA_IPS="$patch"
cmake --build "$build" --parallel "$jobs"
mkdir -p "$output"
cp "$build/vita/Golgo13-Vita.vpk" "$output/"
cp "$build/vita/golgo13_native" "$output/golgo13-vita.elf"
cp "$build/golgo13-vita.map" "$output/"
cp docs/vita-builds.md "$output/README.md"
# These optional desktop synthesizers and shader implementations must not link.
if "$VITASDK/bin/arm-vita-eabi-nm" -C "$output/golgo13-vita.elf" | grep -E 'ymfm::|NativeFm|ShaderPipeline' >/dev/null; then
  echo "Unexpected desktop audio/shader dependency in Vita ELF" >&2
  exit 1
fi
echo "Vita package: $output/Golgo13-Vita.vpk"
