---
id: hangutankenti-eq
title: "Hangutankénti EQ"
lang: hu
group: hangzas
order: 16
platforms: [linux, pi, macos]
keywords: [keresztváltó, út, EQ, mélysugárzó, sáv, hangszóró]
phrases: [külön hangszín a mélynyomónak, hangszórónként külön beállítás, magassugárzó külön eq]
related: [tobb-kimenet-keresztvalto, parametrikus-eq, preamp-tulvezerles]
checked: cad1727
---

**Röviden:** aktív keresztváltónál minden hangszórónak külön kis hangszínszabályzója (EQ) lehet.

## Mire jó?
A közös EQ minden hangszóróra hat. Az útonkénti EQ csak arra az egyre, amelyiknél beállítod. Az „út” a keresztváltó egy
sávja: mély, közép vagy magas. Például a mélysugárzó dübörgését itt csökkentheted.

## Mikor használd?
Ha az [Aktív keresztváltó](ui:mo.modeXover) már működik, és egyetlen hangszóró szól furcsán.

## Mi kell hozzá?
Linux, Raspberry Pi vagy macOS, több kimenettel. Lásd: Több kimenet és keresztváltó.

## Lépések
1. A [Kimenetek](ui:mo.tab) modulban az [Üzemmód](ui:mo.mode) legyen [Aktív keresztváltó](ui:mo.modeXover).
2. A megfelelő kimenetnél nyomd meg az [EQ](ui:way.editBtn) gombot.
3. Nyomd meg a [+ Sáv hozzáadása](ui:way.addBand) gombot.
4. Válassz típust: [Harang (Bell)](ui:way.typeBell) egy szűkebb tartományhoz,
   [Mélypolc (Low shelf)](ui:way.typeLowShelf) a mélyekhez, [Magaspolc (High shelf)](ui:way.typeHighShelf) a
   magasakhoz.
5. Add meg a frekvenciát (hangmagasság), az erősítést (hangerő, dB) és a Q-t (a változás szélessége).
6. Hasonlítsd össze a [Bekapcsolva (A/B)](ui:way.enable) kapcsolóval.
7. Ha elölről kezdenéd: [Alaphelyzet](ui:way.reset).

## Mit hallasz tőle?
Csak az adott hangszóró hangszíne változik. A grafikon az [Aktuális út](ui:way.legendWay) és az
[Összes út összege](ui:way.legendSum) görbét mutatja.

## Gyakori hibák
- **Közös EQ helyett itt állítasz mindent.** Ami az egész hangra vonatkozik, a közös EQ-ba való.
- **Sokat emelsz.** Kikapcsolt limiternél (a limiter a túl hangos csúcsokat fogja vissza) a kimenet torzíthat. Inkább
  vágj.

## Korlátok
- Útonként legfeljebb 10 sáv, az emelés legfeljebb +6 dB.
- A frekvencia 20–20000 Hz, az erősítés −18…+6 dB, a Q 0,3–10 lehet.
- A változtatás azonnal érvénybe lép, nincs külön alkalmazás gomb.
- A független zónák üzemmódban ez az EQ nem látszik, de a beállítás megmarad.
