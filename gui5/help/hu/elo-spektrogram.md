---
id: elo-spektrogram
title: "Spektrogram: a zene képe felülnézetből"
lang: hu
group: hangzas
order: 22
platforms: [linux, pi, windows, macos]
keywords: [spektrogram, színkép, hangmagasság, felülnézet, idő, hőtérkép, kép megállítása]
phrases: [zene képe felülről, mit jelentenek a színek, hol a basszus a képen, rejtett nézet bekapcsolása]
related: [vizeses, grafikon-kezelese, latvany-nezet, zaj-zenges]
checked: e0ae9da3
---

**Röviden:** élőben megmutatja az utolsó 15 másodperc zenéjét: mikor, milyen magas és milyen erős hangok szóltak.

## Hogyan kapcsolod be?
A nézet alapból rejtett.
1. Nyisd meg a [Hangzás](ui:view.sound) lapot.
2. A profilválasztó melletti „…” menüben válaszd a [Spektrogram nézet](ui:sgram.menu) sort. A nézet megnyílik, és a füle ott
   marad a többi mellett.
3. Elrejteni ugyanott tudod. A program megjegyzi, mit választottál.

## Mit látsz rajta?
- **Balról jobbra az idő:** a jobb szélen az áll, ami most szól, a bal szélen az, ami 15 másodperce.
- **Lentről fölfelé a hangmagasság:** alul a basszus, felül a cintányérok és a sziszegő hangok.
- **A szín a szint:** a skála a kép fölött áll, a [Halk](ui:sgram.quiet) és a [Hangos](ui:sgram.loud) felirat között. Világos
  témán a hangosabb rész a sötétebb, sötét témán a világosabb.

Egy kitartott hang vízszintes csík, egy dobütés függőleges vonal. Az egymás fölötti, párhuzamos csíkok egy hang
felharmonikusai.

## Lépések
1. Indíts el egy zenét.
2. Mutass a képre: megjelenik az idő, a hangmagasság és a szint. Billentyűzettel a nyilak léptetnek, a Shift nagyobbat lép.
3. A [Kép megállítása](ui:sgram.freeze) gombbal nyugodtan megnézheted a részleteket. A zene közben szól tovább. A
   [Kép folytatása](ui:sgram.resume) után a kihagyott idő helye üres marad.
4. A [Teljes képernyő](ui:analog.fullscreen.enter) gombbal vagy dupla kattintással nagyíthatod ki.

## Mit hallasz tőle?
Semmit. Ez csak kép, a hangot nem változtatja meg.

## Gyakori hibák
- **Üres a kép.** Nem szól zene, vagy nincs kapcsolat a motorral; a kép közepén a felirat megmondja, melyik.
- **Ritkán, lépésenként mozdul.** A rendszeredben be van kapcsolva a csökkentett mozgás.

## Korlátok
- A programból kimenő hangot mutatja, a bal és a jobb oldalt együtt. A szobád hangját nem.
- A szint dBFS-ben áll: 0 dB a digitális jel felső határa. Pontos méréshez nem való, tájékozódásra jó.
- A nagyon mély hangoknál a kép elnagyoltabb.
