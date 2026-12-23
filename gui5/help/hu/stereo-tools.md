---
id: stereo-tools
title: "Stereo Tools: a sztereó kép állítása"
lang: hu
group: hangzas
order: 9
platforms: [linux, pi, windows, macos]
keywords: [sztereó, szélesség, balansz, mono, közép, oldal]
phrases: [szélesebb hangtér, balansz eltolás, énekes hang kivétele, térhatás]
related: [crossfeed, csatornak-dither, mono-melyvagas]
checked: 15b7bf5
---

**Röviden:** szélesítheted vagy szűkítheted a teret, és a két oldal egyensúlyát is beállíthatod.

## Mire jó?
A sztereó hangban van egy **közép** (ami mindkét oldalon egyforma, általában az ének) és egy **oldal** (amiben a két oldal
eltér, például a terem hangja). Ez a modul a kettőt külön is tudja állítani.

## Mikor használd?
- Ha a zene túl szűk vagy túl széles.
- Ha az ének elvész a hangszerek mögött.
- Ha az egyik oldal hangosabb a másiknál.

A legtöbb embernek erre nincs szüksége. Csaknem húsz beállítása van, de többnyire egy-kettő elég.

## Lépések
1. Nyisd meg a [Hangzás](ui:view.sound) lapot, válaszd a [Stereo Tools](ui:mod.stereo) modult, és kapcsold be.
2. A térhez húzd a [Sztereó alap (Stereo base)](ui:ctl.stStereoBase) csúszkát. 0 az eredeti, balra szűkebb, jobbra szélesebb.
   Kezdésnek 0,1–0,2 jó lehet.
3. Ha az éneket emelnéd ki, a [Középső szint (Mid level)](ui:ctl.stMlev) értékét vidd feljebb;
   1–2 dB jó kiindulás lehet.
4. Ha az egyik oldal hangosabb, a [Kimeneti balansz (Balance out)](ui:ctl.stBalanceOut) segít.
5. Váltogass a [Feldolgozott](ui:ab.processed) és az [Eredeti](ui:ab.original) között.

## A többi beállítás
- [Oldalsó szint (Side level)](ui:ctl.stSlev) – a terem és a szélső hangszerek hangereje.
- [Bal fázisfordítás (Phase L)](ui:ctl.stPhasel) és párja – megfordítja az egyik oldal jelét. Akkor kell, ha egy hangfal
  fordítva van bekötve. Jobb a kábelt kijavítani.
- [Lágy vágás (Softclip)](ui:ctl.stSoftclip) – lekerekíti a túl nagy csúcsokat. Szándékos színezés, nem védelem.
- [Csatornamód (Mode)](ui:ctl.stMode) – különleges felvételekhez. Hagyd az első értéken.
- **Dry** és **Wet** – az eredeti és az átalakított hang aránya.

## Mit hallasz tőle?
Szélesítésnél a hangszerek távolabb kerülnek egymástól, szűkítésnél közelebb. A hangszín alig változik.

## Gyakori hibák
- **Üres vagy furcsa lett a hang közepe.** Túl szélesre húztad. Vidd vissza 0 felé.
- **Eltűnt a basszus.** Valószínűleg az egyik oldal fázisa meg van fordítva. Kapcsold ki mindkettőt.
- **Elállítottál valamit, és nem tudod, mit.** Kapcsold ki a modult: a hang azonnal az eredeti.

## Korlátok
- Mono felvételből nem csinál sztereót.
- Ha azért szól az egyik oldal hangosabban, mert közelebb ülsz hozzá, a [Csatornák](ui:os.tab) modul a jobb megoldás.
