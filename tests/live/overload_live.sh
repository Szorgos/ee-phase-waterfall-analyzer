#!/usr/bin/env bash
# Túlterhelés-érzékelés: élő próbák elszigetelt motorral (3a-2 kontroll, 3b beavatkozás). Hang nem szól: a keret
# (multiout_live.sh) saját PipeWire-környezetet indít null-nyelőkkel.
# Használat: AQ_ENGINE_PORT=<saját port> tests/live/overload_live.sh <build> [--control | --intervene | --pause | --safety] [kapcsolók]
# Próba megadása nélkül a kontrollpróba fut. A kapcsolók az overload_live.py-nak mennek (pl. --player-sec 30 --live-sec 20).
# A --intervene próbához lassú (gyenge gépet utánzó) motorbuild kell, lásd az overload_live.py fejlécét.
# Kézi próba: a run_all.sh nem futtatja (percekig tart, és a gép terhelésétől függ, mit mutat).
set -u
HERE="$(cd "$(dirname "$0")" && pwd)"
BUILD=${1:-build}
shift || true
MODE=--control
for a in "$@"; do case "$a" in --control|--intervene|--pause|--safety) MODE= ;; esac; done
exec bash "$HERE/multiout_live.sh" "$BUILD" python3 -I "$HERE/overload_live.py" $MODE "$@"
