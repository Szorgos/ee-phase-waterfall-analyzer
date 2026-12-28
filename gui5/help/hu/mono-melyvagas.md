---
id: mono-melyvagas
title: "Mono basszus"
lang: hu
group: hangzas
order: 11
platforms: [linux, pi, windows, macos]
keywords: [mono, basszus, mélynyomó, bakelit]
phrases: [mélynyomó mono, közös basszus a két oldalon]
related: [melyvagas, elso-szobameres, bass-enhancer, video-kesik]
checked: d8a8008b
---

**Röviden:** a mono keverés egyformává teszi a basszust a két oldalon.

## Mire jó?
A legmélyebb hangoknál a füled alig érzi, honnan jönnek. Ha a két oldal basszusa eltér, a két hangfal részben kioltja
egymást. A mono keverés közös basszust ad mindkét oldalnak.

A hallhatatlanul mély hangok levágása külön sor a listában: [Mélyvágás](ui:ctl.monoSubsonic).

## Mikor használd?
Akkor, ha a basszus gyenge vagy bizonytalan a hallgatási helyen.

## Lépésről lépésre
1. Nyisd meg a [Hangzás](ui:view.sound) lapot, és kapcsold be a [Mono](ui:mod.mono) modult.
2. A javasolt beállítások közül válaszd a [Zenehallgatás](ui:mono.presetMusic) vagy a [Bakelit](ui:mono.presetVinyl) gombot.
3. Váltogass a [Feldolgozott](ui:ab.processed) és az [Eredeti](ui:ab.original) között. Amíg az Eredeti szól, a mélyvágás is
   kimarad.

Saját értékhez a [Mono határfrekvencia](ui:ctl.monoFreq) mondja meg, milyen magasságig legyen közös a hang. 80–120 Hz a
szokásos.

## Mit hallasz tőle?
Feszesebb lehet a basszus. Olyan felvételen, ahol a basszus eleve középen van, nincs különbség.

## Gyakori hibák
- **Szűkült a tér.** A mono határ túl magas. Vidd 100 Hz alá.
- **Késik a hang a videóhoz képest.** A [Lineáris fázis (FIR)](ui:mono.modeFir) módot választottad. Videóhoz az
  [IIR](ui:mono.modeIir) való, annak nincs késése.
