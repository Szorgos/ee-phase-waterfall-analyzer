#!/usr/bin/env python3
"""A Felharmonikusok végfok-modelljének táblázatai: include/harmonics_curves.hpp.

    python3 tools/tube_curve_gen.py           megírja a fejlécet
    python3 tools/tube_curve_gen.py --check   hibával leáll, ha a fejléc nem a program kimenete

Mit számol (csak a szabványos könyvtárral, így bármelyik gépen ugyanazt adja):
 1. Jelleggörbék: egy végfok pillanatnyi kimenete a bemenet függvényében, csőegyenletekből (N. Koren, "Improved Vacuum
    Tube Models for SPICE Simulations", Glass Audio, 1996) és munkaegyenesből. A tárolt érték a görbe és az egyenes
    különbsége: delta(x) = f(x) - x, ahol f(0) = 0, f'(0) = 1, és x = 1 a névleges teljes kivezérlés (a vezérlőrács
    csúcsfeszültsége a rácselőfeszültséggel egyenlő; ez egyik kapcsolásnál sem több az adatlap névleges kivezérlésénél). x > 1 fölött a modell rácsáram nélkül folytatódik: ez a
    felületen az "Erősebb, mint a valóságban" tartomány.
 2. Az ellenütemű kapcsolás lassú munkapont-eltolódása: a katódellenálláson a jel átlagárama nagyobb előfeszültséget
    ejt, ezért tartós hangos jelnél a fokozat összenyom. Néhány eltolódott munkapontra (SHIFT_V) külön jelleggörbe
    készül, és melléjük az a feszültség, ahová a csövek átlagárama a katódot húzná; a motor ezek között úsztat. A két
    cső közös eltolódást kap (a csőpár-eltérés nyugalmi hatását a jelleggörbe adja). Az egyvégű kapcsolásnál ugyanez
    legfeljebb 0,1 dB szintet és 1 dB 2. felharmonikust változtatna, ezért kimarad.
 3. A hangszóró visszahatása: H = Z / (Z + R), Z egy tipikus kétutas hangsugárzó impedanciája, másodrendű analóg tagokban.

A csövek paramétereinek eredete: gyári adatlapok munkapontjaira és jelleggörbéire illesztve; a teljesítmény és a
torzítás nem szerepelt az illesztésben, az volt a próba. Az ellenütemű munkapontot viszont a próbák ismeretében
választottuk, ezért ott az egyezés gyengébb bizonyíték. Az adatlapok, a leolvasott pontok és a próba a belső
csoves-modell-2026-12-27 jegyzetben vannak (ATNEZES.md, ellenorzes_*.py).

A katódkondenzátor értékét az adatlap nem közli. PP_CK a mi választásunk: ezzel a katódkör töréspontja 8 Hz alatt van,
tehát a hallható sávban valóban áthidal, ahogy az adatlap mérése feltételezi; a kapacitás szokásos kereskedelmi érték.

Amit a modell NEM tartalmaz: meghajtófokozat, visszacsatolás, kimenő transzformátor, tápegység, rácsáram, öregedés.
"""
import cmath
import math
import os
import sys

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "include", "harmonics_curves.hpp")
POINTS, RANGE = 513, 2.0

# Egyvégű trióda: 350 V, -74 V, 4000 ohm
SE = dict(mu=3.979, ex=1.580, kg1=1328.369, kp=40.921, kvb=2375.075)
SE_VB, SE_VG, SE_RL = 350.0, -74.0, 4000.0
# Ellenütemű, triódának kötött végpentódák: 430 V, csövenként 440 ohm áthidalt katódellenállás, 5000 ohm anódtól anódig
PP = dict(mu=11.78, ex=1.4543, kk=283.23, kp=61.591, d=0.058273)
PP_VB, PP_RK, PP_RAA, PP_CK = 430.0, 440.0, 5000.0, 250e-6
SHIFT_V = (0.0, 1.0, 2.5, 5.0, 8.0, 12.0)   # a katódfeszültség eltolódása a nyugalmihoz képest
MISMATCH = (0.0, 0.05, 0.10)

LOAD_OHM = (0.6, 1.5, 2.5)


