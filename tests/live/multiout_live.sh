#!/usr/bin/env bash
# Több kimenet élő tesztje elszigetelt PipeWire-környezetben (Linux; pipewire, wireplumber, pipewire-pulse,
# pactl, dbus-daemon kell). Használat: tests/live/multiout_live.sh <build-mappa> [parancs…]
# Parancs nélkül a motor élő tesztje (multiout_live.py) fut; különben a megadott parancs, AQ_PORT és AQ_WORK
# és AQ_ENGINE_PID (a saját motor PID-je) környezeti változóval (pl. a felület böngészős tesztje).
# AQ_ENGINE_PORT: a motor portja (kötelező; alapérték nincs, a 47810 a telepített motoré).
# AQ_LIVE_KEEP: ha meg van adva, sikertelen futás után ide kerülnek a keret saját fájljai (a null-nyelőkről készült
# felvételek, a generált teszthangok és a naplók, köztük a pw-top másodpercenkénti kimenete), hogy a hiba utólag
# elemezhető legyen (a CI műterméknek menti).
set -u
EPORT=${AQ_ENGINE_PORT:-}
if [ -z "$EPORT" ]; then
    echo "AQ_ENGINE_PORT nincs megadva; a telepített motor portját (47810) a próba nem használja. Adj meg saját portot (pl. AQ_ENGINE_PORT=47892)." >&2
    exit 2
fi
BUILD=${1:-build}
shift || true
ENGINE="$(cd "$BUILD" && pwd)/aqulify-engine"
HERE="$(cd "$(dirname "$0")" && pwd)"
W=$(mktemp -d)
trap 'kill $(jobs -p) 2>/dev/null; [ -n "${DBUS_PID:-}" ] && kill $DBUS_PID 2>/dev/null; sleep 0.5; rm -rf "$W" 2>/dev/null' EXIT
export XDG_RUNTIME_DIR="$W/run" XDG_CONFIG_HOME="$W/conf" XDG_STATE_HOME="$W/state" PIPEWIRE_RUNTIME_DIR="$W/run"
# A gazdagép hangszervere ne szivárogjon be (pl. WSLg: PULSE_SERVER=unix:/mnt/wslg/PulseServer): a pactl és a
# motor csak a saját, elszigetelt pipewire-pulse példányunkat lássa.
unset PULSE_SERVER PULSE_SINK PULSE_SOURCE PULSE_COOKIE PIPEWIRE_REMOTE
mkdir -p "$XDG_RUNTIME_DIR" "$XDG_CONFIG_HOME/pipewire/pipewire.conf.d" "$XDG_STATE_HOME"
chmod 700 "$XDG_RUNTIME_DIR"
cat > "$XDG_CONFIG_HOME/pipewire/pipewire.conf.d/10-null.conf" <<'CONF'
context.objects = [
  { factory = adapter args = { factory.name = support.null-audio-sink node.name = "dac_a" node.description = "DAC A"
      media.class = Audio/Sink audio.position = [ FL FR ] object.linger = true node.driver = true
      priority.driver = 2000 priority.session = 2000 } }
  { factory = adapter args = { factory.name = support.null-audio-sink node.name = "dac_b" node.description = "DAC B"
      media.class = Audio/Sink audio.position = [ FL FR ] object.linger = true node.driver = true
      priority.driver = 1000 priority.session = 1000 } }
  { factory = adapter args = { factory.name = support.null-audio-sink node.name = "aq_test_speaker" node.description = "Test Speaker"
      media.class = Audio/Sink audio.position = [ FL FR ] object.linger = true node.driver = true
      priority.driver = 500 priority.session = 500 } }
]
CONF
# Az Aqulify mentett hangkimenet-beállítása: felmintavételezés kikapcsolva. Új telepítésnél (nincs audio.json) a
# motor a szinkron felmintavételezéssel indul (c3fb87f), és minden pw-play indításakor 192 / 352,8 kHz-re vált a
# gráf; az itteni tesztek többsége (több kimenet, DSP-modulok, puffer, forrást követő mintavétel) a DAC eredeti
# rátáján mér. A felmintavételezést a saját tesztjei kifejezetten beállítják. AQ_NEW_INSTALL_DEFAULTS=1: üres
# beállítással indul (az új telepítés alapértékei).
# A restore.json „never”: mentett audio.json mellett a felület induláskor különben rákérdezne a visszaállításra, és
# a kérdőablak eltakarná a felületi tesztek kezelőszerveit. „never” mellett a motor a mentett beállítás nélküli
# alapállapotban indul (felmintavételezés ki); a visszaállítást vizsgáló teszt (way_eq_live) a módot maga állítja.
mkdir -p "$XDG_CONFIG_HOME/aqulify"
if [ "${AQ_NEW_INSTALL_DEFAULTS:-0}" != 1 ]; then
    echo '{"upsampleRule":0}' > "$XDG_CONFIG_HOME/aqulify/audio.json"
    echo '{"mode":"never"}' > "$XDG_CONFIG_HOME/aqulify/restore.json"
