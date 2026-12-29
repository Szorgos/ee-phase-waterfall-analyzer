#!/bin/bash
# A mérőeszközök saját próbája, Mac nélkül: a jót elfogadják-e, és a rosszat elkapják-e. Kell hozzá: ffmpeg, python3.
cd "$(dirname "$0")" || exit 2
t=$(mktemp -d); trap 'rm -rf "$t"' EXIT
hiba=0
var() { local kell=$1 nev=$2; shift 2; out=$("$@" 2>&1); k=$?; if { [ "$kell" = jo ] && [ $k = 0 ]; } || { [ "$kell" = rossz ] && [ $k = 1 ]; }; then echo "OK    $nev"; else echo "HIBA  $nev (kód $k): $out"; hiba=1; fi; }
bash minta.sh "$t/f.mkv" 60 || exit 2
ls -l "$t/f.mkv" | awk '{print "a mintafilm " $5 " bájt"}'
kocka() { ffmpeg -v error -y -i "$t/f.mkv" -vf "select=eq(n\,$1),$2" -frames:v 1 "$t/$3.png"; }
for n in 0 1 777 1024 1799; do
  kocka $n null k; got=$(python3 kepolvaso.py "$t/k.png" | python3 -c 'import json,sys; print(json.load(sys.stdin).get("kocka"))')
  if [ "$got" = "$n" ]; then echo "OK    a(z) $n. kocka sorszáma"; else echo "HIBA  a(z) $n. kocka helyett: $got"; hiba=1; fi
done
kocka 777 "scale=931:-2,pad=1920:1080:411:180:0x0A0F15" ablak;   var jo    "kicsinyítve, egy ablakban" python3 kepolvaso.py "$t/ablak.png"
var rossz "ablakban nem számít teljes képernyőnek" python3 kepolvaso.py "$t/ablak.png" --teljes
kocka 777 "scale=1920:-2" telj;                                   var jo    "teljes képernyőn" python3 kepolvaso.py "$t/telj.png" --teljes
kocka 777 "scale=3024:-2,pad=3024:1964:0:130:black" retina;       var jo    "Retina, fekete sávval" python3 kepolvaso.py "$t/retina.png" --teljes
kocka 777 "drawbox=1160:650:80:50:0x00FF00:fill,scale=960:-2,pad=1920:1080:300:200" fel; var jo "a webes felület jele a film fölött" python3 kepolvaso.py "$t/fel.png" --felulet
var rossz "a felület jele hiányzik" python3 kepolvaso.py "$t/ablak.png" --felulet
kocka 777 "vflip" vf;                                             var rossz "fejjel lefelé" python3 kepolvaso.py "$t/vf.png"
kocka 777 "hflip" hf;                                             var rossz "tükrözve" python3 kepolvaso.py "$t/hf.png"
kocka 777 "colorchannelmixer=rr=0:rb=1:bb=0:br=1" cs;             var rossz "piros és kék felcserélve" python3 kepolvaso.py "$t/cs.png"
kocka 777 "drawbox=0:0:1280:720:black:fill" fk;                   var rossz "fekete kép" python3 kepolvaso.py "$t/fk.png"
kocka 777 "drawbox=300:110:300:190:0x0A0F15:fill" tk;             var rossz "a kódsor takarva" python3 kepolvaso.py "$t/tk.png"
kocka 777 "scale=1280:500" ny;                                    var rossz "összenyomva" python3 kepolvaso.py "$t/ny.png"
naplo() { python3 - "$@" > "$t/n.jsonl" <<'P'
import json, sys
kes, sod, all_, vege = float(sys.argv[1]), float(sys.argv[2]), float(sys.argv[3]), int(sys.argv[4])
for n in range(vege * 30):
    t = n / 30; print(json.dumps({"mit": "kep", "ido": 100 + t * (1 + sod) + kes + (all_ if t > 20 else 0), "kocka": n}))
for k in range(vege): print(json.dumps({"mit": "hang", "ido": 100 + k + (all_ if k > 20 else 0), "mp": k}))
P
}
naplo 0.010 0 0 60;     var jo    "10 ms eltérés belefér" python3 ertekelo.py "$t/n.jsonl"
naplo 0.200 0 0 60;     var rossz "200 ms késő kép" python3 ertekelo.py "$t/n.jsonl"
naplo -0.200 0 0 60;    var rossz "200 ms késő hang" python3 ertekelo.py "$t/n.jsonl"
naplo -0.02 0.0008 0 60; var rossz "lassan elcsúszó kép" python3 ertekelo.py "$t/n.jsonl"
naplo 0 0 1.5 60;       var rossz "másfél másodpercre megálló kép" python3 ertekelo.py "$t/n.jsonl"
naplo 0 0 0 4;          var rossz "négy másodpercnyi napló kevés" python3 ertekelo.py "$t/n.jsonl"
: > "$t/n.jsonl";       var rossz "üres napló" python3 ertekelo.py "$t/n.jsonl"
naplo 0 0 0 60; echo '{"mit":"allitas","nev":"x","ok":false}' >> "$t/n.jsonl"; var rossz "egy hibás állítás" python3 ertekelo.py "$t/n.jsonl"
naplo 0 0 0 60; echo '{"mit":"allitas","nev":"x","ok":null}' >> "$t/n.jsonl"; echo '{"mit":"kep","id' >> "$t/n.jsonl"; var jo "nem mérhető állítás és csonka sor nem hiba" python3 ertekelo.py "$t/n.jsonl"
# a forgatókönyv motor() mérése: az ítélet mellett a részlet sem lehet üres
eval "$(sed -n '/^motor() {/,/^}/p' futtat.sh)"; n="$t/m.jsonl"
mot() { python3 -c "import json; [print(json.dumps({'mit': 'motor', 'ido': i * 0.5, 'hivas': i * 40, 'kimaradas': $2 if i > 5 else 0})) for i in range(12)]" > "$n"; r=$(motor)
  if [ "$(echo "$r" | sed -n 1p)" = "$1" ] && echo "$r" | sed -n 2p | grep -q "^12 mérés, kimaradás $2,"; then echo "OK    a zene mérése, $2 kimaradás: $(echo "$r" | tr '\n' ' ')"; else echo "HIBA  a zene mérése ($2 kimaradás): $r"; hiba=1; fi; }
mot igen 0; mot nem 9
[ $hiba = 0 ] && echo "Minden rendben."; exit $hiba
