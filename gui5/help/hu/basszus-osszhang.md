---
id: basszus-osszhang
title: "Basszus-összhang: a két hangfal együtt"
lang: hu
group: meres
order: 5
platforms: [linux, pi, windows, macos]
keywords: [basszus, két hangfal, sztereó, szobakorrekció]
phrases: [két hangfal kioltja egymást, együtt gyenge a mélyhang, bal és jobb basszus összehangolása]
related: [elso-szobameres, ellenorzo-meres, bal-jobb-bekotes]
checked: 8362dfa
---

**Röviden:** a két hangfal mélyhangjait együtt állítja be, mert a szobában is együtt szólnak.

## Mire jó?
Hiába jó külön a bal és külön a jobb hangfal, a mély hangjaik a szobában erősíthetik vagy gyengíthetik egymást. Ez a funkció
a kettő közös eredményét nézi, és arra számol szűrőket.

## Mikor használd?
Két hangfalnál, ha a szokásos szobakorrekció után is egyenetlen a basszus. Fejhallgatónál és egyetlen hangszórónál nincs
szerepe.

## Lépések
1. Végezz új mérést [Mindkét csatorna (sztereó)](ui:rw.chBoth) beállítással. A hallgatási helyen és körülötte legalább 2 pont
   kell.
2. A mérés nézetében nyisd ki a [Basszus-összhang](ui:bj.title) részt.
3. A sávot és a többi értéket elsőre hagyd az alapértéken.
4. Nyomd meg a [Számolás](ui:bj.run) gombot. Ez néhány másodpercig tarthat.
5. Nézd meg a táblázatban az eltérést előtte és utána. Olvasd el a kihagyott pontokon végzett ellenőrzést is.
6. Ha jónak tűnik, nyomd meg az [Alkalmaz](ui:bj.apply) gombot. A [Vissza](ui:bj.undo) gomb visszahozza a korábbi EQ-t.
7. Az [Ellenőrző mérés (együtt)](ui:bj.sum.run) gombbal azt is megmérheted, hogyan szól a két hangfal egyszerre.

## Mit hallasz tőle?
Egyenletesebb basszust: kevésbé ugrik ki egy-egy hang. A közép és a magas nem változik, hacsak az EQ módja nem vált. Ha a javaslat FFT
módban készült, az EQ átvált rá, és a [Mély sávok:](ui:eq.lowBands) beállítás [Végig lineáris](ui:eq.lowBandsLinear) lesz. A
[Vissza](ui:bj.undo) gomb mindkettőt visszaállítja.

## Gyakori hibák
- **Egymástól távoli pontokat mértél.** A számítás egy hallgatóhelyre való. Maradj a szék közelében.
- **A program szerint a javaslat nem tartja magát.** Mérj több pontot, vagy szűkítsd a sávot.
- **Késik a hang videónál.** A lineáris fázisú szűrő késleltet. Válaszd a [Minimálfázisú](ui:bj.mode.min) módot.

## Korlátok
- Ha a sorozatban telefonos mérési pont van, nem készül javaslat. Töröld a telefonos pontokat, vagy mérj új sorozatot.
- Csak a mély tartományban dolgozik, legfeljebb 250 Hz-ig.
- Az alkalmazás lecseréli a mostani mély EQ-sávjaidat. Előbb mentsd el a profilodat.
- Több székre nem ad egyszerre jó eredményt.
