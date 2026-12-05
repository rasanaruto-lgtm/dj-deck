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
mkdir -p "$STAGE/assets/music" "$STAGE/assets/breaks"

install -Dm755 "$BUILD/dj_deck" "$STAGE/dj_deck.$ARCH"
cp -r "$ROOT/assets/fonts" "$STAGE/assets/"
cp "$ROOT/assets/music/README.md" "$STAGE/assets/music/README.md"
cp "$ROOT/assets/breaks/README.md" "$STAGE/assets/breaks/README.md"
cp "$ROOT/port/port.json" "$ROOT/port/gameinfo.xml" "$ROOT/port/dj_deck.gptk" "$STAGE/"
install -Dm755 "$ROOT/port/DJDeck.sh" "$DIST/DJDeck.sh"

# Optional: bundle the device SDL libraries so the port does not depend on the
# system SDL version. Point LIBS_DIR at a folder containing libSDL2*.so*.
if [[ -n "${LIBS_DIR:-}" && -d "$LIBS_DIR" ]]; then
  mkdir -p "$STAGE/libs.$ARCH"
  cp -a "$LIBS_DIR"/libSDL2*.so* "$STAGE/libs.$ARCH/" 2>/dev/null || true
  # The loader asks for the SONAME, not the dev symlink name.
  [[ -f "$STAGE/libs.$ARCH/libSDL2.so" ]] && \
    cp -f "$STAGE/libs.$ARCH/libSDL2.so" "$STAGE/libs.$ARCH/libSDL2-2.0.so.0"
  [[ -f "$STAGE/libs.$ARCH/libSDL2_ttf.so" ]] && \
    cp -f "$STAGE/libs.$ARCH/libSDL2_ttf.so" "$STAGE/libs.$ARCH/libSDL2_ttf-2.0.so.0"
  # Keep only the SONAME-named copies (what the loader actually opens).
  rm -f "$STAGE/libs.$ARCH/libSDL2.so" "$STAGE/libs.$ARCH/libSDL2_ttf.so"
  echo "bundled SDL libs from $LIBS_DIR -> libs.$ARCH"
fi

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
