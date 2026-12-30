#!/usr/bin/env bash
# Linux/WSL host with an existing OSXCross toolchain and macOS SDK.
set -euo pipefail
cd "$(dirname "$0")/.."
: "${OSXCROSS_ROOT:?Set OSXCROSS_ROOT to the OSXCross target directory}"
: "${OSXCROSS_TARGET:?Set OSXCROSS_TARGET, e.g. x86_64-apple-darwin22.4}"
: "${OSXCROSS_SDK:?Set OSXCROSS_SDK to the MacOSX.sdk directory}"
export PATH="$OSXCROSS_ROOT/bin:$PATH"
architectures="${GOLGO_MACOS_ARCHITECTURES:-x86_64;arm64}"
cmake --preset macos-cross "-DCMAKE_OSX_ARCHITECTURES=$architectures" "$@"
cmake --build --preset macos-cross --parallel "${JOBS:-3}"
cpack --config out/macos-cross/CPackConfig.cmake
IFS=';' read -r -a archs <<< "$architectures"
"$OSXCROSS_ROOT/bin/$OSXCROSS_TARGET-lipo" out/macos-cross/src/native/golgo13 -verify_arch "${archs[@]}"
python3 tools/verify_desktop_release.py --checksums out/packages/Golgo13-*-macos-*.tar.gz
