---
id: autogain
title: "Autogain: egyenletes hangerő"
lang: hu
group: hangzas
order: 12
platforms: [linux, pi, windows, macos]
keywords: [hangerő, kiegyenlítés, LUFS, film, reklám, ReplayGain]
phrases: [ingadozik a hangerő, a reklám sokkal hangosabb, egyforma hangos legyen minden, egyszer halk egyszer hangos]
related: [loudness, limiter, preamp-tulvezerles]
checked: 15b7bf5
---

**Röviden:** a halk részeket lassan felhangosítja, a hangosakat lehalkítja, hogy ne kelljen a hangerőhöz nyúlnod.

## Mire jó?
Az egyik szám alig szól, a következő kiabál. Az Autogain folyamatosan figyeli, milyen hangosnak érződik a hang, és egy
beállított szint felé viszi. Lassan dolgozik, ezért nem hallani benne ugrálást.

## Mikor használd?
- Vegyes lejátszási listához, rádióhoz, videókhoz.
- Háttérzenéhez, amikor nem akarsz a hangerővel foglalkozni.

**Komolyzenéhez és egész albumhoz kapcsold ki.** Ott a halk és a hangos rész különbsége a zene része.

## Lépések
1. Nyisd meg a [Hangzás](ui:view.sound) lapot, válaszd az [Autogain](ui:mod.autogain) modult, és kapcsold be.
2. A [Célhangosság](ui:agc.target) alapértéke −18; ez jó kiindulás lehet. A mértékegység a **LUFS**: azt mutatja, milyen hangosnak
   hallja a fül. A nullához közelebbi szám hangosabb.
3. A [Legnagyobb korrekció](ui:agc.maxGain) azt adja meg, legfeljebb mennyit változtathat a program. Az alapérték 6 dB.
4. Hallgass meg egymás után egy halk és egy hangos számot. Ha még nagy a különbség, emeld a legnagyobb korrekciót.

## Mit hallasz tőle?
A számok hangereje közeledik egymáshoz. A váltás néhány másodpercig tart, nem azonnali.

## Gyakori hibák
- **A csendes résznél felerősödik a zaj.** A program a halk részt is emeli. Vedd kisebbre a legnagyobb korrekciót.
- **Halkabb lett minden.** A mai zenék többsége hangosabb a célnál, ezért a program visszaveszi őket. Tekerd fel a hangerőt.
- **Nem elég gyors egy hirtelen reklámnál.** Nem is arra való: másodpercenként kb. 1 dB-t változtat.

## Korlátok
- A teljes csendet nem erősíti fel.
- Saját zenéidhez jobb lehet a [ReplayGain](ui:ao.replayGain) a [Beállítások](ui:nav.settings) →
  [Lejátszó](ui:dev.tabPlayer) lapon. Az számonként vagy albumonként egyszer állít be hangerőt, és szám közben nem nyúl hozzá. A
  kettőt együtt ne használd.
