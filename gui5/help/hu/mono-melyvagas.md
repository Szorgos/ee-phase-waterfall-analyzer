---
id: mono-melyvagas
title: "Mono basszus és mélyvágás"
lang: hu
group: hangzas
order: 11
platforms: [linux, pi, windows, macos]
keywords: [mélyvágás, mono, bakelit, dübörgés, mélynyomó, subsonic]
phrases: [bakelit dübörgés, túl mély hangok levágása, ugrál a membrán, mélynyomó mono]
related: [elso-szobameres, bass-enhancer, video-kesik]
checked: 8362dfa
---

**Röviden:** a mélyvágás leveszi a hallhatatlanul mély hangokat, a mono keverés pedig egyformává teszi a basszust a két oldalon.

## Mire jó?
Ebben a modulban két külön dolog van.
- **Mélyvágás:** a nagyon mély, alig hallható hangokon a hangfal fölöslegesen dolgozik, és ettől a többi hang is romolhat.
  A mélyvágás ezeket kiveszi.
- **Mono keverés:** a legmélyebb hangoknál a füled alig érzi, honnan jönnek. Ha a két oldal basszusa eltér, a két hangfal
  részben kioltja egymást. A mono keverés közös basszust ad mindkét oldalnak.

## Mikor használd?
- **Bakelitlemeznél**, ha a mélynyomó magától mozog, vagy dübörög.
- **Kis hangfalnál**, hogy ne terhelje a mély, amit úgysem tud.
- **Mono keverést** akkor, ha a basszus gyenge vagy bizonytalan a hallgatási helyen.

## Mélyvágás lépésről lépésre
1. Nyisd meg a [Hangzás](ui:view.sound) lapot, és válaszd a [Mono](ui:mod.mono) modult.
2. Kapcsold be a [Mélyvágás](ui:ctl.monoSubsonic) kapcsolót. Ehhez a modul saját kapcsolója nem kell.
3. A [Vágási frekvencia](ui:mono.subFreq) legyen zenéhez 15 Hz, bakelithez 25 Hz.

A szobamérés után a program a te hangfaladhoz is javasolhat értéket. Telefonnal mért pontot tartalmazó sorozatból nem
javasol.

## Mono keverés lépésről lépésre
1. Kapcsold be a [Mono](ui:mod.mono) modult.
2. A javasolt beállítások közül válaszd a [Zenehallgatás](ui:mono.presetMusic) vagy a [Bakelit](ui:mono.presetVinyl) gombot.
3. Váltogass a [Feldolgozott](ui:ab.processed) és az [Eredeti](ui:ab.original) között.

Saját értékhez a [Mono határfrekvencia](ui:ctl.monoFreq) mondja meg, milyen magasságig legyen közös a hang. 80–120 Hz a
szokásos.

## Mit hallasz tőle?
A mélyvágásból jó esetben semmit, legfeljebb tisztább mélyet. A mono keveréstől feszesebb lehet a basszus. Olyan felvételen,
ahol a basszus eleve középen van, nincs különbség.

## Gyakori hibák
- **Vékony lett a basszus.** Túl magasra tetted a mélyvágást. Menj vissza 15–25 Hz-re.
- **Szűkült a tér.** A mono határ túl magas. Vidd 100 Hz alá.
- **Késik a hang a videóhoz képest.** A [Lineáris fázis (FIR)](ui:mono.modeFir) módot választottad. Videóhoz az
  [IIR](ui:mono.modeIir) való, annak nincs késése.

## Korlátok
- A mélyvágás 10 és 60 Hz között állítható.
- Nem véd meg minden túlterheléstől: a túl hangos zene a mélyvágással is árthat a hangfalnak.
