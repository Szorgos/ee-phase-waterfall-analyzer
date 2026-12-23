---
id: fazissimitas
title: "Fázissimítás (haladó)"
lang: hu
group: meres
order: 6
platforms: [linux, pi, windows, macos]
keywords: [fázis, késleltetés, basszus, kísérleti]
phrases: [mélyhangok késése, fázis javítása, időben szétesik a basszus]
related: [gorbek-olvasasa, basszus-osszhang, ellenorzo-meres]
checked: 8362dfa
---

**Röviden:** a mélyhangok egymáshoz képesti késését egyenletesebbé teheti. Kísérleti és haladó funkció, a legtöbb szobához
nem kell.

## Mire jó?
A hangfal nem minden mély hangot ad le pontosan egyszerre. A **közös fázis** nézet megmutatja, mi az a késés, amely minden
mérési ponton ugyanaz. Ezt lehet kézzel elsimítani.

## Mikor használd?
Ha a szobakorrekció már kész, és kísérletezni szeretnél. Ha csak dübörög a basszus, ez nem segít: arra az EQ való.

## Lépések
1. Mérj legalább 3, inkább 4–5 pontot, egymástól 30–50 cm-re.
2. Válaszd a [Közös fázis](ui:meas.view.excess_common) nézetet.
3. Nézd meg a grafikon alatti csíkot. Csak a [Javítható](ui:phase.common.state.correctable) jelű részekkel érdemes
   foglalkozni.
4. A [Fázissimítás](ui:phase.smooth.title) résznél nyomd meg a [Szakasz hozzáadása](ui:phase.smooth.add) gombot.
5. A szakasz közepét tedd egy mért völgyre. Az előnézet azonnal mutatja a hatást.
6. Kapcsold be a [Közös fázissimítás](ui:phase.smooth.enable) lehetőséget. Addig a hang nem változik.

## Mit hallasz tőle?
Lehet, hogy semmit. Ha van különbség, a mély ütések lehetnek egységesebbek. Hallgasd meg be- és kikapcsolva is, és ha nem
hallod, hagyd kikapcsolva.

## Gyakori hibák
- **Közel mért pontok.** Ha a mikrofon alig mozdult, a hiba közösnek látszik, pedig csak helyi.
- **Völgy nélküli helyre teszed a szakaszt.** Ott a szűrő csak késleltet. A program erre figyelmeztet.
- **Nem hat semmit.** Több kimenetes, zónás módban a fázissimítás nem működik.

## Korlátok
- Ha a sorozatban telefonos mérési pont van, nem kapcsolható be és nem állítható. A már bekapcsolt simítás kikapcsolható.
- Csak **hozzáadni** tud késést, elvenni nem. A basszust nem hozza előrébb.
- A szakaszok 30 és 300 Hz közé tehetők.
- A program nem tölti ki helyetted az értékeket, és nem mondja meg, melyik a legjobb.
