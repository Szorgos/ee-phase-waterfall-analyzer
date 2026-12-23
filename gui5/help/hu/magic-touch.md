---
id: magic-touch
title: "Magic Touch: automatikus hangszépítő"
lang: hu
group: hangzas
order: 7
platforms: [linux, pi, windows, macos]
keywords: [magic touch, automatikus, régi felvétel, beszéd, zaj, zümmögés]
phrases: [egy gombos javítás, tegye szebbé a hangot, régi felvétel javítása, sistereg a régi felvétel, nem értek hozzá csak szóljon jól]
related: [eredeti-feldolgozott, parametrikus-eq, autogain]
checked: 15b7bf5
---

**Röviden:** figyeli a zenét, és magától, óvatosan javítja, ami hiányzik belőle vagy zavaró benne.

## Mire jó?
Nem minden felvétel sikerült jól. Az egyik dobozos, a másik tompa, egy régi felvétel sziszeg vagy zümmög. A Magic Touch ezt
folyamatosan elemzi, és számonként mást igazít. Nem hangosít: a kimenet ugyanolyan hangos, mint a bemenet.

## Mikor használd?
- Vegyes minőségű zenékhez, például régi felvételekhez és rádióhoz.
- Beszédhez, podcasthoz, ha nehezen érthető.

Ha jó felvételeket hallgatsz, és pontosan azt akarod hallani, ami rajtuk van, hagyd kikapcsolva.

## Lépések
1. Nyisd meg a [Hangzás](ui:view.sound) lapot, válaszd a [Magic Touch](ui:mod.magic) modult, és kapcsold be.
2. Indíts el egy zenét, és várj néhány másodpercet. Az elemzéshez ennyi kell.
3. A [Magic Touch (intenzitás)](ui:ctl.magicAmount) csúszkával állítsd be, mennyire avatkozzon be. Az alapérték 50%.
4. Válassz [Karakter](ui:ctl.magicCharacter) értéket: [Természetes](ui:mt.charNatural), [Meleg](ui:mt.charWarm),
   [Fényes](ui:mt.charBright) vagy [Tágas](ui:mt.charSpacious).
5. Váltogass a [Feldolgozott](ui:ab.processed) és az [Eredeti](ui:ab.original) között.

A [Tartalom](ui:ctl.magicContent) maradhat [Automatikus](ui:mt.contentAuto). Ha a program rosszul ismeri fel, válaszd ki
kézzel, hogy zene, beszéd vagy régi felvétel szól.

## Mit hallasz tőle?
Finom változást, számonként mást. Jó felvételen lehet, hogy semmit. Rossz felvételen tisztább közepet, élénkebb magasat,
kevesebb zajt.

Ha kíváncsi vagy, mit csinál éppen, nyisd ki a [Részletek / diagnosztika](ui:mt.diagTitle) részt.

## Gyakori hibák
- **Bekapcsoltad, és nem hallasz semmit.** Valószínűleg jó a felvétel. Próbáld ki egy régi vagy gyenge minőségű számmal.
- **Túl sok.** 100% fölött már a [Bátor](ui:mt.bold) tartományban vagy, ott a jó felvétel is hallhatóan változik. Menj vissza
  az alapérték, 50% felé.
- **Két dolog javít egyszerre.** Ha az EQ-n is erősen emeled a magasat, a kettő együtt éles lehet.

## Korlátok
- Ami a felvételből hiányzik, azt nem tudja valóban visszahozni, csak a hangzást teszi kellemesebbé.
- Zajszűrésnél egy kevés késés keletkezhet. Az értéke a részleteknél látszik.
