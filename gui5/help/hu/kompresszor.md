---
id: kompresszor
title: "Kompresszor: kisebb különbség a halk és a hangos részek között"
lang: hu
group: hangzas
order: 12
platforms: [linux, pi, windows, macos]
keywords: [kompresszor, dinamika, halk párbeszéd, hangos robbanás, esti film, háttérzene, zajos hely]
phrases: [nem értem a párbeszédet a filmben, túl hangosak a robbanások, este halkan néznék filmet, a halk részeket nem hallom]
related: [autogain, limiter, eredeti-feldolgozott]
checked: be48442d
---
**Röviden:** a halk részeket felhozza, a hangosakat visszaveszi. Esti filmhez és háttérzenéhez való. Zenehallgatáshoz érdemes
kikapcsolni, mert a dinamika is a zene része.

## Mire jó?
Este halkan nézel filmet: a párbeszéd alig hallatszik, a robbanás viszont túl hangos. A modul a felvétel saját átlagához
igazodik, ezért egy halk filmnél és egy hangos felvételnél is hasonlóan viselkedik.

## Hosszú halk jelenet után
Ha sokáig halk rész szól, a modul fokozatosan ahhoz igazodik. Amikor visszatér a korábbi hangerő, a hang kb. másfél
másodperc alatt áll vissza. A párbeszéd rövid szünetei nem billentik ki. Ugyanez igaz a film alatti
[Éjszakai mód](ui:video.night) kapcsolóra is.

## Lépések
1. Nyisd meg a [Hangzás](ui:view.sound) lapot, és válaszd a [Kompresszor](ui:mod.compressor) modult.
2. Válassz egy módot: [Esti film](ui:comp.p.night), [Háttérzene](ui:comp.p.background) vagy [Zajos hely](ui:comp.p.noisy).
   Ezzel a modul be is kapcsol.
3. Állítsd be a [Mennyire legyen egyenletes?](ui:comp.amount) csúszkát, vagy írd be mellé a számot. Dupla
   kattintásra a választott mód értéke jön vissza.
4. Ha a kép alatt figyelmeztetés jelenik meg, kapcsold be a [Limiter](ui:mod.limiter) modult.

## A kép
Az utolsó 20 másodperc hangereje. A halvány vonal az eredeti, a vastag a kiegyenlített. A csíkos rész emelés, a pöttyös
visszavétel. A szaggatott vonal a felvétel átlaga.

## A többi beállítás
- [Sávok](ui:comp.bands) – egyben, vagy 3–4 sávra bontva. Több sávnál a mély hangok nem rángatják a beszédet.
- [Gyorsaság](ui:comp.attack) és [Visszatérés](ui:comp.release) – milyen gyorsan vesz vissza, és milyen gyorsan áll helyre.
- [Legnagyobb emelés](ui:comp.maxUp) – ennél többet a halk részen sem emel.
- [Zajhatár](ui:comp.floor) – ennyivel az átlag alatt már nem emel, így a zaj sem erősödik.
- [Azonos hangerővel](ui:harm.match) – csak az összehasonlításnál hat: az Eredeti ugyanolyan átlagos hangerőn szól.

## Gyakori hibák
- **Lélegzik, pumpál a hang.** Vedd lejjebb a mértéket, vagy állíts hosszabb visszatérést.
- **Az elején még keresi a szintet.** Új felvételnél az első néhány másodperc alatt méri ki az átlagot.
- **Felerősödik a felvétel zaja.** Emeld feljebb a zajhatárt.

## Korlátok
- Rosszul beállítva élettelenné teszi a zenét.
- Bekapcsolva a lejátszás nem bitpontos.
- 384 kHz fölött nem fut.
