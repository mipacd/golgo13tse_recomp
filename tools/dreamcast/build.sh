#!/usr/bin/env bash
# Default KOS entry point. Reference generation is explicitly build-reference.sh.
set -euo pipefail
exec bash "$(dirname "$0")/build-native.sh" "$@"