def softplus(a):
    return a if a > 30.0 else math.log1p(math.exp(max(a, -60.0)))


def triode(va, vg, p):
    va = max(va, 0.0)
    e = va / p["kp"] * softplus(p["kp"] * (1 / p["mu"] + vg / math.sqrt(p["kvb"] + va * va)))
    return e ** p["ex"] / p["kg1"]


def cathode(v, vg, p):
    """Triódának kötött pentóda teljes katódárama (a segédrács az anódra kötve, ezért az áramok elosztása nem számít)."""
    e = max(v, 1.0) * (1 + p["d"])
    return (e / p["kp"] * softplus(p["kp"] * (1 / p["mu"] + vg / e))) ** p["ex"] / p["kk"]

def bisect(f, lo, hi):
    """Növekvő f gyöke."""
    for _ in range(80):
        mid = 0.5 * (lo + hi)
        if f(mid) > 0:
            hi = mid
        else:
            lo = mid
    return 0.5 * (lo + hi)


def single_ended(vin):
    """Az anódkör jelfeszültsége (V), a bemenettel azonos előjellel."""
    iq = triode(SE_VB, SE_VG, SE)
    i = bisect(lambda x: x - triode(SE_VB - (x - iq) * SE_RL, SE_VG + vin, SE), 0.0, iq + SE_VB / SE_RL + 0.5)
    return (i - iq) * SE_RL


# Nyugalmi katódfeszültség: ennyi előfeszültséget ad a saját árama a katódellenálláson
PP_VK = bisect(lambda k: k - PP_RK * cathode(PP_VB - k, -k, PP), 0.0, 100.0)


def push_pull(vin, mismatch, shift=0.0):
    """Két cső egy primeren; a fél primer feszültsége (V). mismatch: a 2. cső többletárama, shift: a munkapont eltolódása."""
    vk = PP_VK + shift
    r, va = PP_RAA / 4.0, PP_VB - vk
    return bisect(lambda v: v - r * (cathode(va - v, vin - vk, PP) - (1 + mismatch) * cathode(va + v, -vin - vk, PP)), -va, va)


def bias_target(vin, shift):
    """Ide húzná a katódot a két cső pillanatnyi átlagárama (V, a nyugalmihoz képest)."""
    va = PP_VB - PP_VK - shift
    v = push_pull(vin, 0.0, shift)
    return PP_RK * 0.5 * (cathode(va - v, vin - PP_VK - shift, PP) + cathode(va + v, -vin - PP_VK - shift, PP)) - PP_VK


def slope0(stage):
    """Ötpontos derivált a nyugalmi pontban."""
    h = 0.02
    return (stage(-2 * h) - 8 * stage(-h) + 8 * stage(h) - stage(2 * h)) / (12 * h)


XS = [RANGE * (2 * i / (POINTS - 1) - 1) for i in range(POINTS)]


def delta(stage, slope=None):
    """slope: az egyenes meredeksége; eltolódott munkapontnál is a nyugalmié, így a halkulás a görbében marad."""
    zero, slope = stage(0.0), slope or slope0(stage)
    return [(stage(x) - zero) / slope - x for x in XS]


# ---------------------------------------------------------------------------------------------- hangszóró

SPK_R, SPK_L = 5.6, 0.00018
SPK_PEAKS = ((32.0, 12.5, 4.5), (78.0, 15.5, 3.8), (2200.0, 8.5, 1.4))   # Hz, ohm, Q


def poly_mul(a, b):
    r = [0.0] * (len(a) + len(b) - 1)
    for i, x in enumerate(a):
        for j, y in enumerate(b):
            r[i + j] += x * y
    return r


def poly_add(a, b):
    n = max(len(a), len(b))
    a, b = [0.0] * (n - len(a)) + a, [0.0] * (n - len(b)) + b
    return [x + y for x, y in zip(a, b)]


