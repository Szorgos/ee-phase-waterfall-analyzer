---
id: hangeszkoz-puffer
title: "Hangeszköz, puffer és mintavétel"
lang: hu
group: beallitasok
order: 1
platforms: [linux, pi, windows, macos]
keywords: [kimenet, DAC, puffer, mintavétel, akadozás, pattanás]
phrases: [másik hangkártya kiválasztása, hol választok hangszórót, nem látom a hangkártyát, hangkimenet beállítása]
related: [nem-szol-semmi, torz-vagy-recseg, kizarolagos-mod-asio, terhelesjelzo]
checked: 15b7bf5
---

**Röviden:** itt választod ki, hol szóljon a hang, és itt állíthatsz azon, ha akadozik vagy késik.

## Mire jó?
A **puffer** egy kis tartalék hang, amelyet a gép előre kiszámol. Nagy pufferrel nem akad meg a zene, viszont később reagál.
A **mintavétel** azt mondja meg, másodpercenként hányszor írja le a hangot a fájl.

## Mikor használd?
Az eszközt akkor, ha nem ott szól a hang, ahol szeretnéd. A többihez csak akkor nyúlj, ha gond van: az automatikus beállítás
a legtöbb gépen jó.

## Lépések
1. Nyisd meg a [Beállítások](ui:nav.settings) → [Eszköz](ui:dev.tabDevice) lapot.
2. A [Kimeneti eszköz (DAC)](ui:sink.label) listából válaszd ki az eszközt. A
   [Rendszer alapértelmezett](ui:sink.systemDefault) mindig azt követi, amit a gépeden beállítottál.
3. A többihez nyisd meg a [Hangkimenet](ui:dev.tabOutput) lapot.
4. Ha akadozik a hang, emeld a [Pufferméret](ui:ao.buffer) értékét egy lépéssel. Ha videónál késik, csökkentsd.
5. Linuxon a [Mintavétel](ui:ao.rate) sorban választhatod [A forrást követi](ui:ao.rateFollow) módot. Ekkor minden fájl a
   sajátján szól, ha a DAC tudja.

Linuxon van még egy hasznos kapcsoló: [Hangkártya ébren tartása](ui:ao.keepAwake). Akkor jó, ha a hangkártyád pattan egyet,
vagy lenyeli a számok elejét.

## Mit hallasz tőle?
Jó beállításnál semmit, csak folyamatos zenét. Eszköz vagy mintavétel váltásakor rövid szünet lehet.

## Gyakori hibák
- **Túl kicsi puffer.** Recseg és akadozik a hang. Állítsd vissza [Automatikus](ui:ao.auto) értékre.
- **A legnagyobb mintavételt rögzíted.** Ettől nem lesz jobb a hang, csak a gép dolgozik többet.
- **Nem látod az eszközt.** Kapcsold be, dugd újra, és nézd meg, a rendszer hangbeállításaiban ott van-e.

## Korlátok
- A puffer Linuxon, Raspberry Pi-n és macOS-en állítható. Windowson a rendszer kezeli.
- A mintavétel választása és az ébren tartás csak Linuxon és Raspberry Pi-n érhető el.
- Bluetooth-eszköznél a késés nagyobb részét maga a kapcsolat adja, ezen a puffer alig segít.
