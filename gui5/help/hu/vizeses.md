---
id: vizeses
title: "3D vízesés: a zene képe"
lang: hu
group: hangzas
order: 19
platforms: [linux, pi, windows, macos]
keywords: [vízesés, spektrum, 3D, látvány, videokártya]
phrases: [háromdimenziós látvány, mozgó kép a zenéhez, színes hegyek]
related: [grafikon-kezelese, analog-nezet, torz-vagy-recseg, meres-vizeses]
checked: 15b7bf5
---

**Röviden:** élőben mutatja, milyen mély és magas hangok szólnak, és mi történt az elmúlt másodpercekben.

## Mit látsz rajta?
Balról jobbra a mélytől a magasig haladnak a hangok. Minél magasabb egy csúcs, annál hangosabb ott a zene. A kép sorai
egymás után mutatják a zene pillanatait. A kép fölötti Folyás gombbal választod ki, hogy a legújabb elöl vagy hátul
jelenjen meg.

## Mikor használd?
- Ha látni szeretnéd, mi szól: hol a basszus, hol az ének, meddig érnek a magasak.
- Ha csak szép, mozgó képet szeretnél a zenéhez.

A hangot nem változtatja meg.

## Lépések
1. Nyisd meg a [Hangzás](ui:view.sound) lapot, és felül válaszd a [3D vízesés](ui:ui5.stageWaterfall) nézetet.
2. Indíts el egy zenét.
3. Válassz minőségi fokozatot. Az [1 · 2D](ui:wf.lv1) egyszerű, sík kép, a [4 · 3D legszebb](ui:wf.lv4) a legrészletesebb.
4. A megjelenést a [Beállítások](ui:nav.settings) gombbal állítod a kép fölött:
   - [Idő:](ui:strip.time) – milyen messzire lásson vissza;
   - [Fakítás:](ui:strip.fade) – mennyire halványuljon a kép;
   - nézőpont – elölről ferdén, oldalról vagy felülről.

Kikapcsolni a [Vizualizáció: BE](ui:wf.on) gombbal tudod.

## Mire figyelj a képen?
- **A bal szélen magas, lassan apadó csúcsok:** erős vagy hosszan zúgó basszus.
- **Egy pontnál hirtelen vége a képnek:** a felvétel ott le van vágva. Tömörített zenénél és rádiónál ez gyakori.
- **Állandó, vékony csík csendben is:** zümmögés, sokszor 50 Hz-en, a hálózati áramból.

## Mit hallasz tőle?
Semmit. Ez csak kép.

## Gyakori hibák
- **Áll a kép.** Nem szól zene, vagy a motor nem fut. Nézd meg a jobb felső sarokban az állapotot.
- **Szaggat, vagy melegszik a gép.** Válaszd a [2 · 3D takarékos](ui:wf.lv2) vagy az [1 · 2D](ui:wf.lv1) fokozatot.
- **Csak a 2D választható.** A géped vagy a videokártya illesztőprogramja nem tudja a 3D-t. A hangra ez nincs hatással.

## Korlátok
- A szobád hangját nem mutatja, csak azt, ami a programból kimegy. Ahhoz szobamérés kell.
- Pontos méréshez nem való, tájékozódásra jó.
