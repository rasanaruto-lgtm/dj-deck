#!/usr/bin/env bash
# Lay out a PortMaster zip in dist/. Honours BUILD_DIR and ARCH.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD="${BUILD_DIR:-$ROOT/build}"
DIST="$ROOT/dist"
STAGE="$DIST/djdeck"

ARCH="${ARCH:-$(uname -m)}"
case "$ARCH" in
  aarch64|arm64) ARCH=aarch64 ;;
  armv7*|armv8l|armhf) ARCH=armhf ;;
esac

if [[ ! -x "$BUILD/dj_deck" ]]; then
  echo "no binary at $BUILD/dj_deck - run scripts/build.sh first" >&2
  exit 1
fi

rm -rf "$DIST"
mkdir -p "$STAGE/assets/music"

install -Dm755 "$BUILD/dj_deck" "$STAGE/dj_deck.$ARCH"
cp -r "$ROOT/assets/fonts" "$STAGE/assets/"
cp "$ROOT/assets/music/README.md" "$STAGE/assets/music/README.md"
cp "$ROOT/port/port.json" "$ROOT/port/gameinfo.xml" "$ROOT/port/dj_deck.gptk" "$STAGE/"
install -Dm755 "$ROOT/port/DJDeck.sh" "$DIST/DJDeck.sh"

python3 - "$DIST" <<'PY'
import os, sys, zipfile
dist = sys.argv[1]
out = os.path.join(dist, "djdeck.zip")
with zipfile.ZipFile(out, "w", zipfile.ZIP_DEFLATED) as z:
    for base, _, files in os.walk(dist):
        for f in files:
            if f == "djdeck.zip":
                continue
            path = os.path.join(base, f)
            z.write(path, os.path.relpath(path, dist))
print("packaged:", out)
PY

echo "staged in $STAGE"
