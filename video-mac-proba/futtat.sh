#!/bin/bash
# A próba forgatókönyve: a próbaprogram futtatása, képernyőképek, hibák előidézése, minden adat mentése.
#   futtat.sh <próbaprogram> <libmpv.2.dylib> <hibás könyvtár> <mappa az eredménynek>
# Egy hibás rész nem állítja meg a többit: egy körből minden kiderüljön. A végső ítéletet az ertekelo.py mondja ki.
#
# A próbaprogram: --forgatokonyv betoltes|film|hiba  --konyvtar <út>  --film <út>  --naplo <jsonl>
#   Közben a saját folyamatában egy néma „motor” szól (a zenelejátszó helyett). A naplóba ezt írja (az ertekelo.py sorain felül):
#   {"mit":"all","nev":"ablak"|"teljes"|"vissza"|"hiba-jelezve"|"ujra"|"vege","reszlet":"…"}
#   {"mit":"szolgaltatas","pid":n}              a libmpv-t futtató külön folyamat
#   {"mit":"motor","ido":s,"hivas":n,"kimaradas":n}   félmásodpercenként
#   betoltes: könyvtár, OpenGL-rajzolás és képátadás, ugyanez processzoros rajzolással, VideoToolbox: mindegyikről egy "allitas" sor (a
#   processzoros és a VideoToolbox nem kötelező), majd "vege". Az app/epit.sh <mappa> készíti: AqVideoProba.app és rossz.dylib (betöltéskor leáll).
#   film: ablak (kb. 15 s) → teljes képernyő (15 s) → vissza (15 s) → kilép. hiba: ablak; hiba után jelez, és „ujra” indul; TERM-re kilép.
set -u
prog=$1; lib=$2; rosszlib=$3; ki=$4
itt=$(cd "$(dirname "$0")" && pwd); mkdir -p "$ki"; ki=$(cd "$ki" && pwd); osszes="$ki/osszes.jsonl"; : > "$osszes"
film="$ki/minta.mkv"; kezdet=$(date +%s)
allit() { python3 -c 'import json,sys; o={"igen":True,"nem":False,"-":None}[sys.argv[2]]; print(json.dumps({"mit":"allitas","nev":sys.argv[1],"ok":o,"kotelezo":sys.argv[3]=="k","reszlet":sys.argv[4]},ensure_ascii=False))' "$1" "$2" "$3" "$4" >> "$osszes"; echo "   $1: $2 ($4)"; }
utolso_all() { grep -o '"mit": *"all", *"nev": *"[a-z-]*"' "$1" 2>/dev/null | sed 's/.*"\([a-z-]*\)"$/\1/' | tail -n1; }
varj() { local n=$1 mire=$2 mp=$3 i; for i in $(seq 1 $((mp * 5))); do grep -q "\"nev\": *\"$mire\"" "$n" 2>/dev/null && return 0; kill -0 "$pid" 2>/dev/null || return 1; sleep 0.2; done; return 1; }
indit() { nev=$1; shift; d="$ki/$nev"; mkdir -p "$d"; n="$d/naplo.jsonl"; : > "$n"; echo "== $nev"; "$prog" --naplo "$n" --film "$film" "$@" > "$d/program.txt" 2>&1 & pid=$!; }
lelo() {   # leállítás; ami 8 s alatt nem áll le, arról a visszakövetés is megmarad
  local i; kill -TERM "$pid" 2>/dev/null
  for i in $(seq 1 40); do kill -0 "$pid" 2>/dev/null || break; sleep 0.2; done
  if kill -0 "$pid" 2>/dev/null; then sample "$pid" 3 -file "$d/beragadt.txt" >/dev/null 2>&1; kill -KILL "$pid"; allit "$nev: a program leállt" nem k "8 s alatt nem állt le, lásd $nev/beragadt.txt"; fi
  wait "$pid" 2>/dev/null; kod=$?
}
kepek() { local i; for i in $(seq 1 6); do screencapture -x "$d/$1-$i.png" 2>> "$d/screencapture.txt"; sleep 0.3; done; }   # az elemzés a film után
elemez() {   # $1: állapot, a többi a képolvasónak
  local i r a=$1; shift; for i in 1 2 3 4 5 6; do r=$(python3 "$itt/kepolvaso.py" "$d/$a-$i.png" "$@" 2>&1 | tail -n1); echo "$r" >> "$d/kepek-$a.jsonl"; done
  python3 - "$d/kepek-$a.jsonl" > "$d/kepek-$a.txt" <<'P'
import json, sys
r = []
for l in open(sys.argv[1], encoding="utf-8"):
    try: r.append(json.loads(l))
    except ValueError: r.append({"ok": False, "hiba": "a képolvasó hibázott: " + l.strip()[:120]})
jo = [x["kocka"] for x in r if x.get("ok")]
halad = len(jo) > 1 and all(b > a for a, b in zip(jo, jo[1:]))
hibak = sorted({x.get("hiba", "") for x in r if not x.get("ok")})
print("igen" if len(jo) * 4 >= len(r) * 3 and halad else "nem")   # egy-egy kép két kocka közé eshet
print(f"{len(jo)}/{len(r)} kép olvasható, kockák: {jo}" + (f"; hibák: {hibak}" if hibak else ""))
P
}
motor() {   # a „zenelejátszó” végig szólt-e: a hívások száma nő, és nincs kimaradás
  python3 - "$n" <<'P'
import json, sys
m = []
for l in open(sys.argv[1], encoding="utf-8"):
    try: s = json.loads(l)
    except ValueError: continue
    if s.get("mit") == "motor": m.append(s)
if len(m) < 4: print("nem"); print(f"kevés mérés: {len(m)}"); sys.exit()
allt = max(b["ido"] - a["ido"] for a, b in zip(m, m[1:])); nott = all(b["hivas"] > a["hivas"] for a, b in zip(m, m[1:]))
kim = m[-1]["kimaradas"] - m[0]["kimaradas"]
print("igen" if nott and kim <= 2 and allt < 1.5 else "nem")   # a virtuális gép maga is kihagyhat egyet-kettőt
print(f"{len(m)} mérés, kimaradás {kim}, a leghosszabb szünet két mérés közt {allt:.2f} s")
P
}
motor_allit() { local r; r=$(motor); allit "$1" "$(echo "$r" | sed -n 1p)" k "$(echo "$r" | sed -n 2p)"; }

