---
id: felharmonikusok
title: "Felharmonikusok: színesebb hang kísérőhangokkal"
lang: hu
group: hangzas
order: 11
platforms: [linux, pi, windows, macos]
keywords: [felharmonikus, kísérőhang, melegség, csöves modell, szalag, páros, páratlan]
phrases: [melegebb hangot szeretnék, mi az a páros felharmonikus, csöves erősítő modell, túl steril a hang]
related: [bass-enhancer, eredeti-feldolgozott, limiter]
checked: 8fa287e5
---
**Röviden:** halk kísérőhangokat ad a zenéhez, sávonként külön szabályozva. Ez ízlés kérdése, nem hibajavítás.

## Mire jó?
Minden hangnak vannak kísérőhangjai: az alaphang kétszerese, háromszorosa, négyszerese és ötszöröse. Ezek adják a hang
színét. A modul ebből tesz hozzá egy keveset. A **páros** kísérőhangok beleolvadnak, a **páratlanok** határozottabbak.

## Lépések
1. Nyisd meg a [Hangzás](ui:view.sound) lapot, és válaszd a [Felharmonikusok](ui:mod.harmonics) modult.
2. Válassz egy hangulatot. Ezzel a modul be is kapcsol.
3. Állítsd be a [Mennyi legyen?](ui:harm.amount) csúszkát, vagy írd be mellé a számot. Dupla kattintásra visszaáll 100%-ra.
4. Váltogass a [Feldolgozott](ui:ab.processed) és az [Eredeti](ui:ab.original) között.

## A többi beállítás
- **Sávok:** a mély, a közép és a magas hangok külön állíthatók. A határok a képen húzhatók.
  Dupla kattintásra egy sáv csúszkája a választott hangulat értékére áll vissza.
- [Csak ez a sáv hasson](ui:harm.solo) – a zene teljes marad, csak a többi sáv hatása hallgat el.
- [Azonos hangerővel](ui:harm.match) – hagyd bekapcsolva, különben a hangosabb tűnik jobbnak.
- [Hangerővel erősödő](ui:harm.dynLoud) – a halk részek tiszták maradnak, a hangosak színesebbek.

## Csöves modell
Két csöves felépítés számított modellje, nem egy konkrét erősítő hangja. Az [Egyvégű](ui:harm.single) főleg 2., az
[Ellenütemű](ui:harm.pp) főleg 3. felharmonikust ad. Visszacsatolás nélküli végfokot számolunk. A valódi ellenütemű
erősítők többsége visszacsatolt, ezért kisebb a torzításuk. Az ellenütemű tartós, hangos résznél enyhén összenyom, mint a
csövek önbeálló munkapontja. Valósághű beállításnál a hatás finom, sokszor alig hallható.

Az oszlopok a modell értékei az éppen szóló jelszintnél, nem a zenén mért torzítás.

[A hangszóró visszahatása](ui:harm.load) azt mutatja, mit tenne a csöves erősítő kimeneti ellenállása egy átlagos kétutas
hangfallal. Valódi csöves erősítő, szobakorrekció vagy fejhallgató mellett hagyd kikapcsolva.

## Gyakori hibák
- **Zavaros, karcos hang.** Túl sok. Sok hangszernél kevesebb is elég.
- **Torzít a hangos résznél.** Kapcsold be a [Limiter](ui:mod.limiter) modult.
- **Alig hallok különbséget.** Finom hangulatnál és valósághű csöves beállításnál ez rendben van.

## Korlátok
- Ez szándékos színezés: a zenéhez olyat tesz hozzá, ami a felvételen nincs.
- A Hangulatok képe számított, a hozzáadott részt felnagyítva mutatja.
- A csöves modell nem számol kimenő transzformátort, tápegységet és meghajtófokozatot.
- 384 kHz fölött nem fut.
