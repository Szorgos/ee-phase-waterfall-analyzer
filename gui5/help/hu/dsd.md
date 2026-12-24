---
id: dsd
title: "DSD-fájlok lejátszása"
lang: hu
group: beallitasok
order: 3
platforms: [linux, pi, windows, macos]
keywords: [DSD, DoP, DSF, DFF, SACD, DAC]
phrases: [nem megy a dsd fájl, sacd lemezkép lejátszása, dsd lámpa nem világít]
related: [kizarolagos-mod-asio, felmintavetelezes, zenelejatszas]
checked: 15b7bf5
---

**Röviden:** a DSD-fájlok beállítás nélkül is megszólalnak; ha a DAC-od ismeri a DSD-t, átalakítás nélkül is megkaphatja
őket.

## Mire jó?
A **DSD** a szokásostól (a **PCM**-től) eltérő hangformátum. Ezt használta a Super Audio CD is. A program alapból PCM-re
alakítja, így bármilyen eszközön szól, és az EQ is működik rajta.

## Mikor használd?
A közvetlen, úgynevezett natív lejátszást akkor, ha vannak DSD-fájljaid (.dsf vagy .dff), és a DAC-od leírásában szerepel a
DSD.

## Lépések
1. Kapcsold be a kizárólagos módot a [Beállítások](ui:nav.settings) → [Lejátszó](ui:dev.tabPlayer) lapon. Windowson az ASIO
   is jó.
2. **Vedd lejjebb a hangerőt** az erősítőn.
3. Kapcsold be a [DSD natívan (natív DSD vagy DoP)](ui:ao.dsdDop) lehetőséget (a [További beállítások](ui:set.more) alatt), és olvasd el a figyelmeztetést.
4. Indíts el egy DSD-fájlt. Ha zenét hallasz, rendben van.
5. Ha hangos zajt hallasz, azonnal állítsd le, és kapcsold ki a lehetőséget. A DAC nem ismeri ezt a formát.

## Mit hallasz tőle?
Aligha hallasz különbséget a két út között. A DAC kijelzőjén viszont megjelenhet a DSD felirat.

## Gyakori hibák
- **Nem hat az EQ.** Natív DSD-nél az EQ és az összes modul kimarad. Ha EQ-t szeretnél, kapcsold ki ezt a lehetőséget.
- **Nem hat a hangerő.** Ilyenkor a DAC-on vagy az erősítőn szabályozd.
- **Szürke a kapcsoló.** Csak kizárólagos módban vagy ASIO-val használható.

## Korlátok
- macOS-en a DSD mindig PCM-re alakul, natív lejátszás ott nincs.
- A legnagyobb méretű DSD1024 PCM-re alakulva szól.
- Ha a DAC nem fogadja a fájl mintavételét, a program PCM-re alakít, és kiírja az okot.
