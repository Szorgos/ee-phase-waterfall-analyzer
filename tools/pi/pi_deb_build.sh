#!/bin/bash
# Aqulify arm64 .deb csomag készítése Raspberry Pi OS-re (Debian 13 „trixie” alapú), a Pi-n magán
# (vagy az emulált arm64-es környezetben).
#
# Használat (a Pi-n, a tároló gyökeréből):
#   sudo apt install --no-install-recommends build-essential cmake ninja-build pkg-config xz-utils dpkg-dev \
#        fakeroot git python3 curl ca-certificates libpipewire-0.3-dev libfftw3-dev libsystemd-dev libasound2-dev \
#        libgtk-3-dev libwebkit2gtk-4.1-dev libepoxy-dev libwayland-dev libxcb1-dev
#   bash tools/pi/pi_deb_build.sh [a motor forrásmappája, alap: a tároló gyökere] [git-ref, alap: HEAD] [kimeneti mappa]
#
# Mit csinál: a megadott ref tiszta másolatából (git archive) a meglévő debian/ csomagolással épít
# (dpkg-buildpackage -b: fordítás, a közös tesztek, telepítés, .deb). A beszéd-zajcsökkentés betanított
# RNNoise-modellje nincs a tárolóban: a szkript a tools/fetch_rnnoise.sh-val tölti le (rögzített sha256), mint az
# asztali csomagok. Ha a gépen nincs curl / wget, AQ_RNNOISE_TAR=<előre letöltött rnnoise_0.2+ds.orig.tar.xz>;
# a modell nélküli csomag csak AQ_NO_RNNOISE=1 megadásával épül.
# Csomagrevízió (ugyanannak a verziónak az újraépítése, hogy az apt frissítésnek lássa): AQ_PI_REV=2 → 2.3.0-2~pi1.
set -euo pipefail
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
SRC="${1:-$REPO_ROOT}"
REF="${2:-HEAD}"
OUT="${3:-$PWD/pi-deb}"
WORK="$(mktemp -d /tmp/aq-pi-build.XXXXXX)"
trap 'rm -rf "$WORK"' EXIT

[ "$(dpkg --print-architecture)" = "arm64" ] || echo "FIGYELEM: nem arm64-es rendszer ($(dpkg --print-architecture))" >&2
git -C "$SRC" archive --format=tar "$REF" | tar -x -C "$WORK"
echo "Forrás: $(git -C "$SRC" rev-parse --short "$REF") -> $WORK"
cd "$WORK"
# RNNoise-modell (a debian/rules a debian/rnnoise_0.2+ds.orig.tar.xz-ből bontja ki)
RNN_TAR="debian/rnnoise_0.2+ds.orig.tar.xz"
if [ "${AQ_NO_RNNOISE:-0}" = "1" ]; then
  echo "FIGYELEM: AQ_NO_RNNOISE=1 – a csomag RNNoise-modell (beszéd-zajcsökkentés) nélkül épül"
elif [ -n "${AQ_RNNOISE_TAR:-}" ]; then
  [ "$(sha256sum < "$AQ_RNNOISE_TAR" | cut -d' ' -f1)" = "db2718ee4a0b294bfbbe198fe94aabfdc8cd0d77cb9cd95d76c7a818ad805f0b" ] \
    || { echo "HIBA: az AQ_RNNOISE_TAR sha256-ja nem a várt"; exit 1; }
  cp "$AQ_RNNOISE_TAR" "$RNN_TAR"
  echo "RNNoise: $AQ_RNNOISE_TAR"
else
  bash "$SCRIPT_DIR/../fetch_rnnoise.sh" "$RNN_TAR" \
    || { echo "HIBA: az RNNoise-modell nem tölthető le (AQ_RNNOISE_TAR=<fájl> vagy AQ_NO_RNNOISE=1)"; exit 1; }
