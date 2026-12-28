---
id: melyvagas
title: "Mélyvágás"
lang: hu
group: hangzas
order: 11
platforms: [linux, pi, windows, macos]
keywords: [mélyvágás, bakelit, dübörgés, subsonic]
phrases: [bakelit dübörgés, túl mély hangok levágása, ugrál a membrán]
related: [mono-melyvagas, elso-szobameres, video-kesik]
checked: d8a8008b
---

**Röviden:** a mélyvágás leveszi a hallhatatlanul mély hangokat, hogy a hangfal ne dolgozzon rajtuk fölöslegesen.

## Mire jó?
A nagyon mély, alig hallható hangokon a hangfal fölöslegesen dolgozik, és ettől a többi hang is romolhat. A mélyvágás
ezeket kiveszi.

## Mikor használd?
- **Bakelitlemeznél**, ha a mélynyomó magától mozog, vagy dübörög.
- **Kis hangfalnál**, hogy ne terhelje a mély, amit úgysem tud.

## Lépésről lépésre
1. Nyisd meg a [Hangzás](ui:view.sound) lapot.
2. A [DSP-lánc](ui:chain.title) listájában kapcsold be a [Mélyvágás](ui:ctl.monoSubsonic) sort. A
   [Mono](ui:mod.mono) modul nem kell hozzá: a két sor egymástól függetlenül működik.
3. Nyisd ki a sort. A [Vágási frekvencia](ui:mono.subFreq) legyen zenéhez 15 Hz, bakelithez 25 Hz.

Kikapcsoláskor a program megjegyzi a frekvenciát, és a következő bekapcsoláskor azzal folytatja. A szobamérés után a te
hangfaladhoz is javasolhat értéket. Telefonnal mért pontot tartalmazó sorozatból nem javasol.

## Mit hallasz tőle?
Jó esetben semmit, legfeljebb tisztább mélyet.

## Gyakori hibák
- **Vékony lett a basszus.** Túl magasra tetted a mélyvágást. Menj vissza 15–25 Hz-re.
- **Késik a hang a videóhoz képest.** A [Lineáris fázis (FIR)](ui:mono.modeFir) módot választottad. Videóhoz az
  [IIR](ui:mono.modeIir) való, annak nincs késése. A futó mód késleltetését a kinyitott sor kiírja.

## Korlátok
- A mélyvágás 10 és 60 Hz között állítható.
- Nem véd meg minden túlterheléstől: a túl hangos zene a mélyvágással is árthat a hangfalnak.
