#!/usr/bin/env python3
"""A mintafilm (minta.sh) megkeresése és elolvasása egy képernyőképen. Kell hozzá: ffmpeg.

kepolvaso.py <kep.png> [--teljes] [--felulet]      kimenet: egy JSON-sor; kilépési kód: 0, ha a film látszik és olvasható
--teljes: a filmnek a kép szélességének legalább 98%-át ki kell töltenie (teljes képernyő)
--felulet: a próbaprogram zöld jele (1160–1240, 650–700) a webes felületen van; ha látszik, a felület tényleg a film fölött áll
"""
import json, subprocess, sys

def meret(f):
    s = subprocess.run(["ffprobe", "-v", "error", "-select_streams", "v:0", "-show_entries", "stream=width,height", "-of", "csv=p=0", f],
                       capture_output=True, text=True, check=True).stdout.strip().split(",")
    return int(s[0]), int(s[1])

def olvas(f, teljes=False, felulet=False):
    w, h = meret(f)
    px = subprocess.run(["ffmpeg", "-v", "error", "-i", f, "-frames:v", "1", "-f", "rawvideo", "-pix_fmt", "rgb24", "-"], capture_output=True, check=True).stdout
    def p(x, y):
        i = (min(max(int(y), 0), h - 1) * w + min(max(int(x), 0), w - 1)) * 3
        return px[i], px[i + 1], px[i + 2]
    minta = [p(x, y) for y in range(0, h, max(1, h // 60)) for x in range(0, w, max(1, w // 80))]
    if all(max(c[j] for c in minta) - min(c[j] for c in minta) < 8 for j in range(3)): return {"kep": f, "meret": [w, h], "ok": False, "ures": True, "hiba": "a kép üres"}
    # tág határok: a kijelző színkezelése eltolhatja az árnyalatokat
    bibor = lambda c: c[0] > 150 and c[2] > 150 and c[1] < 130 and min(c[0], c[2]) - c[1] > 90
    cian = lambda c: c[1] > 150 and c[2] > 150 and c[0] < 150 and min(c[1], c[2]) - c[0] > 70
    def sav(jo, tol=0):   # az első legalább 5 soros, széles sáv: (felső sor, bal, jobb)
        db = 0
        for y in range(tol, h):
            xs = [x for x in range(0, w, 4) if jo(p(x, y))]
            if len(xs) * 4 > w * 0.1 and len(xs) * 4 > (xs[-1] - xs[0]) * 0.6:
                db += 1
                if db == 5: return y - 4, xs[0], xs[-1] + 4
            else: db = 0
        return None
    ki = {"kep": f, "meret": [w, h], "ok": False}
    a = sav(bibor)
    if not a: return {**ki, "ok": False, "hiba": "a film felső (bíbor) sávja nem látszik"}
    b = sav(cian, a[0])
    if not b:
        fent = sav(cian)
        return {**ki, "hiba": "a kép FEJJEL LEFELÉ áll" if fent and fent[0] < a[0] else "a film középső (cián) sávja nem látszik"}
    y0, x0, x1 = a
    sx, sy = (x1 - x0) / 1280, (b[0] - y0) / 300
    ki["film"] = {"x": x0, "y": y0, "szelesseg": x1 - x0, "nyujtas": round(sx / sy, 3)}
    if not 0.96 < sx / sy < 1.04: return {**ki, "hiba": "a kép torz vagy részben takart"}
    if teljes and (x1 - x0) < w * 0.98: return {**ki, "hiba": "nem tölti ki a képernyőt"}
    def cella(i, y):   # a cella közepe körüli átlag
        k = [p(x0 + (i * 80 + 40 + dx) * sx, y0 + (y + dy) * sy) for dx in (-15, 0, 15) for dy in (-15, 0, 15)]
        return tuple(sum(c[j] for c in k) / len(k) for j in range(3))
    fent, lent = [cella(i, 160) for i in range(16)], [cella(i, 250) for i in range(14)]
    vil = lambda c: sum(c) / 3 > 127
    if not all(vil(fent[i]) != vil(lent[i]) for i in range(14)): return {**ki, "hiba": "a kódsor nem olvasható (takart vagy két kocka keveredik)"}
    bit = [vil(c) for c in fent[:14]]
    if not bit[0] or bit[13]: return {**ki, "hiba": "a kódsor eleje vagy vége rossz (tükrözött kép?)"}
    if sum(bit[1:12]) % 2 != bit[12]: return {**ki, "hiba": "a párosság nem egyezik"}
    r, k = fent[14], fent[15]
    if not (r[0] > r[2] + 80 and k[2] > k[0] + 80): return {**ki, "hiba": "a piros és a kék felcserélődött vagy hiányzik", "piros": r, "kek": k}
    if felulet:
        z = p(x0 + 1200 * sx, y0 + 675 * sy)
        if not (z[1] > z[0] + 80 and z[1] > z[2] + 80): return {**ki, "hiba": "a webes felület nem látszik a film fölött", "zold": z}
    return {**ki, "ok": True, "kocka": sum(1 << i for i in range(11) if bit[i + 1]), "piros": [round(v) for v in r], "kek": [round(v) for v in k]}

if __name__ == "__main__":
    r = olvas(sys.argv[1], "--teljes" in sys.argv, "--felulet" in sys.argv)
    print(json.dumps(r, ensure_ascii=False))
    sys.exit(0 if r["ok"] else 1)