def roots(p):
    """Durand–Kerner, skálázott változóval."""
    n = len(p) - 1
    scale = abs(p[-1] / p[0]) ** (1 / n)
    q = [c / p[0] / scale ** k for k, c in enumerate(p)]
    z = [cmath.rect(1.0, 2 * math.pi * k / n + 0.4) for k in range(n)]
    for _ in range(3000):
        step = 0.0
        for i in range(n):
            v = 0j
            for c in q:
                v = v * z[i] + c
            d = 1.0 + 0j
            for j in range(n):
                if j != i:
                    d *= z[i] - z[j]
            z[i] -= v / d
            step = max(step, abs(v / d / z[i]))
        if step < 1e-15:
            break
    return [r * scale for r in z]


def sections(p):
    """A polinom (főegyüttható 1) másodrendű tagjai, a gyökök nagysága szerint; a maradék valós gyök elsőrendű tag."""
    rs = roots(p)
    out = [(1.0, -2 * r.real, abs(r) ** 2) for r in rs if r.imag > 1e-6 * abs(r)]
    real = sorted(r.real for r in rs if abs(r.imag) <= 1e-6 * abs(r))
    while len(real) >= 2:
        a, b = real.pop(), real.pop()
        out.append((1.0, -(a + b), a * b))
    out.sort(key=lambda s: s[2])
    if real:
        out.append((0.0, 1.0, -real[0]))
    return out


def speaker():
    den = [1.0]
    for f, _, q in SPK_PEAKS:
        w = 2 * math.pi * f
        den = poly_mul(den, [1.0, w / q, w * w])
    num = poly_mul([SPK_L, SPK_R], den)
    for i, (f, r, q) in enumerate(SPK_PEAKS):
        t = [r * 2 * math.pi * f / q, 0.0]
        for j, (f2, _, q2) in enumerate(SPK_PEAKS):
            if j != i:
                w = 2 * math.pi * f2
                t = poly_mul(t, [1.0, w / q2, w * w])
        num = poly_add(num, t)
    return num, den


def impedance(f):
    z = SPK_R + 2j * math.pi * f * SPK_L
    for f0, r, q in SPK_PEAKS:
        z += r / (1 + 1j * q * (f / f0 - f0 / f))
    return z


def load_db(f, r):
    g = lambda x: abs(impedance(x) / (impedance(x) + r))
    return 20 * math.log10(g(f) / g(1000.0))


def k_weight(f):
    """ITU-R BS.1770 K-súlyozás teljesítményátvitele 48 kHz-en."""
    z = cmath.exp(-2j * math.pi * f / 48000)

    def bq(b, a):
        return abs((b[0] + b[1] * z + b[2] * z * z) / (a[0] + a[1] * z + a[2] * z * z)) ** 2

    k = math.tan(math.pi * 1681.974450955533 / 48000)
    q, vh = 0.7071752369554196, 10 ** (3.999843853973347 / 20)
    vb = vh ** 0.4996667741545416
    s = bq((vh + vb * k / q + k * k, 2 * (k * k - vh), vh - vb * k / q + k * k),
           (1 + k / q + k * k, 2 * (k * k - 1), 1 - k / q + k * k))
    k, q = math.tan(math.pi * 38.13547087602444 / 48000), 0.5003270373238773
    return s * bq((1, -2, 1), (1 + k / q + k * k, 2 * (k * k - 1), 1 - k / q + k * k))


def load_match(r):
    """A visszahatás K-súlyozott rózsazajon mért erősítésének ellentettje (dB)."""
    fs = [20 * 1000 ** ((i + 0.5) / 2000) for i in range(2000)]
    w = [k_weight(f) for f in fs]
    return -10 * math.log10(sum(a * 10 ** (load_db(f, r) / 10) for a, f in zip(w, fs)) / sum(w))


# ---------------------------------------------------------------------------------------------- kimenet

def fmt(v):
    return "0" if v == 0 else f"{v:.10g}"


