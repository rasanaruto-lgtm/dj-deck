#!/bin/bash
# PORTMASTER: djdeck.zip, DJDeck.sh

LOG=/tmp/djdeck_launch.log
: > "$LOG"
exec >>"$LOG" 2>&1
echo "== $(date) DJDeck launch =="
echo "arg0=$0  cwd=$(pwd)"

XDG_DATA_HOME=${XDG_DATA_HOME:-$HOME/.local/share}

if [ -d "/opt/system/Tools/PortMaster/" ]; then
  controlfolder="/opt/system/Tools/PortMaster"
elif [ -d "/opt/tools/PortMaster/" ]; then
  controlfolder="/opt/tools/PortMaster"
elif [ -d "$XDG_DATA_HOME/PortMaster/" ]; then
  controlfolder="$XDG_DATA_HOME/PortMaster"
else
  controlfolder="/roms/ports/PortMaster"
fi
echo "controlfolder=$controlfolder"

source $controlfolder/control.txt
source $controlfolder/device_info.txt
[ -f "${controlfolder}/mod_${CFW_NAME}.txt" ] && source "${controlfolder}/mod_${CFW_NAME}.txt"
get_controls

GAMEDIR=/$directory/ports/djdeck
echo "directory=$directory  GAMEDIR=$GAMEDIR  CFW=$CFW_NAME"
cd "$GAMEDIR" || { echo "cd failed"; exit 1; }
echo "pwd=$(pwd)"

# muOS exposes only the "mali" SDL video driver. Other CFWs let PortMaster pick
# the right one, so only force it there.
case "${CFW_NAME:-}" in
  *[Mm][Uu][Oo][Ss]*) export SDL_VIDEODRIVER=mali ;;
esac
export LD_LIBRARY_PATH="$GAMEDIR/libs.${DEVICE_ARCH}:$LD_LIBRARY_PATH"
export SDL_GAMECONTROLLERCONFIG="$sdl_controllerconfig"
$ESUDO chmod 666 /dev/uinput 2>/dev/null

# Pick the binary built for this device's architecture.
ARCH="${DEVICE_ARCH:-$(uname -m)}"
case "$ARCH" in
  aarch64|arm64) ARCH=aarch64 ;;
  armv7*|armv8l|armhf) ARCH=armhf ;;
esac
BIN="$GAMEDIR/dj_deck.$ARCH"
[ -x "$BIN" ] || BIN="$GAMEDIR/dj_deck.aarch64"
echo "arch=$ARCH bin=$BIN"

pm_platform_helper "$BIN" >/dev/null
echo "starting app $(date +%s)"
"$BIN" --music="$GAMEDIR/assets/music"
EXTCODE=$?
echo "app exited rc=$EXTCODE $(date +%s)"

$ESUDO kill -9 $(pidof gptokeyb2) 2>/dev/null
$ESUDO kill -9 $(pidof gptokeyb) 2>/dev/null
pm_finish

exit $EXTCODE
