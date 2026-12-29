#!/bin/bash
# CI: fordítás felügyelettel, hogy egy beragadt fordító ne állítsa meg órákra a futást, és kiderüljön, melyik fájlon áll.
#   macos/ci/build_watch.sh <fordítási mappa> <naplók mappája> [összesen legfeljebb ennyi perc=20] [egy fájl legfeljebb ennyi perc=8]
# - Percenként kiírja, hol tart a ninja, és mely fájlok fordulnak épp, mióta.
# - Ha egy fájl túllépi a korlátját: a fordító visszakövetése (sample) és a parancssora a naplók közé kerül, a fordítót
#   leállítja, a többi fájl megy tovább (-k 0). Az összidő leteltekor ugyanez, és vége.
# - AQ_CEL=<célok>: csak ezek épülnek (alapból minden).
# - A teljes kimenet: <naplók>/build-<mappa neve>.log. Kilépési kód: 0, ha minden lefordult.
set -u
mappa=$1; naplok=$2; osszes=$(( ${3:-20} * 60 )); egy=$(( ${4:-8} * 60 )); utem=${AQ_WATCH_SECONDS:-60}
mkdir -p "$naplok"; nev=$(basename "$mappa"); log="$naplok/build-${nev#build-}.log"; allt="$naplok/beragadt-${nev#build-}.txt"
mag=$(sysctl -n hw.ncpu 2>/dev/null || nproc)

mp() {   # a ps ideje (nn-óó:pp:mm) másodpercben
    echo "$1" | awk -F'[-:]' '{ s = 0; n = NF; m[1] = 1; m[2] = 60; m[3] = 3600; m[4] = 86400; for (i = 0; i < n; i++) s += $(n - i) * m[i + 1]; print s }'
}
fordito() {   # a futó fordítók: azonosító, idő, memória (KB), parancssor; a clang belső (cc1) folyamata, ahol van, külön sor
    ps -axww -o pid= -o etime= -o rss= -o command= | awk '/(clang|clang\+\+|cc1plus)( |$)/ && / -c | -cc1 / && !/awk|build_watch|\/sh -c/'
}
forras() { echo "$1" | grep -oE '[^ ]*\.(cpp|cc|c|mm|m|S)( |$)' | tail -n 1 | tr -d ' '; }
ment() {   # $1: azonosító, $2: idő, $3: parancssor, $4: miért
    echo "::warning title=Beragadt fordítás::$(forras "$3") ($2, $4)"
    { echo "=== $(date '+%H:%M:%S') $4: $(forras "$3"), azonosító $1, fut: $2"; echo "$3"; } >> "$allt"
    command -v sample >/dev/null || return 0
    local f="$naplok/sample-$1.txt"   # az Apple fordítójába csak a rendszergazda láthat bele
    sudo -n sample "$1" 5 -file "$f" >/dev/null 2>&1 && sudo -n chmod a+r "$f" || sample "$1" 5 -file "$f" >/dev/null 2>&1
}
gep() { { date '+%H:%M:%S'; uptime; vm_stat 2>/dev/null | head -n 12; ps -axwwo pid,ppid,etime,time,rss,command | sort -k5 -n -r | head -n 25 | cut -c1-200; } >> "$naplok/gep-${nev#build-}.txt" 2>&1; }

cmake --build "$mappa" -j"$mag" ${AQ_CEL:+--target $AQ_CEL} -- -k 0 > "$log" 2>&1 &
ninja=$!; kezd=$(date +%s); kov=$((kezd + utem)); lejart=0
while kill -0 "$ninja" 2>/dev/null; do
    sleep 1; most=$(date +%s)
    [ "$most" -lt "$kov" ] && continue
    kov=$((most + utem)); eltelt=$((most - kezd))
    echo "[$((eltelt / 60)):$(printf %02d $((eltelt % 60)))] $(grep -o '^\[[0-9]*/[0-9]*\]' "$log" | tail -n 1) most fordul:"
    gep
    [ "$eltelt" -ge "$osszes" ] && lejart=1
    fordito | while read -r pid ido rss parancs; do
        s=$(mp "$ido"); echo "    $(forras "$parancs")  $ido, $((rss / 1024)) MB"
        if [ "$s" -ge "$egy" ]; then ment "$pid" "$ido" "$parancs" "egy fájl korlátja: $((egy / 60)) perc"; kill -KILL "$pid" 2>/dev/null
        elif [ $lejart = 1 ]; then ment "$pid" "$ido" "$parancs" "az összidő letelt"; fi
    done
    if [ $lejart = 1 ]; then
        echo "::error title=Fordítás::$nev: $((osszes / 60)) perc alatt nem lett kész; lásd $allt"
        fordito | awk '{print $1}' | xargs kill -KILL 2>/dev/null; kill -TERM "$ninja" 2>/dev/null; sleep 2; kill -KILL "$ninja" 2>/dev/null
        break
    fi
done
wait "$ninja" 2>/dev/null; kod=$?
[ $lejart = 1 ] && kod=1
echo "$nev: kód $kod, $(( $(date +%s) - kezd )) s"
exit $kod
