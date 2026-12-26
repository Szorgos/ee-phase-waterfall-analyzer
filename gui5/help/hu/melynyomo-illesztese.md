---
id: melynyomo-illesztese
title: "Mélynyomó illesztése (2.1)"
lang: hu
group: meres
order: 7.8
platforms: [linux, pi, windows, macos]
keywords: [szub, mélyláda, mélynyomó, crossover, fázis, búg, vágás, 2.1, váltás, meredekség]
phrases: [hogyan állítsam be a mélynyomót, búg a mélyláda, hol legyen a crossover, 0 vagy 180 fok fázis, szub illesztése a hangfalakhoz]
related: [elso-szobameres, eredmeny-oldal, szobarajz, gorbek-olvasasa]
checked: f5511150
---

**Röviden:** öt lépésben megméred külön a hangfalaidat és a mélynyomódat, majd a program megmondja, hova tekerd a
mélynyomó gombjait (váltás, hangerő, szükség esetén meredekség), és két rövid próbával eldönti, hogy a 0° vagy a 180°
fázis szól jobban. **Ez a funkció kísérleti; a program semmit nem állít át a hangláncon és a mélynyomón.**

## Mire jó?
Ha a mélynyomó (szub, mélyláda) és a hangfalak együtt szólnak, az átmenetnél könnyen búgás vagy kioltás keletkezhet.
A [Mélynyomó](ui:meas.page.subalign) fül segít megtalálni a legsimább átmenetet a két hangforrás között úgy, hogy a
mélynyomó helye ne hallatszódjon ki.

## Lépések
1. **[1. Előkészítés](ui:subalign.step.1):** add meg, hogy a hangfalak a mélynyomó szűrt kimenetéről kapják-e a jelet,
   van-e meredekség-kapcsoló a mélynyomón, és állítsd be, meddig szólhat legfeljebb a mélynyomó (alap: 70 Hz). Tedd a
   mérőmikrofont a hallgatóhelyre, és futtasd a [Szintpróba indítása](ui:subalign.s1.levelStart) próbát.
2. **[2. Hangfalak](ui:subalign.step.2):** kapcsold ki vagy tekerd le a mélynyomót, és mérd meg csak a hangfalakat.
   A program megbecsüli a hangfal alsó határát.
3. **[3. Mélynyomó](ui:subalign.step.3):** némítsd el a hangfalakat, kapcsold vissza a mélynyomót, és mérd meg. A
   program ellenőrzi, hogy valóban csak a mélynyomó szólt-e; ha a hangfalak még szóltak, vagy a mélynyomó már a 2.
   lépésben is szólt, pontosan jelzi, és ugyanott ismételhető.
4. **[4. Javaslat](ui:subalign.step.4):** a grafikonon látod a várható zöld sávot, a célgörbét, a hangfal alsó határát
   és a javasolt váltást. A felső határ csúszkájával bármikor újraszámolhatod a javaslatot. Állítsd be kézzel a
   mélynyomó gombjait a rajz szerint.
5. **[5. Ellenőrzés](ui:subalign.step.5):** kapcsold vissza a hangfalakat, és mérj egyet 0°, majd egyet 180° fázison.
   A program megmondja, melyik állás ad erősebb, egyenletesebb átmenetet. Ezután a
   [Tovább a szobakorrekcióhoz](ui:subalign.goToRoom) gombbal folytathatod a teljes szobakorrekcióval.

## Fontos tudnivalók
- **A program nem védi a hangfalakat**, ha azok nem a mélynyomó szűrt kimenetéről kapják a jelet: a hangfalak ilyenkor
  továbbra is megkapják a mély hangokat. Ha a mélynyomódon van szűrt kimenet, érdemes onnan bekötni a hangfalakat.
- **Fázist a program számításból nem állít**, mert a két külön mérés között nem ismert a pontos késleltetés. A 0° és
  180° közötti döntést mindig a két együtt mért próba hozza meg.
- **Telefonos mikrofon:** a telefon mikrofonja a legmélyebb hangokat levághatja, ezért a 2.1 illesztéshez valódi
  mérőmikrofon ajánlott.
- **Ablakváltás:** ha mérés közben elváltasz vagy kilépsz, a mérés megszakad, de az addig elkészült lépések a
  munkameneten belül megmaradnak.