fi
# A nyilvános debian/changelog lemaradhat a motor verziójától (a debian/rules ellenőrzi az egyezést):
# a munkamásolatban a csomag verziója a CMakeLists.txt verziója lesz, „~pi1” utótaggal, a mostani szerzőcímmel.
AUTHOR="Szorgos <291709182+Szorgos@users.noreply.github.com>"
CMV="$(sed -n '1,10s/^ *VERSION \([0-9][0-9.]*\)$/\1/p' CMakeLists.txt | head -1)"
[ -n "$CMV" ] || { echo "HIBA: a CMakeLists.txt verziója nem olvasható"; exit 1; }
REV="${AQ_PI_REV:-1}"
[[ "$REV" =~ ^[1-9][0-9]*$ ]] || { echo "HIBA: az AQ_PI_REV pozitív egész legyen"; exit 1; }
{ printf 'aqulify (%s-%s~pi1) unstable; urgency=medium\n\n  * Raspberry Pi (arm64) csomag a %s forrásból.\n\n -- %s  %s\n\n' \
    "$CMV" "$REV" "$(git -C "$SRC" rev-parse --short "$REF")" "$AUTHOR" "$(date -R)"; cat debian/changelog; } > debian/changelog.new
mv debian/changelog.new debian/changelog
sed -i "s|^Maintainer: .*|Maintainer: $AUTHOR|" debian/control
# Emulált (QEMU) környezetben a test_dsp valós idejű CPU-mérése értelmetlen (az emuláció sokszor lassabb):
# AQ_EMULALT=1 esetén a csomagkészítés ezt az egy tesztet kihagyja. A valódi Pi-n ne add meg: ott a mérés
# mutatja meg, mit bír a Pi.
if [ "${AQ_EMULALT:-0}" = "1" ]; then
  sed -i 's/test_core test_dsp test_matrix/test_core test_matrix/; s/ test_hires_b test_src_ref;/;/' debian/rules
  grep -q 'test_core test_matrix' debian/rules || { echo "HIBA: a debian/rules tesztlistája nem a várt"; exit 1; }
  echo "FIGYELEM: emulált környezet – a test_dsp, a test_hires_b és a test_src_ref (valós idejű sebességmérés) kihagyva"
fi
# Választható, visszavonható rendszerhangoló szkript (aqulify-tune) és eltávolításkori visszaállítás (prerm):
cp "$SCRIPT_DIR/aqulify-tune.sh" debian/aqulify-tune.sh
cat > debian/prerm <<'EOF'
#!/bin/sh
set -e
case "$1" in
    remove|deconfigure)
        if [ -f "${AQ_SYSROOT:-}/var/lib/aqulify-tune/state" ] && command -v aqulify-tune >/dev/null 2>&1; then
            aqulify-tune disable >/dev/null 2>&1 || true
        fi
        ;;
esac
# A bejelentkezés nélküli futást csak teljes eltávolításkor vonjuk vissza (frissítéskor marad), és csak ha mi kapcsoltuk be
if [ "$1" = "remove" ] && [ -x /usr/lib/aqulify/aqulify-linger ]; then
    /usr/lib/aqulify/aqulify-linger disable || true