fi
eval "$(dbus-daemon --session --fork --print-address=1 --print-pid=1 | { read a; read p; echo "export DBUS_SESSION_BUS_ADDRESS=$a; DBUS_PID=$p"; })"
# A PipeWire és a WirePlumber a $HOME/.config alól is olvas beállítást (pl. saját clock.allowed-rates), ha az
# XDG_CONFIG_HOME-ban nincs fő konfiguráció: a három démon üres saját mappát kap HOME-nak, a tesztek nem.
mkdir -p "$W/home"
HOME="$W/home" pipewire > "$W/pipewire.log" 2>&1 &
sleep 1.5
HOME="$W/home" wireplumber > "$W/wireplumber.log" 2>&1 &
HOME="$W/home" pipewire-pulse > "$W/pulse.log" 2>&1 &
sleep 2.5
"$ENGINE" --port "$EPORT" > "$W/engine.log" 2>&1 &
ENGINE_PID=$!
sleep 3
# A gráf ütemezési állapota (csomópontonként kvantum, ráta, várakozás, feldolgozási idő, ERR = kimaradt ütemek)
# másodpercenként, hogy egy szintmérési hiba utólag szétválasztható legyen: a motor dobott-e el ütemet (a motor
# naplójában „Közvetlen mód, ütemhiba”), vagy a gráf akadt el. Hibánál a többi naplóval együtt megmarad (pwtop.log).
TOP_PID=
if command -v pw-top >/dev/null 2>&1; then
    pw-top -b > "$W/pwtop.log" 2>&1 &
    TOP_PID=$!
fi
if [ $# -gt 0 ]; then
    AQ_PORT=$EPORT AQ_WORK="$W" AQ_ENGINE_PID=$ENGINE_PID "$@"
else
    AQ_PORT=$EPORT python3 -I "$HERE/multiout_live.py" "$EPORT" "$W"
fi
rc=$?
[ -n "$TOP_PID" ] && kill "$TOP_PID" 2>/dev/null
# Ha a motor a teszt alatt kilépett: összeomlás (jelzés, 128 fölötti kód) nem lehet
if ! kill -0 $ENGINE_PID 2>/dev/null; then
    wait $ENGINE_PID; erc=$?
    if [ $erc -ge 128 ]; then echo "  [HIBA] a motor összeomlott (kilépési kód $erc)"; rc=1; fi
fi
[ $rc -ne 0 ] && { echo "--- motor napló ---"; tail -n 40 "$W/engine.log";
    echo "--- a motor ütemhiba-sorai (közvetlen mód; ha nincs: a motor nem dobott el és nem pótolt ütemet) ---";
    grep -a "Közvetlen mód, ütemhiba" "$W/engine.log" | tail -n 10;
    if [ -s "$W/pwtop.log" ]; then
        echo "--- pw-top utolsó mintája (ERR: a csomópont ennyiszer nem végzett időben, a gráf ilyenkor csendet ad) ---"
        awk '/^S +ID +QUANT/ { n = 0 } { blk[n++] = $0 } END { for (i = 0; i < n; i++) print blk[i] }' "$W/pwtop.log"
    fi; }
if [ $rc -ne 0 ] && [ -n "${AQ_LIVE_KEEP:-}" ]; then
    label=multiout_live
    for a in "$@"; do case "$a" in *.py|*.js) label=$(basename "$a") ;; esac; done
    KEEP="$AQ_LIVE_KEEP/$(date +%H%M%S)-${label%.*}"
    # csak a munkamappa legfelső szintjének .wav és .log fájljai (fájlonként legfeljebb 40 MB)
    if mkdir -p "$KEEP" && find "$W" -maxdepth 1 -type f \( -name '*.wav' -o -name '*.log' \) -size -40M -exec cp {} "$KEEP/" \; ; then
        echo "--- a felvételek és a naplók elmentve: $KEEP ($(ls "$KEEP" | wc -l) fájl) ---"
    else
        echo "--- a felvételek mentése nem sikerült: $KEEP ---"
    fi
fi
exit $rc
