---
id: grafikon-kezelese
title: "Az EQ-grafikon kezelése"
lang: hu
group: hangzas
order: 3
platforms: [linux, pi, windows, macos]
keywords: [grafikon, görbe, nagyítás, billentyű, egér, összevetés, célsáv]
phrases: [nagyítani a grafikont, eltűnt a görbe, pontok húzása egérrel, visszaállítani a nézetet]
related: [parametrikus-eq, eq-szuromodok, preamp-tulvezerles]
checked: 15b7bf5
---

**Röviden:** így nagyíthatsz, mozgathatsz és hasonlíthatsz össze görbéket az EQ grafikonján.

## Mit látsz rajta?
Balról jobbra a mélytől a magasig haladnak a hangok. Felfelé hangosabb, lefelé halkabb. A vonal az EQ görbéje, a pontok a
sávok. A háttérben mozgó kép az éppen szóló zene.

## Mikor használd?
Ha egy sávot pontosan akarsz beállítani, vagy két profilt szeretnél egymás mellett látni.

## Lépések
1. Nyisd meg a [Hangzás](ui:view.sound) lapot, válaszd az [Equalizer](ui:mod.eq) modult, és felül a
   [Görbe + élő spektrum](ui:ui5.stageCurve) nézetet.
2. Kattints egy pontra. Innentől a billentyűk erre a sávra hatnak.
3. Ha elvesztél a nagyításban, a grafikon fölötti [Nézet](ui:eq.viewMenu) menüben nyomd meg az [Igazít](ui:zoom.fit)
   gombot: az egész görbe láthatóvá válik.

## Egér és billentyűk
- **Dupla kattintás** üres helyre: új sáv.
- **Pont húzása:** hangmagasság és hangerő.
- **Görgő** a kijelölt sávnál: szélesség (Q).
- **Ctrl + görgő:** nagyítás oldalirányban. **Shift + görgő:** mozgatás oldalra.
- **Ctrl + Shift + görgő:** függőleges nagyítás. **Alt + görgő:** mozgatás fel és le.
- **Nyilak:** a kijelölt sáv finom állítása. Fel és le a hangerő, balra és jobbra a hangmagasság.
- **Shift + fel vagy le:** szélesség. **Delete:** a sáv törlése. **Home:** teljes nézet.
- **A mérés grafikonjain:** a balra és a jobbra nyíl a kurzort lépteti 1/48 oktávval, Shifttel 1/3 oktávval. A Home és az
  End a grafikon szélére visz. Kattintás rögzíti a kurzort, újabb kattintás vagy az Esc feloldja.

## Amit még megmutathatsz
Az első három a grafikon fölötti [Nézet](ui:eq.viewMenu) menüben van.

- [Késleltetés (ms)](ui:eq.delayBtn) és [Fázis (°)](ui:eq.phaseBtn): mit tesz az EQ a hangok időzítésével. Haladóknak való.
- [Sávok](ui:zoom.bandLabels): kiírja, hol a mély, a közép és a magas.
- [Cél](ui:eqTarget.btn): egy célgörbét rajzol a görbéd mögé, hogy lásd, milyen messze vagy tőle.
- [Összevetés](ui:eq.compareTitle): a grafikon alatt legfeljebb két másik profilt vagy fájlt tehetsz a sajátod mellé.

## Mit hallasz tőle?
Semmit. A nagyítás, a célsáv és az összevetés csak a képet változtatja meg. A hang akkor változik, ha egy sávot mozgatsz.

## Gyakori hibák
- **A görgő nem állítja a szélességet.** Előbb kattints a grafikonra, és legyen kijelölt sáv.
- **Eltűnt a görbe.** Kilóg a nézetből, vagy ki van kapcsolva. Nyomd meg az [Igazít](ui:zoom.fit) gombot, és nézd meg, be
  van-e kapcsolva az [EQ Görbe (dB)](ui:eq.curveBtn).
- **Véletlenül elmozdítottál egy sávot.** Írd vissza a számot a sáv beállításainál, vagy tölts be újra egy mentett profilt.

## Korlátok
- Egyszerre legfeljebb két görbét vethetsz össze a sajátoddal.
- Az összevetett profil nem szól, csak látszik. Meghallgatni úgy tudod, ha betöltöd.
