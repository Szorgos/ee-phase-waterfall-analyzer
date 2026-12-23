---
id: loudness
title: "Loudness: telt hang halkan is"
lang: hu
group: hangzas
order: 6
platforms: [linux, pi, windows, macos]
keywords: [loudness, halk, éjszaka, basszus, fül, hangerő]
phrases: [halkan nincs basszus, este halkan hallgatom, éjszakai zenehallgatás, kis hangerőn vékony]
related: [bass-enhancer, preamp-tulvezerles, autogain]
checked: 15b7bf5
---

**Röviden:** halk zenehallgatásnál visszaadja azt a mélyet és magasat, amelyet a füled ilyenkor kevésbé hall.

## Mire jó?
A fülünk halkan nem egyformán hall mindent: a mély és a legmagasabb hangok jobban eltűnnek, mint a közép. Ezért szól
vékonyan a zene este, lehalkítva. A Loudness úgy halkít, hogy a mélyet és a magasat kevésbé veszi vissza.

## Mikor használd?
- Este vagy irodában, ha halkan hallgatsz.
- Ha a zene hangosan jó, halkan viszont lapos.

Hangos zenehallgatáshoz kapcsold ki, mert ott nincs mit pótolni.

## Lépések
1. Indíts el egy ismert zenét, és állítsd be a hangerőt úgy, ahogy **hangosan** szeretnéd hallgatni.
2. Nyisd meg a [Hangzás](ui:view.sound) lapot, válaszd a [Loudness](ui:mod.loudness) modult, és kapcsold be.
3. A zenét most ne az erősítőn halkítsd, hanem itt: húzd lejjebb a [Hangerőszint (Volume)](ui:ctl.loudVolume) csúszkát.
   Este a −20 dB jó kiindulás lehet, de nincs kötelező érték: a füled döntsön.
4. Váltogass a [Feldolgozott](ui:ab.processed) és az [Eredeti](ui:ab.original) között. A kettő egyforma hangerőn szól,
   így csak a hangszínt hasonlítod össze.

## A többi beállítás
- [Szabvány (Standard)](ui:ctl.loudStd) – melyik hallásmérés szerint számoljon. Az alapértéket nyugodtan meghagyhatod.
- [Üzemmód (Mode)](ui:ctl.loudMode) – az FFT pontosabb, de késlelteti a hangot. Videóhoz az
  [IIR (késleltetés nélkül)](ui:loud.modeIir) való.
- [Clipping védelem (Hard-clipping)](ui:ctl.loudHclip) – levágja a túl nagy csúcsokat. Csak akkor kell, ha torzítást hallasz.

## Mit hallasz tőle?
Halkan is teltebb basszust és tisztább magasat. Minél lejjebb húzod a csúszkát, annál erősebb a hatás.

## Gyakori hibák
- **Bekapcsoltad, és semmi sem változott.** A [Hangerőszint (Volume)](ui:ctl.loudVolume) valószínűleg még 0 dB-en áll.
- **Dübörög.** A hangerőt a Loudnessen lehalkítottad, az erősítőn viszont felhangosítottad. Állítsd vissza az erősítőt.
- **Más is emeli a mélyet.** Az erősítő saját „Loudness” gombját és a [Bass Enhancer](ui:mod.bass) modult ilyenkor kapcsold ki.

## Korlátok
- A program nem tudja, milyen hangosan szól valójában a szobában. Ezért kell az 1. lépésben jól beállítani a kiindulást.
- A rendszer hangerejét nem figyeli. Ha azon halkítasz, a hatás nem erősödik.
