---
id: szobarajz
title: "Szobarajz: a hangfalak helye és a mély hang"
lang: hu
group: meres
order: 7.5
platforms: [linux, pi, windows, macos]
keywords: [szobarajz, alaprajz, hangfalak helye, sarok, nyílás, átjáró, szimmetria]
phrases: [hova tegyem a hangfalakat, sarokba tett hangfal, nyitott átjáró a falon, hová üljek a szobában, szoba méretei]
related: [elso-szobameres, eredmeny-oldal, gorbek-olvasasa]
checked: 2b20168
---

**Röviden:** megrajzolod a szobádat, és a program kiszámolja, hogyan szól a mély hang ott, ahol ülsz. Mikrofon nem kell
hozzá.

## Mire jó?
A mély hang a falakról visszaverődik, és a szoba egyes pontjain erősebb, máshol gyengébb lesz. A rajzon elhúzhatod a
hangfalakat és a hallgatót, és azonnal látod, merre mozdul a görbe. Így kevesebbet kell bútort tologatni.

## Lépések
1. Az [Eszközök](ui:nav.tools) lapon nyomd meg a [Mérés megnyitása](ui:meas.cardOpen) gombot, és felül válaszd a
   [Szobarajz](ui:meas.page.plan) oldalt.
2. Add meg a szoba [Méretek](ui:roomplan.sizes) értékeit: szélesség, mélység, magasság.
3. Húzd a helyükre a hangfalakat és a hallgatót, vagy írd be a távolságokat a [Helyek (m)](ui:roomplan.places) táblázatba.
4. A görbe fölött válaszd ki, hogy a bal, a jobb vagy mindkét hangfal szóljon.
5. Próbálj ki más helyet, és hasonlítsd össze a görbét.

## Sarokba állított hangfal
A [Hangfalak a sarokba](ui:roomplan.corners) gomb mindkét hangfalat az elülső sarkokhoz teszi. A sarok általában felerősíti
a legmélyebb hangokat. Ez lehet jó is, de dübörgést is okozhat: nézd meg a görbén, mielőtt átrendezed a szobát.

## Nyílás a falon
Ha az egyik falon ajtó nélküli átjáró van, vagy hiányzik egy falszakasz, nyomd meg a
[Nyílás hozzáadása](ui:roomplan.openingAdd) gombot. Add meg, melyik falon van, hol kezdődik, milyen széles és milyen magas.
A rajzon is tolhatod. Legfeljebb két nyílás adható meg.

A program úgy számol, mintha a nyíláson a hang kimenne, és nem jönne vissza. Ha csak az egyik oldalfalon van nyílás, a két
hangfal mélyhangja eltérhet; ezt a [Nem szimmetrikus](ui:roomplan.symOff) felirat alatt olvashatod.

## Ha már mértél is
A számított görbére rákerül a mért görbe. A szintjét a program a számítotthoz igazítja, ezért az alakjukat vesd össze, ne a
magasságukat. A telefonos mérés nem kerül rá, mert a telefon a mély hangokat levághatja.

## Mire nem jó?
- **Nem mérés.** A görbe [Számított, nem mért](ui:roomplan.notMeasured). Korrekció nem készül belőle.
- **Nem keres neked helyet.** Csak azt számolja ki, amit letettél.
- **Csak a mély hangokra való,** 20 és 300 Hz között. A hangszínről és a térhatásról nem mond semmit.
- **Nem ismeri a bútort,** a ferde falat és a hangfalad saját hangját. Üres, téglalap alakú szobával számol.
- L alakú vagy tetőtéri szobánál csak tájékoztató.

## Gyakori hibák
- **A görbét pontosan hiszed.** Az irányt mutatja meg, nem a dB-eket. A döntést méréssel ellenőrizd.
- **A mozdulat a másik hangfalat is viszi.** Ilyenkor be van jelölve
  [A két hangfal tükrösen mozogjon együtt](ui:roomplan.mirror). Vedd ki a jelölést, ha külön mozgatnád őket.
- **Túl közel tetted a hallgatót.** Hangfaltól legalább fél méter kell a számításhoz.