fi
exit 0
EOF
# Bejelentkezés nélküli futás (lingering, tools/pi/linger.sh): képernyő nélküli Pi-n enélkül az SSH bezárásakor a
# systemd leállítja az aqulify.service felhasználói szolgáltatást. A postinst bekapcsolja, a prerm visszavonja.
cp "$SCRIPT_DIR/linger.sh" debian/aqulify-linger.sh
# A felület alapértékei (tools/pi/ui-defaults.sh): Raspberry Pi-n a postinst megírja az /etc/aqulify/ui-defaults.conf
# fájlt (graphics=low, alacsony grafika), ha még nincs ott; a helyi ablak ezt adja át a felületnek. Purge-kor törlődik.
bash "$SCRIPT_DIR/test-ui-defaults.sh" >/dev/null || { echo "HIBA: a tools/pi/test-ui-defaults.sh nem sikerült"; exit 1; }
cp "$SCRIPT_DIR/ui-defaults.sh" debian/aqulify-ui-defaults.sh
[ "$(tail -n 1 debian/postinst)" = "exit 0" ] || { echo "HIBA: a debian/postinst nem 'exit 0'-val végződik"; exit 1; }
{ sed '$d' debian/postinst; cat <<'EOF'
# Raspberry Pi: az Aqulify bejelentkezés nélkül is fusson (loginctl enable-linger a telepítő felhasználónak)
if [ "$1" = "configure" ] && [ -x /usr/lib/aqulify/aqulify-linger ]; then
    /usr/lib/aqulify/aqulify-linger enable || true
fi
# Raspberry Pi: a felület alapból alacsony grafikával induljon (csak ha a fájl még nincs ott)
if [ "$1" = "configure" ] && [ -x /usr/lib/aqulify/aqulify-ui-defaults ]; then
    /usr/lib/aqulify/aqulify-ui-defaults apply || true
fi
exit 0
EOF
} > debian/postinst.new
mv debian/postinst.new debian/postinst
[ "$(tail -n 1 debian/postrm)" = "exit 0" ] || { echo "HIBA: a debian/postrm nem 'exit 0'-val végződik"; exit 1; }
{ sed '$d' debian/postrm; cat <<'EOF'
# Teljes eltávolításkor (purge) a felület alapérték-fájlja is törlődik (nem conffile, ezért a dpkg magától nem törölné).
# A segédszkript ekkor már nincs meg, ezért a törlés itt helyben van.
if [ "$1" = "purge" ]; then
    rm -f /etc/aqulify/ui-defaults.conf
    rmdir /etc/aqulify 2>/dev/null || true
fi
exit 0
EOF
} > debian/postrm.new
mv debian/postrm.new debian/postrm
chmod 755 debian/aqulify-tune.sh debian/prerm debian/aqulify-linger.sh debian/aqulify-ui-defaults.sh debian/postinst debian/postrm
sed -i 's|\(\tinstall -m 755 debian/postrm \$(D)/DEBIAN/postrm\)|\1\n\tinstall -m 755 debian/aqulify-tune.sh $(D)/usr/bin/aqulify-tune\n\tinstall -m 755 debian/prerm $(D)/DEBIAN/prerm\n\tinstall -D -m 755 debian/aqulify-linger.sh $(D)/usr/lib/aqulify/aqulify-linger\n\tinstall -D -m 755 debian/aqulify-ui-defaults.sh $(D)/usr/lib/aqulify/aqulify-ui-defaults|' debian/rules
grep -Fq $'\tinstall -D -m 755 debian/aqulify-linger.sh $(D)/usr/lib/aqulify/aqulify-linger' debian/rules || { echo "HIBA: az aqulify-linger telepítése nem került be a debian/rules fájlba"; exit 1; }
grep -Fq $'\tinstall -D -m 755 debian/aqulify-ui-defaults.sh $(D)/usr/lib/aqulify/aqulify-ui-defaults' debian/rules || { echo "HIBA: az aqulify-ui-defaults telepítése nem került be a debian/rules fájlba"; exit 1; }
grep -Fq 'aqulify-linger enable' debian/postinst || { echo "HIBA: a lingering nem került be a debian/postinst fájlba"; exit 1; }
grep -Fq 'aqulify-ui-defaults apply' debian/postinst || { echo "HIBA: a felület alapértéke nem került be a debian/postinst fájlba"; exit 1; }
grep -Fq 'rm -f /etc/aqulify/ui-defaults.conf' debian/postrm || { echo "HIBA: a felület alapérték-fájljának törlése nem került be a debian/postrm fájlba"; exit 1; }
grep -Fq $'\tinstall -m 755 debian/aqulify-tune.sh $(D)/usr/bin/aqulify-tune' debian/rules || { echo "HIBA: az aqulify-tune telepítése nem került be a debian/rules fájlba"; exit 1; }
grep -Fq $'\tinstall -m 755 debian/prerm $(D)/DEBIAN/prerm' debian/rules || { echo "HIBA: a debian/prerm telepítése nem került be a debian/rules fájlba"; exit 1; }
start=$(date +%s)
mkdir -p "$OUT"
rc=0
dpkg-buildpackage -us -uc -b > "$OUT/build.log" 2>&1 || rc=$?
grep -E "FIGYELEM|MINDEN TESZT|sikertelen|HIBA|error:" "$OUT/build.log" | tail -20 || true
[ "$rc" -eq 0 ] || { echo "HIBA: a csomagkészítés nem sikerült (kód: $rc, napló: $OUT/build.log)"; exit 1; }
if [ "${AQ_NO_RNNOISE:-0}" != "1" ] && grep -q "^FIGYELEM: nincs RNNoise-modell" "$OUT/build.log"; then
  echo "HIBA: a modell megvolt, mégis RNNoise nélkül épült (napló: $OUT/build.log)"; exit 1
fi
# a dpkg-deb a munkamappa szülőjébe teszi a csomagot
VER="$(dpkg-parsechangelog -S Version)"
mv "$(dirname "$WORK")/aqulify_${VER}_arm64.deb" "$OUT/"
echo "Kész ($(( $(date +%s) - start )) mp): $(ls "$OUT"/*.deb)"
