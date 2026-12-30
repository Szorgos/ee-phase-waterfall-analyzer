#!/usr/bin/env bash
# A linuxos ablak bezáró gombja, valódi ablakkal (window_close_live.py). Használat: window_close_live.sh <build-mappa>
# Külön hálózati névtérben fut: a gépen futó motor portjait nem éri el, és ugyanaz a port nála szabad.
set -u
BUILD=${1:-build}
HERE="$(cd "$(dirname "$0")" && pwd)"
if [ ! -x "$BUILD/aqulify-gui" ] || ! command -v xvfb-run >/dev/null 2>&1; then
    echo "[KIHAGYVA] nincs aqulify-gui vagy xvfb-run"; exit 0
fi
# A WAYLAND_DISPLAY nélkül a próbaablak nem kerül a felhasználó képernyőjére (WSLg)
exec unshare -rn env -u WAYLAND_DISPLAY GDK_BACKEND=x11 sh -c \
    'ip link set lo up && exec xvfb-run -a -s "-screen 0 1600x1000x24" dbus-run-session -- python3 -I "$0" "$1"' \
    "$HERE/window_close_live.py" "$BUILD"