def render():
    data = []
    data.append(("egyvégű", delta(lambda x: single_ended(x * -SE_VG))))
    for m in MISMATCH:
        slope = slope0(lambda x: push_pull(x * PP_VK, m))
        for s in SHIFT_V:
            data.append((f"ellenütemű, {m * 100:.0f} % csőpár-eltérés, +{s:.0f} V", delta(lambda x: push_pull(x * PP_VK, m, s), slope)))
    bias = [(f"+{s:.0f} V", [bias_target(x * PP_VK, s) for x in XS]) for s in SHIFT_V]
    num, den = speaker()
    ln = ["#pragma once", "/**", " * @file harmonics_curves.hpp",
          " * @brief GENERÁLT FÁJL (tools/tube_curve_gen.py): a Felharmonikusok végfok-modelljének táblázatai. Kézzel ne szerkeszd.",
          " */", "", "namespace ee_analyzer::harm::curves {", "",
          f"constexpr int kPoints = {POINTS};      // egyenletes lépés a [-kRange, kRange] tartományban",
          f"constexpr double kRange = {RANGE};",
          f"constexpr int kShifts = {len(SHIFT_V)};         // az ellenütemű munkapont eltolódásának lépései",
          "inline constexpr double kShiftV[kShifts] = { " + ", ".join(fmt(s) for s in SHIFT_V) + " };   // V",
          f"constexpr double kBiasTau = {fmt(PP_RK * PP_CK)};     // s: a katódellenállás és a kondenzátor szorzata",
          f"constexpr int kCurves = 1 + {len(MISMATCH)} * kShifts;   // egyvégű; ellenütemű 0 / 5 / 10 % csőpár-eltéréssel, eltolódásonként", "",
          "/** delta(x) = f(x) - x; x = 1: névleges teljes kivezérlés, a nyugalmi munkapontban f'(0) = 1. */",
          "inline constexpr double kDelta[kCurves][kPoints] = {"]

    def table(rows):
        for name, ys in rows:
            ln.append(f"    {{   // {name}")
            for i in range(0, POINTS, 8):
                ln.append("        " + " ".join(fmt(y) + "," for y in ys[i:i + 8]))
            ln.append("    },")

    table(data)
    ln += ["};", "/** Ide húzná a munkapontot a csövek átlagárama x-nél (V, a nyugalmihoz képest). */", "inline constexpr double kBias[kShifts][kPoints] = {"]
    table(bias)
    ln += ["};", "", "/** A hangszóró visszahatása: Z / (Z + R) analóg tagjai { s², s, 1 } szerint, R = 0,6 / 1,5 / 2,5 ohm. */",
           f"constexpr int kLoads = {len(LOAD_OHM)}, kLoadSections = 4;"]
    dens = []
    ln.append("inline constexpr double kLoadNum[kLoads][kLoadSections][3] = {")
    zs = sections(num)
    for r in LOAD_OHM:
        ln.append("    { " + ", ".join("{ " + ", ".join(fmt(c) for c in s) + " }" for s in zs) + " },")
        dens.append(sections(poly_add(num, [r * c for c in den])))
    ln += ["};", "inline constexpr double kLoadDen[kLoads][kLoadSections][3] = {"]
    for d in dens:
        ln.append("    { " + ", ".join("{ " + ", ".join(fmt(c) for c in s) + " }" for s in d) + " },")
    ln += ["};", "/** Ennyi dB adja vissza a K-súlyozott rózsazaj hangerejét (1 kHz-re normált szűrőnél). */",
           "inline constexpr double kLoadMatchDb[kLoads] = { " + ", ".join(fmt(load_match(r)) for r in LOAD_OHM) + " };", "",
           "} // namespace ee_analyzer::harm::curves", ""]
    return "\n".join(ln)


def main():
    text = render()
    if "--check" in sys.argv:
        with open(OUT, encoding="utf-8") as f:
            old = f.read()
        # Az utolsó jegyek gépenként eltérhetnek (libm): a számokat 1e-9 tűréssel vetjük össze
        a, b = old.replace(",", " ").split(), text.replace(",", " ").split()
        same = len(a) == len(b)
        for x, y in zip(a, b):
            if x != y:
                try:
                    same = same and abs(float(x) - float(y)) <= 1e-9 * max(1.0, abs(float(y)))
                except ValueError:
                    same = False
        if not same:
            sys.exit("harmonics_curves.hpp nem a tube_curve_gen.py kimenete: futtasd a programot")
        print("harmonics_curves.hpp rendben")
        return
    with open(OUT, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    print("kész:", os.path.normpath(OUT))


if __name__ == "__main__":
    main()
