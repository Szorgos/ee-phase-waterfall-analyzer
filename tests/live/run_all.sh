#!/usr/bin/env bash
# Az összes élő teszt egymás után, mindegyik saját, tiszta PipeWire-környezetben.
# Használat: tests/live/run_all.sh <build-mappa>   (a felületi tesztekhez Node.js és Playwright kell)
set -u
BUILD=${1:-build}
if [ -z "${AQ_ENGINE_PORT:-}" ]; then
    echo "AQ_ENGINE_PORT nincs megadva; a telepített motor portját (47810) a próba nem használja. Adj meg saját portot (pl. AQ_ENGINE_PORT=47892)." >&2
    exit 2
fi
HERE="$(cd "$(dirname "$0")" && pwd)"
fail=0
run() {
    echo; echo "=================== $1"
    shift
    "$HERE/multiout_live.sh" "$BUILD" "$@" || fail=1
}
run "Motor: több kimenet"
run "Motor: több kimenet, hiányzó céleszköz és sávcsere" python3 -I "$HERE/multiout_missing_live.py"
run "Motor: a keresztváltó hangkártyája újraindítás után" python3 -I "$HERE/crossover_restart_live.py"
run "Motor: keresztváltó bekapcsolása kártyaváltás után" python3 -I "$HERE/crossover_switch_live.py"
run "Motor: a rendszer hangpanelje futó keresztváltónál" python3 -I "$HERE/crossover_panel_live.py"
run "Motor: keresztváltó be / ki szóló zenénél, mindkét csatorna" python3 -I "$HERE/crossover_link_live.py"
run "Motor: a kimenetek mintapontos együttfutása" python3 -I "$HERE/multiout_sync_live.py"
run "Motor: mentés visszaállítása képernyő nélküli gépen" python3 -I "$HERE/headless_restore_live.py"
run "Motor: a kép és a hang szinkronja (jelentett és valódi késés)" python3 -I "$HERE/av_sync_live.py"
run "Motor: szobamérés közben megszakadó motor" python3 -I "$HERE/measure_interrupt_live.py"
run "Motor: útonkénti EQ" python3 -I "$HERE/way_eq_live.py"
run "Motor: DSP-modulok" python3 -I "$HERE/modules_live.py"
run "Motor: egy fájlba mentett lemez (CUE)" python3 -I "$HERE/cue_live.py"
run "Motor: videó a lejátszási sorban" python3 -I "$HERE/video_queue_live.py"
run "Motor: filmek a zenetárban" python3 -I "$HERE/library_videos_live.py"
run "Motor: haladó hangkimenet" python3 -I "$HERE/audio_opts_live.py"
run "Motor: dalszöveg és a kiírt hely pontossága" python3 -I "$HERE/lyrics_live.py"
run "Motor: felmintavételezés" python3 -I "$HERE/upsample_live.py"
run "Motor: felmintavételezés az élő úton" python3 -I "$HERE/live_upsample_live.py"
run "Motor: kimenetváltás felmintavételezés közben" python3 -I "$HERE/output_switch_live.py"
run "Motor: külső lejátszók automatikus szüneteltetése (MPRIS)" python3 -I "$HERE/mpris_autopause_live.py"
run "Motor: nagy felbontás (352,8–768 kHz)" python3 -I "$HERE/hires_live.py"
run "Motor: a „Bitpontos” jelzés a forrás bitmélysége szerint" python3 -I "$HERE/bitperfect_live.py"
NR_DIR=$(mktemp -d)
PATH="$HERE/fake_netrecv:$PATH" AQ_FAKE_NETRECV_DIR="$NR_DIR" run "Motor: hálózati vevő (hamis program)" python3 -I "$HERE/netrecv_live.py"
rm -rf "$NR_DIR"
FD_DIR=$(mktemp -d)
PATH="$HERE/fd_probe:$PATH" AQ_FD_PROBE_DIR="$FD_DIR" run "Motor: a gyermekfolyamatok nem öröklik a socketeket (CLOEXEC)" python3 -I "$HERE/cloexec_live.py"
rm -rf "$FD_DIR"
run "Motor: UPnP / DLNA renderer (felfedezés, SetURI / Play / Seek / SetNext / Stop)" python3 -I "$HERE/upnp_live.py"
if command -v node >/dev/null 2>&1; then
    run "Motor + import: HP/LP meredekség (import_parser.js → set_eq → eq_response)" node "$HERE/eq_import_slope_live.js"
fi
run "Motor: streamer-cél ál-rendererrel (minden hibamód)" python3 -I "$HERE/streamer_target_live.py" "$BUILD"
echo; echo "=================== Motor: PipeWire újracsatlakozás (AQ-19)"
bash "$HERE/reconnect_live.sh" "$BUILD" || fail=1
echo; echo "=================== Motor: pactl nélküli PipeWire, wpctl és 48 kHz-es DAC (#56)"
bash "$HERE/nopactl_56_live.sh" "$BUILD" || fail=1
echo; echo "=================== Ablak: a bezáró gomb elveszett válasz és kilépett motor után"
bash "$HERE/window_close_live.sh" "$BUILD" || fail=1
if command -v node >/dev/null 2>&1 && node -e "require('playwright')" 2>/dev/null; then
    run "5.0 felület: kezelőszervek" node "$HERE/gui5_controls_live.js"
    run "5.0 felület: zenetár, listák, filmek" node "$HERE/gui5_library_live.js"
    run "5.0 felület: hangkimenet, felmintavételezés és csatornák" node "$HERE/gui5_audio_live.js"
    run "5.0 felület: hangerő" node "$HERE/gui5_volume_live.js"
    run "5.0 felület: több kimenet" node "$HERE/gui5_multiout_live.js"
    run "5.0 felület: EQ-import, automatikus preamp és skála (mért kimenet)" node "$HERE/gui5_import_live.js"
    run "5.0 felület: bal–jobb igazítás (mérés, beállítás, visszamérés, utánzott szobával)" node "$HERE/gui5_lr_align_live.js"
else
    echo "Playwright nincs telepítve: a felületi tesztek kimaradnak."
fi
echo
[ $fail -eq 0 ] && echo "AZ ÖSSZES ÉLŐ TESZT SIKERES" || echo "VAN SIKERTELEN ÉLŐ TESZT"
exit $fail
