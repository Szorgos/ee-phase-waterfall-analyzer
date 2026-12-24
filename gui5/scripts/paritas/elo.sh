#!/usr/bin/env bash
# Paritás: élő kigyűjtés elszigetelt környezetben (asztali újradizájn, G0).
#
# Saját hálózati névtérben (bwrap) indít saját D-Bust, PipeWire-t néma null-nyelővel, a megadott motort saját
# beállításmappával, egy helyi webkiszolgálót és a kigyűjtőt (kigyujto.mjs) ablak nélküli Chrome-mal. A gép futó
# Aqulify-ját, hangrendszerét és hálózatát nem éri el; hangot nem ad; a zenetárba kitalált, néma mintafájlok kerülnek.
#
# Kell hozzá: bwrap, pipewire, wireplumber, pipewire-pulse, python3, Node 22+, Google Chrome (vagy CHROME=<program>).
#
# Használat:
#   AQ_PORT=<saját port> gui5/scripts/paritas/elo.sh <motor> <webgyökér> <kimenet> "<forrás megnevezése>" [kigyűjtő-kapcsolók…]
#     <motor>      a lefordított aqulify-engine
#     <webgyökér>  az a mappa, amelyben a gui5/dist/index.html és a gui_i18n.js van (a tároló gyökere)
#     <kimenet>    ide kerül a vezerlok.txt és a többi fájl
#
# Új alap egyetlen paranccsal (pl. a kiadott 5.3.0-ról, a tároló gyökeréből, a kiadott commiton állva):
#   AQ_PORT=<saját port> gui5/scripts/paritas/elo.sh alap <motor> "<verzió (commit)>"
#   Ez a futó felületről kigyűjti a vezérlőket, és a statikus pillanatképpel együtt beírja a gui5/tests/parity/alap/
#   mappába (az athelyezesek.json megmarad).
set -u
HERE=$(cd "$(dirname "$0")" && pwd)

if [ "${1:-}" = "--belso" ]; then
  # ---- az elszigetelt környezet belseje
  shift
  W=$AQ_W
  export HOME=$W/home XDG_RUNTIME_DIR=/tmp/r PIPEWIRE_RUNTIME_DIR=/tmp/r XDG_CONFIG_HOME=$W/conf XDG_DATA_HOME=$W/data
  export XDG_CACHE_HOME=$W/cache XDG_STATE_HOME=$W/state TMPDIR=$W/tmp NO_AT_BRIDGE=1 GSETTINGS_BACKEND=memory LANG=hu_HU.UTF-8
  unset DISPLAY WAYLAND_DISPLAY PULSE_SERVER PULSE_SINK PULSE_SOURCE PULSE_COOKIE PIPEWIRE_REMOTE
  eval "$(dbus-daemon --config-file="$W/dbus.conf" --fork --print-address=1 | { read -r a; echo "export DBUS_SESSION_BUS_ADDRESS='$a'"; })"
  pipewire > "$W/log/pipewire.log" 2>&1 &
  sleep 1.5
  wireplumber > "$W/log/wireplumber.log" 2>&1 &
  pipewire-pulse > "$W/log/pulse.log" 2>&1 &
  sleep 2.5
  "$AQ_MOTOR" --port "$AQ_PORT" > "$W/log/motor.log" 2>&1 &
  python3 -I -m http.server 8765 --bind 127.0.0.1 --directory "$AQ_WEB" > "$W/log/web.log" 2>&1 &
  sleep 3
  node "$HERE/kigyujto.mjs" --url "http://127.0.0.1:8765/gui5/dist/index.html?ws_port=$AQ_PORT" --ws-port "$AQ_PORT" \
    --ki "$AQ_KI" --zene "$W/zene" --profil "$W/chrome" "$@"
  rc=$?
  cp "$W/log/motor.log" "$AQ_KI/motor.log" 2>/dev/null
  exit $rc # a --unshare-pid miatt a kilépéssel minden saját folyamat megszűnik
fi

