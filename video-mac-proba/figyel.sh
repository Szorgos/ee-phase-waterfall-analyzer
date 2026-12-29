#!/bin/bash
# Parancs futtatása felügyelettel: percenként kiírja, mi fut alatta és hol tart; a határidő után menti a beragadt folyamatok
# listáját és visszakövetését, és leállítja őket.   figyel.sh <perc> <napló> -- <parancs …>
# A parancs kimenete a naplóba kerül, a folyamatlisták mellé: <napló>-folyamatok.txt, <napló>-sample-<azonosító>.txt.
set -u
hatar=$(( $1 * ${AQ_PERC:-60} )); naplo=$2; shift 3; alap=${naplo%.txt}; utem=${AQ_PERC:-60}
leszarmazott() { ps -ax -o pid= -o ppid= | awk -v gy="$1" '{ sz[$1] = $2 } END { for (p in sz) { q = p; while (q in sz && q != gy && q > 1) q = sz[q]; if (q == gy && p != gy) print p } }'; }
"$@" > "$naplo" 2>&1 &
p=$!; kezd=$(date +%s); kov=$((kezd + utem))
while kill -0 "$p" 2>/dev/null; do
    sleep 1; most=$(date +%s); [ "$most" -lt "$kov" ] && continue
    kov=$((most + utem)); l=$(leszarmazott "$p"); v=$(echo $l | tr ' ' ',')
    echo "[$(( (most - kezd) / utem )). perc] $(tail -n 1 "$naplo" | cut -c1-160)"
    [ -n "$v" ] && ps -ww -o pid= -o etime= -o time= -o rss= -o command= -p "$v" | tee -a "$alap-folyamatok.txt" | cut -c1-200
    if [ $((most - kezd)) -ge "$hatar" ]; then
        echo "::error title=Időtúllépés::$1 ${2:-}: $((hatar / utem)) perc alatt nem lett kész"
        for q in $l; do f="$alap-sample-$q.txt"; { sudo -n sample "$q" 3 -file "$f" && sudo -n chmod a+r "$f" || sample "$q" 3 -file "$f"; } >/dev/null 2>&1; done
        kill -KILL "$p" $l 2>/dev/null; wait "$p" 2>/dev/null; exit 124
    fi
done
wait "$p"
