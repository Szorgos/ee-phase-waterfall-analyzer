#!/bin/bash
# A futtat.sh helyi próbája Mac nélkül: utánzott próbaprogram és utánzott macOS-parancsok. Azt mutatja meg, hogy a forgatókönyv
# végigfut, a jót jónak, a hibásat hibásnak mondja, és minden adat megmarad. A valódi próbaprogramot NEM helyettesíti.
cd "$(dirname "$0")" || exit 2
t=$(mktemp -d); trap 'rm -rf "$t"' EXIT; mkdir "$t/bin" "$t/home"
cat > "$t/prog" <<'P'
#!/usr/bin/env python3
import json, os, signal, subprocess, sys, threading, time
a = dict(zip(sys.argv[1::2], sys.argv[2::2])); mod = os.environ.get("MUTANS", "")
f = open(a["--naplo"], "a"); z = threading.Lock(); t0 = time.time()
def ir(**k):
    with z: f.write(json.dumps(k, ensure_ascii=False) + "\n"); f.flush()
def all_(n, r=""): open(os.environ["ALLAPOT"], "w").write(f"{n} {t0}"); ir(mit="all", nev=n, reszlet=r)
def motor():
    n = 0
    while True: n += 40; ir(mit="motor", ido=time.time(), hivas=n, kimaradas=3 if mod == "kihagy" and n > 200 else 0); time.sleep(0.5)
threading.Thread(target=motor, daemon=True).start()
def szolg():
    p = subprocess.Popen(["sleep", "300"]); ir(mit="szolgaltatas", pid=p.pid); return p
fk = a["--forgatokonyv"]
if fk == "betoltes": ir(mit="allitas", nev="VideoToolbox", ok=None, kotelezo=False, reszlet="utánzat"); all_("vege", "mpv 0.42.0"); time.sleep(0.5); sys.exit(0)
if fk == "film":
    szolg()
    for n in range(60 * 30): ir(mit="kep", ido=t0 + n / 30 + 0.012, kocka=n)
    for k in range(60): ir(mit="hang", ido=t0 + k, mp=k)
    for n in ("ablak", "teljes", "vissza"): all_(n); time.sleep(8)
    all_("vege"); sys.exit(0)
if "nincs" in a["--konyvtar"] or "rossz" in a["--konyvtar"]: time.sleep(0.5); all_("hiba-jelezve", "a könyvtár nem használható"); time.sleep(300)
p = szolg(); all_("ablak")
while True:
    r = p.poll(); st = open(f"/proc/{p.pid}/stat").read().split()[2] if r is None else "Z"
    if r is not None or st == "T":
        if mod == "meghal": os._exit(139)
        if r is None: p.kill()
        if mod != "nema": time.sleep(1); all_("hiba-jelezve", "a videólejátszó leállt")
        p = szolg(); time.sleep(1); all_("ujra")
    time.sleep(0.1)
P
# a képernyőkép: a mintafilm éppen aktuális kockája egy 1920x1080-as képernyőn
cat > "$t/bin/screencapture" <<'P'
#!/bin/bash
read -r a t0 < "$ALLAPOT"; n=$(python3 -c "import time; print(int((time.time()-$t0)*30))")
z="drawbox=1160:650:80:50:0x00FF00:fill"; [ "${MUTANS:-}" = alatta ] && z=null
case "$a" in ablak|vissza|ujra) v="$z,scale=960:-2,pad=1920:1080:300:200:0x0A0F15";; teljes) v="$z,scale=1920:-2"; [ "${MUTANS:-}" = kicsi ] && v="$z,scale=960:-2,pad=1920:1080:300:200";; *) v="drawbox=0:0:1280:720:black:fill";; esac
[ "${MUTANS:-}" = all ] && n=30; [ "${MUTANS:-}" = fekete ] && v="drawbox=0:0:1280:720:black:fill"
ffmpeg -v error -y -ss "$(python3 -c "print(max(0,$n/30-0.001))")" -i "$FILM" -vf "$v" -frames:v 1 "${@: -1}"
P
for c in sw_vers sysctl system_profiler csrutil brew otool codesign xattr sample log; do printf '#!/bin/bash\necho "utánzott %s"\n' $c > "$t/bin/$c"; done
chmod +x "$t/prog" "$t/bin/"*; touch "$t/libmpv.2.dylib" "$t/rossz.dylib"
export ALLAPOT="$t/allapot" HOME="$t/home" PATH="$t/bin:$PATH"; hiba=0; echo "ablak 0" > "$ALLAPOT"
eset() { export MUTANS=$1; FILM="$t/$2/minta.mkv" bash futtat.sh "$t/prog" "$t/libmpv.2.dylib" "$t/rossz.dylib" "$t/$2" > "$t/$2.txt" 2>&1; k=$?
  if [ $k = "$3" ] && { [ -z "$4" ] || grep -q "$4.*HIBA" "$t/$2/eredmeny.md"; }; then echo "OK    $2 (kód $k)"; else echo "HIBA  $2: kód $k, várt $3 / $4"; cat "$t/$2.txt"; hiba=1; fi; }
eset "" jo 0 ""; cat "$t/jo/eredmeny.md"; echo; (cd "$t/jo" && find . -type f | sort | tr '\n' ' '); echo
if [ "${1:-}" != rovid ]; then
  eset kicsi  nem-teljes  1 "Képernyőkép: teljes"
  eset alatta felulet-alatt 1 "Képernyőkép: vissza"
  eset all    allo-kep    1 "Képernyőkép: ablak"
  [ "${1:-}" = kepek ] || {
  eset meghal motor-hal   1 "osszeomlas: a főprogram él"
  eset nema   nem-jelez   1 "osszeomlas: a program jelzi"
  eset kihagy zene-akad   1 "zene kimaradás nélkül"; }
fi
[ $hiba = 0 ] && echo "A forgatókönyv helyi próbája rendben."; exit $hiba