if [ "${1:-}" = "alap" ]; then
  [ $# -ge 3 ] || { echo "Használat: AQ_PORT=<port> $0 alap <motor> \"<verzió (commit)>\""; exit 2; }
  GYOKER=$(cd "$HERE/../../.." && pwd)
  KI=$(mktemp -d "${TMPDIR:-/tmp}/aqpar-alap-XXXX")
  ( cd "$GYOKER/gui5" && node scripts/paritas/alap.mjs --write "$3" ) || exit 1
  "$0" "$2" "$GYOKER" "$KI" "$3" --testids "$GYOKER/gui5/tests/parity/alap/testids.json" || { echo "A kigyűjtés hibával ért véget: $KI/naplo.txt"; exit 1; }
  ( cd "$GYOKER/gui5" && node scripts/paritas/alap.mjs --write "$3" --vezerlok "$KI/vezerlok.txt" ) || exit 1
  echo "Az új alap a gui5/tests/parity/alap/ mappában van; a futás többi fájlja: $KI"
  exit 0
fi

[ $# -ge 4 ] || { sed -n '2,22p' "$0"; exit 2; }
case "${AQ_PORT:-}" in
  '' | *[!0-9]*) echo "AQ_PORT: add meg a saját portodat (a 47810 és a 47820 a telepített motoré)."; exit 2 ;;
  47810 | 47820) echo "AQ_PORT: a 47810 és a 47820 a telepített motoré, ide nem indítunk motort."; exit 2 ;;
esac
MOTOR=$(realpath "$1"); WEB=$(realpath "$2"); KI=$(realpath -m "$3"); FORRAS=$4
shift 4
[ -x "$MOTOR" ] || { echo "Nincs ilyen futtatható motor: $MOTOR"; exit 2; }
[ -f "$WEB/gui5/dist/index.html" ] || { echo "Nincs gui5/dist/index.html itt: $WEB"; exit 2; }
mkdir -p "$KI"
W=$(mktemp -d "${AQ_TMP:-/tmp}/aqpar-XXXX")
trap 'rm -rf "$W"' EXIT
mkdir -p "$W"/{conf/pipewire/pipewire.conf.d,conf/aqulify,data,cache,state,tmp,log,chrome,zene,home}
cat > "$W/conf/pipewire/pipewire.conf.d/10-null.conf" << 'EOF'
context.objects = [
  { factory = adapter args = { factory.name = support.null-audio-sink node.name = "paritas_null" node.description = "Paritas null" media.class = Audio/Sink audio.position = [ FL FR ] object.linger = true node.driver = true priority.driver = 2000 priority.session = 2000 } }
]
EOF
cat > "$W/dbus.conf" << 'EOF'
<!DOCTYPE busconfig PUBLIC "-//freedesktop//DTD D-Bus Bus Configuration 1.0//EN" "http://www.freedesktop.org/standards/dbus/1.0/busconfig.dtd">
<busconfig><type>session</type><listen>unix:path=/tmp/r/bus</listen><auth>EXTERNAL</auth><policy context="default"><allow send_destination="*" eavesdrop="true"/><allow eavesdrop="true"/><allow own="*"/></policy></busconfig>
EOF
echo '{"mode":"never"}' > "$W/conf/aqulify/restore.json"
# Kitalált, néma mintazene (csupa nulla minta): két album, három-három szám.
# Az összevetéshez (alap) címke nélküli WAV kell, mert az alaplista ezekkel a nevekkel készült. A képekhez
# AQ_MINTA=cimkes: néma FLAC kitalált előadóval, címmel, albummal és rajzolt borítóval (külső program nélkül).
python3 -I - "$W/zene" "${AQ_MINTA:-}" << 'EOF'
import os, struct, sys, wave, zlib
gyoker = sys.argv[1]
if sys.argv[2] in ("cimkes", "hosszu"):
    def png(n, hatter, csik1, csik2):
        sorok = bytearray()
        for y in range(n):
            sorok.append(0)
            for x in range(n):
                d = (x + y) / (2 * n)
                szin = csik1 if 0.40 < d < 0.50 else csik2 if 0.56 < d < 0.72 else hatter
                sorok += bytes(szin)
        def darab(t, adat):
            return struct.pack(">I", len(adat)) + t + adat + struct.pack(">I", zlib.crc32(t + adat))
        return (b"\x89PNG\r\n\x1a\n" + darab(b"IHDR", struct.pack(">IIBBBBB", n, n, 8, 2, 0, 0, 0))
                + darab(b"IDAT", zlib.compress(bytes(sorok), 9)) + darab(b"IEND", b""))
    def crc(adat, bitek, poli):
        c, felso, maszk = 0, 1 << (bitek - 1), (1 << bitek) - 1
        for b in adat:
            c ^= b << (bitek - 8)
            for _ in range(8):
                c = ((c << 1) ^ poli) & maszk if c & felso else (c << 1) & maszk
        return c
    def utf8(n):
        return bytes([n]) if n < 0x80 else bytes([0xC0 | (n >> 6), 0x80 | (n & 0x3F)])
    def flac(ut, cimkek, kep, blokkok=323, blokk=4096, rata=44100):
        mintak = blokkok * blokk
        info = struct.pack(">HH", blokk, blokk) + bytes(6)
        info += ((rata << 44) | (1 << 41) | (15 << 36) | mintak).to_bytes(8, "big") + bytes(16)
        gyarto = b"aqulify paritas"
        megj = struct.pack("<I", len(gyarto)) + gyarto + struct.pack("<I", len(cimkek))
        for k, v in cimkek.items():
            s = f"{k}={v}".encode("utf-8")
            megj += struct.pack("<I", len(s)) + s
        mime = b"image/png"
        pic = struct.pack(">I", 3) + struct.pack(">I", len(mime)) + mime + struct.pack(">I", 0)
        pic += struct.pack(">IIII", 256, 256, 24, 0) + struct.pack(">I", len(kep)) + kep
        def meta(tipus, adat, utolso=False):
            return bytes([(0x80 if utolso else 0) | tipus]) + len(adat).to_bytes(3, "big") + adat
        with open(ut, "wb") as f:
            f.write(b"fLaC" + meta(0, info) + meta(4, megj) + meta(6, pic, True))
            for i in range(blokkok):
                # 4096 minta, 44,1 kHz, 2 független csatorna, 16 bit; mindkét csatorna állandó (0) alkeret: néma
                fej = b"\xff\xf8\xc9\x18" + utf8(i)
                keret = fej + bytes([crc(fej, 8, 0x07)]) + bytes(6)
                f.write(keret + struct.pack(">H", crc(keret, 16, 0x8005)))
    lemezek = [
        ("Kőrösi Anna Trió", "Tizenegy lépés", ["Hajnali vonat", "Üveghegy", "Tizenegy lépés"],
         ((28, 24, 22), (196, 88, 16), (236, 164, 84))),
        ("Minta Együttes", "Vízpart", ["Nyitány", "Közjáték", "Záró"],
         ((20, 30, 40), (60, 140, 170), (190, 220, 230))),
    ]
    if sys.argv[2] == "hosszu":
        # hosszú cím, előadó és album a tördelés és a túlcsordulás méréséhez
        lemezek[0] = ("Kőrösi Anna Trió és a Nagyon Hosszú Nevű Vendégzenekar Tizenkét Tagja",
                      "Tizenegy lépés a hajnali ködben – második, bővített és újrakevert kiadás",
                      ["Hajnali vonat a völgyhíd felett, ahol a köd lassan felszáll (hosszabb koncertváltozat, 2. este)",
                       "Üveghegy", "Tizenegy lépés"], lemezek[0][3])
    for eloado, album, szamok, szinek in lemezek:
        mappa = os.path.join(gyoker, f"{eloado} - {album}")
        os.makedirs(mappa, exist_ok=True)
        kep = png(256, *szinek)
        for i, cim in enumerate(szamok, 1):
            flac(os.path.join(mappa, f"{i:02d} - {cim}.flac"),
                 {"TITLE": cim, "ARTIST": eloado, "ALBUM": album, "TRACKNUMBER": str(i)}, kep)
    sys.exit(0)
