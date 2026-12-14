#!/bin/sh
# A felület rendszerszintű alapértékei a Pi-csomaghoz (/etc/aqulify/ui-defaults.conf).
#
# Raspberry Pi-n a felület alapból alacsony grafikával induljon (a tulajdonos döntése, 2026-12-11: „nem terhelhetjük
# a Pi-t. Kérdezze le a telepítő a rendszert.”). A csomag telepítésekor (postinst configure) ez a szkript megnézi a
# /proc/device-tree/model fájlt (ugyanaz a jel, mint a motor load::isRaspberryPi()-je), és ha „Raspberry Pi”
# szerepel benne, megírja az alapérték-fájlt. Más gépen nem ír semmit.
#
# A fájlt csak akkor írja, ha még nem létezik: a kézi módosítás (pl. graphics=full) frissítéskor megmarad. A helyi
# ablak (aqulify-gui) olvassa, és a felületnek adja át (window.__aqDefaults). A felhasználó választása a felületen
# erősebb ennél. Teljes eltávolításkor (purge) a Pi-csomag postrm-je törli (lásd pi_deb_build.sh).
#
# Használat (a csomag postinst-jéből, rootként):  ui-defaults.sh apply
# Teszteléshez: AQ_SYSROOT=<mappa> (az /etc alá ír), AQ_DT_MODEL=<modellfájl> (a /proc/device-tree/model helyett).

set -e
ROOT="${AQ_SYSROOT:-}"
ROOT="${ROOT%/}"
MODEL="${AQ_DT_MODEL:-/proc/device-tree/model}"
CONF="$ROOT/etc/aqulify/ui-defaults.conf"

is_pi() {
    [ -r "$MODEL" ] || return 1
    # a device-tree szövege NUL-lal zárul: a grep -a szövegként kezeli
    grep -aqF "Raspberry Pi" "$MODEL"
}

cmd_apply() {
    is_pi || return 0
    [ -e "$CONF" ] && return 0
    mkdir -p "$(dirname "$CONF")"
    cat > "$CONF" <<'EOF'
# Aqulify – a felület alapértékei ezen a gépen (a Raspberry Pi-csomag telepítője írta).
# Csak a gép saját ablakában (aqulify-gui) érvényes; a felületen választott beállítás erősebb ennél.
# graphics=low  → alacsony grafika (nincs árnyék és atmoszféra, kevesebb mozgás)
# graphics=full → teljes grafika
# A fájlt a csomagfrissítés nem írja felül.
graphics=low
EOF
    chmod 644 "$CONF"
    echo "Aqulify: Raspberry Pi – a felület alapból alacsony grafikával indul ($CONF)."
}

case "${1:-}" in
    apply) cmd_apply ;;
    *) echo "Használat: ui-defaults.sh apply" >&2; exit 1 ;;
esac
exit 0
