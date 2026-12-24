---
id: listak-okos-listak
title: "Lejátszási listák és okos listák"
lang: hu
group: zene
order: 2
platforms: [linux, pi, windows, macos]
keywords: [lista, okos lista, szabály, kedvencek, véletlen]
phrases: [kedvenceim összegyűjtése, saját válogatás, automatikus lista, régen hallgatott számok]
related: [zenetar, zenelejatszas]
checked: 15b7bf5
---

**Röviden:** a sima listába te válogatsz, az okos listát a program állítja össze a szabályaid szerint.

## Mire jó?
A sima lista olyan, mint egy válogatáskazetta. Az **okos lista** viszont szabály: például „jazz, amit fél éve nem
hallgattam”. Ha új zene kerül a zenetárba, és illik rá, magától bekerül.

## Mikor használd?
Sima listát alkalmakhoz, például vacsorához. Okos listát nagy gyűjteményhez, amikor a program válogasson helyetted.

## Sima lista
1. Nyisd meg a [Zenetár](ui:view.library) lapot, azon a [Listák](ui:lib.lists) fület.
2. Alul nyomd meg az [Új lista](ui:lib.newList) gombot, és adj neki nevet.
3. Egy albumnál válaszd a [Listához adás...](ui:lib.addToList) pontot, és válaszd ki a listát.
4. Kattints a listára: jobbra megnyílik. Ha az egérrel egy számra mutatsz (vagy billentyűzettel rálépsz), megjelenik a
   [Feljebb](ui:lib.moveUp), a [Lejjebb](ui:lib.moveDown) és a [Törlés a listából](ui:lib.removeFromList) gomb.

## Okos lista
1. Alul nyomd meg az [Új okos lista](ui:lib.newSmart) gombot, és adj neki nevet.
2. A [+ Feltétel](ui:lib.addCondition) gombbal adj hozzá szabályt. Választhatsz például előadót, műfajt, évet vagy
   lejátszásszámot.
3. Döntsd el, hogy a feltételek közül [mind teljesüljön](ui:lib.matchAll), vagy [bármelyik teljesüljön](ui:lib.matchAny).
4. Állítsd be a rendezést és azt, hogy legfeljebb hány szám legyen benne. A 0 azt jelenti: mind.
5. Nyomd meg a [Mentés](ui:lib.save) gombot.

## Néhány ötlet
- **Új zenéim:** [Felkerült](ui:lib.f_added) – [az utóbbi … napban](ui:lib.o_inLast), 30 nap.
- **Elfelejtett számok:** [Utoljára játszott](ui:lib.f_lastPlayed) – [nem az utóbbi … napban](ui:lib.o_notInLast), 180 nap.
- **Meglepetés:** egy műfaj, rendezés: [Véletlen](ui:lib.s_random).

## Gyakori hibák
- **Nem tudsz számot adni egy okos listához.** Azt csak a szabályok töltik. Módosítani a [Szabályok](ui:lib.editRules)
  gombbal lehet.
- **Üres az okos lista.** Túl szigorúak a feltételek, vagy a fájlokból hiányzik az adat, például a műfaj.
- **Kevés szám van benne.** Új listánál a felső határ 50. Írj be nagyobbat, vagy 0-t.

## Korlátok
- A szabályok a fájlokba írt adatokat nézik. Ha azok hibásak, a lista is az lesz.
- Lista csak a zenetárban lévő számokból készül, rádióból nem.
