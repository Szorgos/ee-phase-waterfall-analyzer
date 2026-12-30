---
id: kizarolagos-mod-asio
title: "Kizárólagos mód és ASIO"
lang: hu
group: beallitasok
order: 2
platforms: [linux, pi, windows, macos]
keywords: [kizárólagos, WASAPI, ALSA, hog mode, ASIO, DAC]
phrases: [elnémult a böngésző, más program nem ad hangot, egyedül használja a hangkártyát, kikerülni a rendszer keverőjét]
related: [hangeszkoz-puffer, dsd, most-szol-jelut, nem-szol-semmi]
checked: 15b7bf5
---

**Röviden:** a beépített lejátszó közvetlenül, egyedül használja a hangkártyát, így a rendszer nem nyúl a hanghoz.

## Mire jó?
Alapesetben a gép összekeveri a programok hangját, és közben átalakíthatja a zenét. Kizárólagos módban ez kimarad: a fájl a
saját mintavételén szól.

## Mikor használd?
Külső DAC-kal és a saját zenéiddel, ha közben más program hangjára nincs szükséged. Mindennapi használathoz nem kell.

## Lépések
1. Válaszd ki a DAC-ot a [Beállítások](ui:nav.settings) → [Eszköz](ui:dev.tabDevice) lapon.
2. Nyisd meg a [Lejátszó](ui:dev.tabPlayer) lapot.
3. Kapcsold be a kizárólagos módot. A neve rendszerenként más, de a „Kizárólagos mód” szavakkal kezdődik.
4. Indíts el egy számot, és nézd meg a jelutat: kiírja, sikerült-e.

## ASIO (csak Windowson)
Az **ASIO** a DAC gyártójának saját útja a hangkártyához.
1. Telepítsd a meghajtót a gyártó oldaláról.
2. A [Lejátszó](ui:dev.tabPlayer) lapon kapcsold be az [ASIO-kimenet (a DAC gyártójának meghajtóján át)](ui:ao.asio)
   lehetőséget.
3. Ha több van, az [ASIO-meghajtó](ui:ao.asioDriver) listából válaszd ki a tiédet.

## Mit hallasz tőle?
Legtöbbször semmi különbséget. A haszna az, hogy biztosan nem alakítja át senki a hangot útközben.

## Gyakori hibák
- **Elnémult a böngésző.** Ez vele jár: amíg a lejátszó fogja a hangkártyát, más program nem szól rajta.
- **Nem indul el.** Egy másik program használja az eszközt, vagy az nem ismeri a fájl mintavételét. Ilyenkor a zene a
  szokásos módon szól tovább. Windowson, ha így hangosabb lehetne, inkább szünetel; ASIO-nál mindig szünetel. A program
  kiírja az okot, a Lejátszás gomb pedig újrapróbálja.
- **Nem hat a hangerő csúszkája.** Windowson a [Hangerő kizárólagos módban](ui:ao.exclVol) sorban válts
  [Digitális (alapértelmezett)](ui:ao.exclVolDigital) értékre.

## Korlátok
- Csak a beépített lejátszóra vonatkozik, a böngészőre és más programokra nem.
- Bluetooth-eszköznél nem érdemes használni, mert az mindenképp tömörít.
- Linuxon és macOS-en a váltás a következő számtól érvényes.
