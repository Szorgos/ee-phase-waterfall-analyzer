---
id: limiter
title: "Limiter: védelem a túl nagy csúcsok ellen"
lang: hu
group: hangzas
order: 13
platforms: [linux, pi, windows, macos]
keywords: [limiter, csúcs, torzítás, True Peak, védelem]
phrases: [túl nagy csúcsok, hangos résznél torz, védeni a hangszórót, piros a kijelző]
related: [preamp-tulvezerles, torz-vagy-recseg, bass-enhancer]
checked: 15b7bf5
---

**Röviden:** ha a hang egy pillanatra túl nagy lenne, a Limiter gyorsan lehalkítja, hogy ne torzítson.

## Mire jó?
A digitális hangnak van egy felső határa. Ami fölötte lenne, az recsegve levágódik. A Limiter kicsit előre figyel, és a
csúcs előtt finoman visszaveszi a hangerőt, majd elengedi. Olyan, mint egy **biztonsági háló**.

## Mikor használd?
- Ha az EQ-val, a [Bass Enhancer](ui:mod.bass) vagy más modullal kiemelsz valamit.
- Ha a hangos részek torzak.

Sokszor nem is te kapcsolod be: ha a program kiemelés miatt lejjebb veszi a Preampot, a Limitert is elindítja.

## Lépések
1. Nyisd meg a [Hangzás](ui:view.sound) lapot, válaszd a [Limiter](ui:mod.limiter) modult, és kapcsold be.
2. A többit hagyd alapértéken. A [Küszöb (Threshold)](ui:ctl.limThreshold) −1 dB: ez alatt tartja a csúcsokat.
3. Indíts el egy hangos zenét, és nézd a csillapításmérőt. Ha ritkán és keveset mozdul, minden rendben.
4. Ha folyamatosan dolgozik, ne a Limitert állítsd, hanem vegyél vissza a kiemelésből vagy a Preampból.

## A többi beállítás
- [Túlmintavételezés](ui:ctl.limOvs) – az alap **True Peak** azokat a csúcsokat is figyeli, amelyek csak a DAC-ban, két
  adat között alakulnának ki. A **DAC** az az alkatrész, amely hallható jelet készít.
- [Előretekintés (Lookahead)](ui:ctl.limLookahead) – mennyivel előre figyeljen. Ennyit késik is a hang; alapból 5 ms, ami nem
  észrevehető.
- [Felfutás (Attack)](ui:ctl.limAttack) és [Lecsengés (Release)](ui:ctl.limRelease) – milyen gyorsan fogjon és engedjen el.
- [ALR (automatikus szintszabályozás)](ui:ctl.limAlr) – a hosszan hangos részeket is visszafogja. Alapból ki van kapcsolva.
- **Gain Boost** – felhangosítja a zenét a küszöbig. Hangosabb, de laposabb lesz tőle a zene; hagyd kikapcsolva.

## Mit hallasz tőle?
Jó beállításnál semmit. Ha sokat dolgozik, a zene laposabb lesz, vagy a dobütéseknél „lélegzik” a hangereje.

## Gyakori hibák
- **A Limiterrel akarsz hangosítani.** Az elveszi a zene élénkségét. Hangosítani az erősítőn érdemes.
- **A torzítás megmaradt.** Lehet, hogy maga a felvétel vagy a hangfal torzít. Halkítsd le az erősítőt, és hallgasd meg újra.

## Korlátok
- Nem hallásvédelem: a hangfalból így is jöhet veszélyesen hangos zene.
- 176,4 kHz-es és nagyobb mintavételnél a két adat közötti csúcsokat nem figyeli külön.
