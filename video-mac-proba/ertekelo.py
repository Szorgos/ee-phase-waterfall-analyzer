#!/usr/bin/env python3
"""A Mac-próba naplójának értékelése: ertekelo.py <naplo.jsonl>   (Markdown-táblázat a kimenetre; 0: minden kötelező sor jó)

A napló soronként egy JSON (a próbaprogram és a munkafolyamat írja):
  {"mit":"kep","ido":s,"kocka":n}      a képernyőre adott kocka (a képpontokból olvasott sorszám), a gép órája szerint
  {"mit":"hang","ido":s,"mp":k}        a k. másodperc sípja ekkor ment ki a kimenetre
  {"mit":"allitas","nev":"…","ok":true|false|null,"kotelezo":true,"reszlet":"…"}   null: ezen a gépen nem mérhető
"""
import json, statistics, sys

FPS, HATAR_MS, SODRODAS_MS, MEGALLAS_S = 30, 40, 20, 0.5

def szinkron(sorok):
    """A k. síp és a k*30. kocka időkülönbsége; pozitív: a kép késik."""
    kep, hang = {}, {}
    for s in sorok:
        if s.get("mit") == "kep": kep.setdefault(s["kocka"], s["ido"])
        elif s.get("mit") == "hang": hang.setdefault(s["mp"], s["ido"])
    elt = []
    for k, t in sorted(hang.items()):
        # ha épp az a kocka kimaradt, a szomszédjából számolunk vissza
        for d in (0, 1, -1, 2, -2):
            if k * FPS + d in kep: elt.append((k, (kep[k * FPS + d] - d / FPS - t) * 1000)); break
    idok = sorted(kep.values())
    res = max((b - a for a, b in zip(idok, idok[1:])), default=0)
    return elt, res, len(kep), len(hang)

def ertekel(sorok):
    ki = []
    if any(s.get("mit") in ("kep", "hang") for s in sorok):
        elt, res, nk, nh = szinkron(sorok)
        if len(elt) < 10:
            ki.append(("Kép és hang együtt", False, True, f"kevés összevethető pont: {len(elt)} (kocka: {nk}, síp: {nh})"))
        else:
            v = [e for _, e in elt]
            n = max(3, len(v) // 4)
            m, sod = statistics.median(v), statistics.median(v[-n:]) - statistics.median(v[:n])
            ki.append(("Kép és hang együtt", abs(m) <= HATAR_MS, True, f"középérték {m:+.1f} ms, szélső {min(v):+.1f} / {max(v):+.1f} ms, {len(v)} pont"))
            ki.append(("Nem csúszik el", abs(sod) <= SODRODAS_MS, True, f"a film eleje és vége között {sod:+.1f} ms"))
            ki.append(("A kép folyamatosan halad", res <= MEGALLAS_S, True, f"a leghosszabb állás {res * 1000:.0f} ms"))
    for s in sorok:
        if s.get("mit") == "allitas": ki.append((s["nev"], s["ok"], s.get("kotelezo", True), s.get("reszlet", "")))
    return ki

if __name__ == "__main__":
    sorok, rossz = [], 0
    try:
        with open(sys.argv[1], encoding="utf-8") as f:
            for l in f:
                try: sorok.append(json.loads(l))
                except ValueError: rossz += 1   # összeomláskor az utolsó sor csonka lehet
    except OSError as e: print(f"Nincs napló: {e}"); sys.exit(2)
    ki = ertekel(sorok)
    print("| Állítás | Eredmény | Részlet |\n| --- | --- | --- |")
    for nev, ok, kot, r in ki: print(f"| {nev} | {'nem mérhető' if ok is None else 'jó' if ok else '**HIBA**' if kot else 'nem (nem kötelező)'} | {r} |")
    if rossz: print(f"\n{rossz} csonka naplósor kimaradt.")
    if not ki: print("\nA napló nem tartalmaz eredményt.")
    sys.exit(0 if ki and all(ok is not False or not kot for _, ok, kot, _ in ki) else 1)
