#!/usr/bin/env bash
# Túlterhelés-érzékelés: élő kontrollpróba elszigetelt motorral (3a-2). Hang nem szól: a keret (multiout_live.sh) saját
# PipeWire-környezetet indít null-nyelőkkel. Használat: AQ_ENGINE_PORT=<saját port> tests/live/overload_live.sh <build> [kapcsolók]
# A kapcsolók az overload_live.py-nak mennek (pl. --player-sec 30 --live-sec 20 rövid próbához).
# Kézi próba: a run_all.sh nem futtatja (3 perces, és a gép terhelésétől függ, mit mutat).
set -u
HERE="$(cd "$(dirname "$0")" && pwd)"
BUILD=${1:-build}
shift || true
exec bash "$HERE/multiout_live.sh" "$BUILD" python3 -I "$HERE/overload_live.py" --control "$@"