albumok = {
    "Kitalalt Zenekar - Csendes Delutan": ["01 - Elso tetel", "02 - Masodik tetel", "03 - Harmadik tetel"],
    "Minta Egyuttes - Proba Lemez": ["01 - Nyitany", "02 - Kozjatek", "03 - Zaro"],
}
for album, szamok in albumok.items():
    os.makedirs(os.path.join(gyoker, album), exist_ok=True)
    for szam in szamok:
        with wave.open(os.path.join(gyoker, album, szam + ".wav"), "wb") as w:
            w.setnchannels(2); w.setsampwidth(2); w.setframerate(44100)
            w.writeframes(bytes(4 * 44100 * 30))
EOF
export AQ_W=$W AQ_MOTOR=$MOTOR AQ_WEB=$WEB AQ_KI=$KI
# A gép csatolt lemezeit a motor nem látja (a mappatallózó így nem mutathat valódi lemez- és mappanevet)
TAKAR=()
for d in /mnt /media /run/media; do [ -d "$d" ] && TAKAR+=(--tmpfs "$d"); done
env -u DBUS_SESSION_BUS_ADDRESS bwrap --ro-bind / / --dev-bind /dev /dev --tmpfs /dev/snd --tmpfs /dev/shm \
  --tmpfs "/run/user/$(id -u)" --tmpfs /run/dbus "${TAKAR[@]}" --tmpfs /tmp --bind "$W" "$W" --bind "$KI" "$KI" \
  --perms 0700 --dir /tmp/r --proc /proc --unshare-net --unshare-pid --unshare-ipc --die-with-parent \
  bash "$HERE/elo.sh" --belso --forras "$FORRAS" "$@"
