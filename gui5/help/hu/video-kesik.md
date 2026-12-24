---
id: video-kesik
title: "Késik a hang a videóhoz képest"
lang: hu
group: kezdo
order: 7
platforms: [linux, pi, windows, macos]
keywords: [késés, videó, szinkron, ajakmozgás, böngésző]
phrases: [nincs szinkronban a film, később jön a hang mint a kép, csúszik a hang, nem egyezik a száj mozgása, játék közben késik]
related: [torz-vagy-recseg, mashogy-szol]
checked: 15b7bf5
---

**Röviden:** a pontosabb hangszámításhoz idő kell. Videónézéshez válts kis késésre.

## Miért történik?
Néhány beállítás előre „belenéz” a hangba, hogy pontosabban dolgozzon. Ehhez várnia kell egy keveset. Zenénél ez nem
zavar, mert nincs mihez képest késnie. Videónál viszont a hang lemaradhat a szájmozgástól.

## Mikor olvasd el?
Ha filmnél, játéknál vagy hívásnál a hang később jön, mint a kép.

## Lépések
1. Nyisd meg az [Eszközök](ui:nav.tools) lapot, és a [Hangminőség](ui:sq.title) résznél nyomd meg a
   [Megnyitás](ui:sq.openBtn) gombot.
2. **Linuxon, Raspberry Pi-n és macOS-en:** az [Élő korlát](ui:sq.cap.title) sorban válaszd a
   [Mindig rövid](ui:sq.cap.mode.short) gombot.
3. **Windowson** ez a sor nincs meg. Itt válaszd a [Kis gépigény](ui:sq.tierLow) fokozatot.
4. Nézd meg lejjebb a [Késleltetés](ui:sq.latencySection) résznél az [Élő út](ui:sq.liveMs) értékét. Ez mutatja, mennyit
   késik más programok hangja. Az **ms** ezredmásodperc.
5. Indítsd újra a videót, és nézz egy beszélő arcot.

Zenehallgatáshoz ugyanitt bármikor visszaválthatsz.

## Mit hallasz tőle?
A hang visszakerül a képhez. A hangzás alig vagy egyáltalán nem változik, mert csak a számítás módja lesz egyszerűbb.

## Gyakori hibák
- **Az Automatikus módra hagyatkozol böngészőben.** Az [Automatikus](ui:sq.cap.mode.auto) mód az ismert videólejátszókat
  ismeri fel, a böngészőt nem. Ha ott nézel videót, a „Mindig rövid” kell.
- **Bluetooth-fejhallgatót használsz.** A Bluetooth magában is késik. Próbáld ki vezetékkel; ha így jó, nem a program az ok.
- **Nagy a puffer.** A **puffer** az a kis hangtartalék, amelyet a gép előre elkészít. Linuxon és macOS-en a
  [Beállítások](ui:nav.settings) → [Hangkimenet](ui:dev.tabOutput) lapon a [Pufferméret](ui:ao.buffer) legyen
  [Automatikus](ui:ao.auto).

## Korlátok
- Teljesen késés nélkül egyetlen hangfeldolgozó sem dolgozik, de néhány ezredmásodperc nem észrevehető.
- A hangforrás szerinti automatikus váltás csak Linuxon és Raspberry Pi-n működik.
