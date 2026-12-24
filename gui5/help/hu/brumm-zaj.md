---
id: brumm-zaj
title: "Brumm és zaj"
lang: hu
group: meres
order: 8
platforms: [linux, pi, windows, macos]
keywords: [brumm, zaj, mérés, mikrofon, hálózat, jel-zaj]
phrases: [búg a mikrofon, zúg a mikrofon, morgás mérés közben, zajos a szoba méréskor]
related: [elso-szobameres, mikrofon-kalibracio, ellenorzo-meres, zaj-zenges]
checked: 8362dfa
---

**Röviden:** mérés közben a háttérzaj rontja az eredményt. A program a hálózati brummot fel tudja ismerni.

## Mire jó?
A **brumm** a konnektorból érkező mély búgás (50 vagy 60 Hz és a többszörösei). Ha a felvételben benne van, a mért
görbét módosíthatja. A program jelzi, és ha a brumm a mérés alatt állandó, ki is tudja vonni.

## Mikor használd?
Ha a mérés után brummra figyelmeztet, vagy zajos a görbe.

## Lépések
1. Mérés előtt zárd be az ablakot, kapcsold ki a ventilátort és a zajos gépeket.
2. Mérés után nézd meg, ír-e a program hálózati brummról.
3. Ha felajánlja, jelöld be a [Brumm kivonása a következő méréseknél](ui:hum.toggle) lehetőséget, és mérj újra.
4. Honnan jön a brumm? Fogd meg a mikrofon dugójának fém részét. Ha a brumm csökken, nem a szobából jön.
5. Ha a zaj erős, emeld egy kicsit a hangerőt, vagy válassz hosszabb [Mérőjel hossza](ui:room.sweepLen) értéket (3, 6
   vagy 12 mp).

## Mit hallasz tőle?
A brumm kivonása a mért görbét javítja, a zenéd hangját nem változtatja meg.

## Gyakori hibák
- **Nem vonható ki.** Ha a zúgás szintje közben változik, lehet, hogy nem hálózati brumm, hanem például ventilátor.
- **Halk mérőjel zajos szobában.** A program azt írja ki, hogy túl nagy a háttérzaj, vagy túl halk a jel. Először mérj
  nagyobb hangerővel. Ha ez nem elég, csendesítsd a szobát.

## Korlátok
- Csak a hálózati brummot és első két felharmonikusát vonja ki, más zajt nem.
- A hosszabb mérőjel főleg egyenletes zajnál segít; csendes szobában alig van különbség.
- Kis hatású brummnál a program nem ajánl semmit.
