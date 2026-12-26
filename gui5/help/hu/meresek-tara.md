---
id: meresek-tara
title: "Mérések tára: régi mérések és összevetésük"
lang: hu
group: meres
order: 7.8
platforms: [linux, pi, windows, macos]
keywords: [régi mérés, mentett mérés, összehasonlítás, összevetés, archívum, visszanyitás]
phrases: [hol vannak a régi méréseim, két mérés összehasonlítása, mit javított a panel, mérés mentése]
related: [elso-szobameres, eredmeny-oldal, szobarajz, gorbek-olvasasa]
checked: 200b22f2
---

**Röviden:** minden szobamérésed magától megmarad. Bármelyiket újra megnyithatod, és kettőt egymásra rajzolva látod, mi változott.

## Hol találom?
Az [Eszközök](ui:nav.tools) lapon nyomd meg a [Mérés megnyitása](ui:meas.cardOpen) gombot, és fent válaszd a
[Mérések](ui:meas.page.archive) gombot.

## Két mérés összevetése
1. Kattints a listában az egyik mérésre: ez lesz az A.
2. Kattints egy másikra: ez lesz a B. A [Csere](ui:arch.swap) gomb megfordítja a kettőt.
3. A felső grafikonon egymáson látod a két görbét, alatta a [Különbség](ui:arch.diff) görbéjét.

Három szám foglalja össze a változást: hol a legnagyobb az eltérés, mennyivel került közelebb a görbe a célhoz, és hogyan változott a
lecsengés 1 kHz-en. Ami a két mérésből nem számolható, az nem jelenik meg.

**Jó összevetéshez** ugyanoda tedd a mikrofont, ugyanazzal a hangerővel mérj, és egyszerre csak egy dolgon változtass. A program a két
görbét a középhangokhoz igazítja, ezért a hangszín változását látod, a hangerőét nem.

## Régi mérés megnyitása
A [Megnyitás](ui:arch.open) gomb visszatölti a mérést, a részletes felvétellel együtt. Utána az elemzések, a lecsengés és a
korrekció is ezzel dolgozik. A mostani mérésed közben szintén bekerül a tárba.

## Név, mentés, törlés
- Az új mérések név nélkül kerülnek a tárba, a dátumukkal. Az [Átnevezés…](ui:meas.rename) gombbal adhatsz nekik nevet.
- A [Mentés fájlba](ui:arch.export) szövegfájlt készít a görbékből.
- A [Fájlból…](ui:arch.fromFile) gomb egy korábban fájlba mentett teljes mérést nyit meg (.json).
- A program magától egyetlen mérést sem töröl. Amit te törölsz, az nem hozható vissza.

## Gyakori hibák
- **Két különböző mikrofon.** Ilyenkor a különbség a mikrofonoké is lehet, nem csak a szobáé.
- **Több dolog változott egyszerre.** Nem derül ki, melyik mit okozott.
