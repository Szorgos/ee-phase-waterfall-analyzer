---
id: bal-jobb-bekotes
title: "Bal–jobb bekötés: fordított kábel?"
lang: hu
group: meres
order: 7
platforms: [linux, pi, windows, macos]
keywords: [bekötés, polaritás, kábel, gyenge basszus, fordított]
phrases: [felcserélt kábel, fordítva kötöttem be a hangfalat, piros fekete vezeték]
related: [elso-szobameres, ellenorzo-meres, basszus-osszhang]
checked: 15b7bf5
---

**Röviden:** a mérésből a program jelzi, ha az egyik hangfal valószínűleg fordítva van bekötve.

## Mire jó?
Ha az egyik hangfalnál felcserélődik a piros és a fekete vezeték, a két hangfal egymás ellen dolgozik. Ilyenkor gyenge a
basszus, és az ének nem középről szól.

## Mikor használd?
Külön nem kell elindítani: kétcsatornás mérés után a [Bal–jobb bekötés](ui:lrpol.title) rész magától megjelenik.

## Mit jelent az eredmény?
- [Nincs jele fordított bekötésnek](ui:lrpol.none.title) – nincs teendő.
- [A mélyhangok részben kioltják egymást](ui:lrpol.bass_only.title) – inkább a szoba vagy az elhelyezés okozza. A kábelre
  azért nézz rá.
- [Eltérő jel, de a mélyhangok rendben összeadódnak](ui:lrpol.broadband_only.title) – okozhatja visszaverődés vagy két
  különböző hangfal is.
- [Az egyik hangfal valószínűleg fordítva van bekötve](ui:lrpol.both.title) – kezdd a kábelekkel.

## Lépések
1. Kapcsold ki az erősítőt.
2. Nézd meg mindkét hangfalnál, hogy a piros csatlakozóból a pirosba megy-e a vezeték. Az erősítőnél is.
3. Ha hibát találtál, kösd át, és mérj újra.
4. Ha most nem tudod átkötni, nyomd meg a [Jobb csatorna megfordítása](ui:lrpol.invertBtn) gombot. Ez szoftverből fordítja
   meg az egyik oldalt.
5. Az [Ellenőrző mérés…](ui:verify.openBtn) gombbal ellenőrizd, hogy segített-e.

## Mit hallasz tőle?
Ha tényleg fordított volt a kábel, testesebb lesz a basszus, és az ének középre kerül.

## Gyakori hibák
- **Átkötötted a kábelt, de a szoftveres megfordítás is bekapcsolva maradt.** Így megint fordított. Nyomd meg a
  [Megfordítás visszavonása](ui:lrpol.undoBtn) gombot.
- **A szobakorrekció után eltűnt a megfordítás.** A korrekció alkalmazása alaphelyzetbe teszi. Kapcsold be újra.

## Korlátok
- Ez valószínűség, nem bizonyíték. A szoba is adhat hasonló képet.
- Fájlból betöltött mérésnél innen nem fordítható meg a csatorna.
