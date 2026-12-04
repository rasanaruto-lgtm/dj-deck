#!/usr/bin/env bash
# Build DJ Deck. Honours BUILD_DIR and SDL2_PREFIX.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD="${BUILD_DIR:-$ROOT/build}"

ARGS=(-S "$ROOT" -B "$BUILD" -DCMAKE_BUILD_TYPE=Release)
if [[ -n "${SDL2_PREFIX:-}" ]]; then
  ARGS+=(-DSDL2_PREFIX="$SDL2_PREFIX")
fi

cmake "${ARGS[@]}"
cmake --build "$BUILD" -j"$(nproc 2>/dev/null || echo 4)"

echo "built: $BUILD/dj_deck"
