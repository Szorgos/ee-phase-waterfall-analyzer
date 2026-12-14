#!/usr/bin/env bash
# A tools/pi/ui-defaults.sh egységtesztje hamis gyökérrel és modellfájllal (root jogosultság nélkül).
# A Pi-csomag építése (pi_deb_build.sh) és az élő tesztek munkafolyamata is futtatja.
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
UD="$SCRIPT_DIR/ui-defaults.sh"
fail=0
pass=0
check() {
    local desc="$1"; shift
    if "$@"; then echo "  [OK]   $desc"; pass=$((pass + 1)); else echo "  [HIBA] $desc"; fail=$((fail + 1)); fi
}

T="$(mktemp -d /tmp/aq-ui-defaults.XXXXXX)"
trap 'rm -rf "$T"' EXIT
CONF="$T/root/etc/aqulify/ui-defaults.conf"
run() { env AQ_SYSROOT="$T/root" AQ_DT_MODEL="$1" sh "$UD" "$2"; }
# a valódi device-tree szöveg NUL-lal zárul
printf 'Raspberry Pi 5 Model B Rev 1.0\0' > "$T/model-pi5"
printf 'Raspberry Pi 4 Model B Rev 1.4\0' > "$T/model-pi4"
printf 'Radxa ROCK 5B\0' > "$T/model-mas"

echo "=== [1] Raspberry Pi: megírja ==="
run "$T/model-pi5" apply >/dev/null
check "a fájl létrejött" test -f "$CONF"
check "graphics=low szerepel benne" grep -qx "graphics=low" "$CONF"
check "csak egy beállítássor van" test "$(grep -cv '^#' "$CONF")" -eq 1
rm -rf "$T/root"
run "$T/model-pi4" apply >/dev/null
check "Pi 4-en is megírja" grep -qx "graphics=low" "$CONF"

echo "=== [2] Más gép: nem ír semmit ==="
rm -rf "$T/root"
run "$T/model-mas" apply >/dev/null
check "más ARM-gépen nincs fájl" test ! -e "$T/root/etc"
run "$T/nincs-ilyen-modell" apply >/dev/null
check "modellfájl nélkül (pl. PC) nincs fájl" test ! -e "$T/root/etc"
: > "$T/model-ures"
run "$T/model-ures" apply >/dev/null
check "üres modellfájlnál nincs fájl" test ! -e "$T/root/etc"

echo "=== [3] Frissítés: a kézi módosítás megmarad ==="
mkdir -p "$(dirname "$CONF")"
printf 'graphics=full\n' > "$CONF"
run "$T/model-pi5" apply >/dev/null
check "a kézi graphics=full érintetlen" test "$(cat "$CONF")" = "graphics=full"
# a felhasználó törli a fájlt: a következő frissítés újra létrehozza (a tulajdonos döntése, 2026-12-13)
rm -f "$CONF"
run "$T/model-pi5" apply >/dev/null
check "törlés után a frissítés újra létrehozza (graphics=low)" grep -qx "graphics=low" "$CONF"

check "ismeretlen parancs hibával tér vissza" bash -c "! env AQ_SYSROOT='$T/root' sh '$UD' valami 2>/dev/null"

echo "=== [4] A Pi-csomag hívja ==="
check "pi_deb_build: a postinst kiegészítés tartalmazza: aqulify-ui-defaults apply" grep -Fq "/usr/lib/aqulify/aqulify-ui-defaults apply" "$SCRIPT_DIR/pi_deb_build.sh"
check "pi_deb_build: a postrm purge-kor törli a fájlt" grep -Fq "rm -f /etc/aqulify/ui-defaults.conf" "$SCRIPT_DIR/pi_deb_build.sh"
check "a szkript telepítése a debian/rules-ba kerül" grep -Fq "debian/aqulify-ui-defaults.sh \$(D)/usr/lib/aqulify/aqulify-ui-defaults" "$SCRIPT_DIR/pi_deb_build.sh"

echo ""
if [ "$fail" -eq 0 ]; then
    echo "MINDEN TESZT SIKERES ($pass teszt, 0 hiba)"
else
    echo "TESZT SIKERTELEN ($pass sikeres, $fail hiba)"
    exit 1
fi
