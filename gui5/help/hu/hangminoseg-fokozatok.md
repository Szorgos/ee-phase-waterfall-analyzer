---
id: hangminoseg-fokozatok
title: "Hangminőség-fokozatok"
lang: hu
group: hangzas
order: 17
platforms: [linux, pi, windows, macos]
keywords: [minőség, fokozat, késés, gépigény, videó, élő korlát]
phrases: [legjobb minőség, melyik fokozatot válasszam, jobb hang vagy kisebb késés]
related: [video-kesik, terhelesjelzo, parametrikus-eq]
checked: cad1727
---

**Röviden:** egy gombbal döntöd el, mi fontosabb: a kis késés, vagy a pontosabb számítás.

## Mire jó?
Az EQ, a limiter és néhány más modul többféle pontossággal tud számolni. A fokozat ezeket együtt állítja. A szinteket,
a görbéket és a modulok ki-be kapcsolását nem változtatja (a Legjobb kivételével, lásd lent).

## Mikor használd?
- [Kis gépigény](ui:sq.tierLow): videóhoz, híváshoz, gyenge géphez.
- [Kiegyensúlyozott](ui:sq.tierBalanced): a mindennapokra, hosszabb szűrőkkel.
- [Legjobb](ui:sq.tierBest): zenehallgatáshoz, ha a gép bírja.

## Lépések
1. Az [Eszközök](ui:nav.tools) lapon a [Hangminőség](ui:sq.title) résznél nyomd meg a [Megnyitás](ui:sq.openBtn) gombot.
2. A [Fokozat](ui:sq.tierLabel) sorban válaszd ki a neked valót.
3. Nézd meg a [Késleltetés](ui:sq.latencySection) részt.
4. Ha nem vált be: [Visszaállítás az előző fokozatra](ui:sq.undoBtn).

Ugyanitt az [Élő korlát](ui:sq.cap.title) is állítható. Ez a többi program hangjánál korlátozza a késést.
[Automatikus](ui:sq.cap.mode.auto) módban ismert videólejátszónál rövid, zenénél hosszú. Windowson és macOS-en a
böngészőnél is rövid. Linuxon a böngészőt nem ismeri fel: ott videóhoz a [Mindig rövid](ui:sq.cap.mode.short) mód kell.
Rövid késésnél a lineáris fázisú szűrők helyett rövidebbek dolgoznak, ettől a hangzás kissé változhat.

## Mit hallasz tőle?
A különbség a legtöbb gépen és zenénél kicsi. A nagyobb fokozat késése a videónál észrevehető: a száj és a hang elcsúszhat.

## Gyakori hibák
- **Legjobb fokozat videónál.** Válassz kisebb fokozatot, vagy a Mindig rövid módot.
- **[Egyéni](ui:sq.badgeCustom) felirat.** Azt jelenti, hogy valamelyik modult kézzel is átállítottad. Egy fokozat
  kiválasztása felülírja.

## Korlátok
- A Legjobb a Csatornák modult csak akkor kapcsolja be, ha abban nincs beállított szint, polaritás vagy késleltetés.
  Ilyenkor a kimenetre zajformált dithert tesz (nagyon halk, kiegyenlítő zaj a kerekítési hibák ellen).
- A felmintavételezésnél a fokozat csak a szűrő minőségét állítja, a célfrekvenciát nem.
- Windowson és macOS-en a program nem látja, hogy a böngészőben zene vagy videó szól. Zenéhez ott átírhatod.