{ sw_vers; uname -a; sysctl -n machdep.cpu.brand_string hw.ncpu hw.memsize; system_profiler SPDisplaysDataType SPAudioDataType; csrutil status; } > "$ki/gep.txt" 2>&1
{ brew list --versions; ls -lL "$lib"; readlink "$lib"; otool -L "$lib"; codesign -dvv "$lib"; xattr -l "$lib"; du -shL "$(dirname "$lib")"; } > "$ki/konyvtar.txt" 2>&1
bash "$itt/minta.sh" "$film" 60 || { allit "Mintafilm" nem k "nem készült el"; exit 1; }

indit betoltes --forgatokonyv betoltes --konyvtar "$lib"
varj "$n" vege 60; lelo
if [ "$(utolso_all "$n")" = vege ]; then allit "A Homebrew könyvtára betöltődik a külön folyamatban" igen k "$(grep -o '"reszlet":[^}]*' "$n" | tail -n1 | cut -c1-200)"
else allit "A Homebrew könyvtára betöltődik a külön folyamatban" nem k "$(tail -n1 "$d/program.txt" | cut -c1-200)"; fi
grep '"allitas"' "$n" >> "$osszes"

indit film --forgatokonyv film --konyvtar "$lib"
for a in ablak teljes vissza; do
  if varj "$n" $a 40; then sleep 2; kepek $a; else screencapture -x "$d/$a-nincs.png" 2>/dev/null; fi
done
varj "$n" vege 40; lelo
for a in ablak teljes vissza; do
  if [ -e "$d/$a-1.png" ]; then
    if [ $a = teljes ]; then elemez $a --felulet --teljes; else elemez $a --felulet; fi
    allit "Képernyőkép: $a" "$(sed -n 1p "$d/kepek-$a.txt")" k "$(sed -n 2p "$d/kepek-$a.txt")"
  else allit "Képernyőkép: $a" nem k "a program nem jutott el idáig, vagy nem készült kép"; fi
done
motor_allit "A zene kimaradás nélkül szól a film alatt"
grep -E '"(kep|hang|allitas)"' "$n" >> "$osszes"

hibas() {   # $1: név, $2: jel a szolgáltatásnak (üres: a könyvtár a hibás), $3: könyvtár, $4: hibaüzenet határideje (mp)
  indit "$1" --forgatokonyv hiba --konyvtar "$3"
  if [ -n "$2" ]; then
    varj "$n" ablak 40; sleep 2; sp=$(grep '"szolgaltatas"' "$n" | tail -n1 | grep -o '[0-9]*' | tail -n1)
    [ -n "$sp" ] && [ "$sp" != "$pid" ] && kill "-$2" "$sp"
  fi
  if varj "$n" hiba-jelezve "$4"; then allit "$1: a program jelzi a hibát" igen k "$(grep 'hiba-jelezve' "$n" | tail -n1 | cut -c1-200)"; else allit "$1: a program jelzi a hibát" nem k "$4 s alatt nem jelezte"; fi
  sleep 1; screencapture -x "$d/hiba.png" 2>/dev/null
  if [ -n "$2" ]; then if varj "$n" ujra 20; then allit "$1: a film utána újraindítható" igen k ""; else allit "$1: a film utána újraindítható" nem k "20 s alatt nem indult újra"; fi; fi
  sleep 3; if kill -0 "$pid" 2>/dev/null; then allit "$1: a főprogram él" igen k ""; else allit "$1: a főprogram él" nem k "leállt"; fi
  motor_allit "$1: a zene közben is szól"; lelo
}
hibas osszeomlas SEGV "$lib" 10
hibas lefagyas STOP "$lib" 15
hibas rossz-konyvtar "" "$rosszlib" 30
hibas nincs-konyvtar "" "$ki/ilyen-nincs.dylib" 30

mkdir -p "$ki/osszeomlasok"; cp -p "$HOME"/Library/Logs/DiagnosticReports/*AqVideo* "$ki/osszeomlasok/" 2>/dev/null
log show --style compact --last "$(( ($(date +%s) - kezdet) / 60 + 1 ))m" --predicate 'process BEGINSWITH "AqVideo" OR process == "tccd" OR (process == "kernel" AND eventMessage CONTAINS "AqVideo")' 2>/dev/null | tail -n 4000 > "$ki/rendszernaplo.txt"
echo; python3 "$itt/ertekelo.py" "$osszes" | tee "$ki/eredmeny.md"; exit "${PIPESTATUS[0]}"
