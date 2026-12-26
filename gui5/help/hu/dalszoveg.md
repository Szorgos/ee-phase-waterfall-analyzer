---
id: dalszoveg
title: "Dalszöveg a zenéhez"
lang: hu
group: zene
order: 6
platforms: [linux, pi, windows, macos]
keywords: [dalszöveg, szöveg, LRC, felirat, teljes képernyő]
phrases: [hogyan látom a dal szövegét, zeneszöveg megjelenítése, lrc fájl, szöveg a zene mellé, énekelni a zenével, nem látszik a dalszöveg]
related: [most-szol-jelut, zenelejatszas]
checked: f57a8158
---

**Röviden:** ha a zenéd mellett vagy a hangfájlban ott van a szöveg, a program megmutatja, és ha időzített, a zenével együtt
görgeti.

## Mire jó?
A [Most szól](ui:nav.cover) lapon a borító mellett olvashatod a szóló szám szövegét. Az éppen szóló sor kiemelve látszik.

## Mikor használd?
Ha a saját zenéidhez megvannak a szövegek, vagy a fájljaid címkéje tartalmazza őket. Sok zeneletöltő és címkeszerkesztő program
beleírja a szöveget a fájlba.

## Lépések
1. Indíts el egy számot a [Zenetár](ui:view.library) lapról, és nyisd meg a [Most szól](ui:nav.cover) lapot.
2. Ha a számhoz van szöveg, a cím alatt megjelenik a [Dalszöveg](ui:lyrics.title) gomb. Nyomd meg.
3. Kattints egy sorra, ha onnan szeretnéd hallgatni a zenét.
4. Görgess, ha előre vagy vissza akarsz olvasni. A [Vissza a szóló sorhoz](ui:lyrics.back) gomb újra a zenéhez igazítja a szöveget.
5. A [Teljes képernyő](ui:analog.fullscreen.enter) gombbal a szöveg az egész képernyőt kitölti. Az Esc billentyű visszahoz.

## Szöveg a zene mellé
Tedd a szövegfájlt ugyanabba a mappába, ahol a hangfájl van, és add neki ugyanazt a nevet, .lrc végződéssel. Például a „Hajnali
vonat.flac” mellé a „Hajnali vonat.lrc” kerül. Az új fájlt a program a szám következő indításakor veszi észre.

Az LRC egyszerű szövegfájl. Minden sor elején szögletes zárójelben áll, mikor kezdődik a sor (perc, másodperc,
századmásodperc, például **00:12.50**), utána a sor szövege.

Időzítés nélküli szöveget .txt fájlból is megmutat a program, ha a neve megegyezik a hangfájléval. Ilyenkor nincs kiemelt sor.

## Gyakori hibák
- **Nem látszik a gomb.** Ehhez a számhoz a program nem talált szöveget. Nézd meg, betűre egyezik-e a szövegfájl neve a hangfájléval,
  ékezetes betűknél a kis- és nagybetű is.
- **Hibásak az ékezetek.** Mentsd el a szövegfájlt UTF-8 kódolással.
- **A szöveg siet vagy késik.** Írj a fájl elejére egy új sort, és tedd bele szögletes zárójelben ezt: **offset:500**. Ennyi
  ezredmásodperccel korábban jelenik meg a szöveg, negatív számmal később.

## Korlátok
- A program az internetről nem tölt le dalszöveget.
- Más programból szóló zenéhez és internetrádióhoz nincs szöveg, mert a gép nem tudja, melyik fájl szól.
- A SACD ISO egyes számaihoz nincs szöveg. WAV- és AIFF-fájlnál csak a mellé tett szövegfájl jó, a fájl címkéje nem.
- Bluetooth-eszközön a hang késhet, ezért a szöveg kicsit előbbre járhat.
