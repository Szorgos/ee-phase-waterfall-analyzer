---
id: eq-szuromodok
title: "Az EQ szűrőmódjai és a Decramp"
lang: hu
group: hangzas
order: 2
platforms: [linux, pi, windows, macos]
keywords: [IIR, FIR, FFT, SPM, decramp, fázis, késés]
phrases: [melyik eq mód a jobb, iir vagy fir, lineáris fázisú eq, előcsengés]
related: [parametrikus-eq, video-kesik, torz-vagy-recseg]
checked: cad1727
---

**Röviden:** ugyanazt az EQ-görbét a program többféleképpen is kiszámolhatja. A módok főleg a késésben különböznek.

## Mire jó?
Az EQ görbéje azt mondja meg, **mennyit** változzon a hang. A szűrőmód azt, **hogyan** számolja ki a program.
- **IIR** – gyors, nem késlelteti a hangot. Közben a különböző magasságú hangok időben kicsit elcsúsznak egymáshoz képest.
  Ezt hívjuk fázisváltozásnak; a legtöbb zenén nem hallani.
- **FIR, FFT, SPM** – minden hang egymáshoz képest a helyén marad (ez a **lineáris fázis**), cserébe az egész hang később
  szólal meg. A három mód a számítás módjában tér el, a cél ugyanaz. FIR és FFT módban a mélyekre a
  [Mély sávok:](ui:eq.lowBands) beállítás dönt (lásd lent).

## Mikor használd?
- Videóhoz, játékhoz, híváshoz: **IIR**.
- Zenehallgatáshoz: bármelyik jó. Ha nem akarsz ezzel foglalkozni, válassz hangminőség-fokozatot, az beállítja helyetted.

## Lépések
1. Nyisd meg a [Hangzás](ui:view.sound) lapot, és válaszd az [Equalizer](ui:mod.eq) modult.
2. A grafikon fölött, az [EQ Mód:](ui:strip.eqMode) listában válassz.
3. Hallgass ismert zenét, és nézz meg egy videót is. Ha a hang késik a képhez képest, menj vissza **IIR** módra.

## Mély sávok
Ez a választás csak FIR és FFT módban látszik.
- [Pontos (javasolt)](ui:eq.lowBandsExact): a mély, keskeny sávokból annyi szól, amennyit beállítasz. A mélyben a fázis
  nem marad lineáris. A szobakorrekció ezzel a beállítással számol.
- [Végig lineáris](ui:eq.lowBandsLinear): a fázis mindenhol lineáris, de a mély, keskeny sávokból csak egy rész szól. A
  görbe azt mutatja, amit tényleg hallasz.

## Mi az a Decramp?
IIR és FIR módban a legmagasabb hangoknál a sávok alakja kicsit eltorzulhat. A [Decramp:](ui:eq.decramp) ([További beállítások](ui:eq.moreMenu) menü) ezt csökkenti: a
program belül sűrűbben számol. Az **x2** jó kiindulás lehet. Az **x3** és az **x4** még sűrűbb, de több gépigénnyel jár. Nagy
mintavételű (176,4 kHz-es és nagyobb) zenénél a program nem használja, mert ott nincs rá szükség.

## Mit hallasz tőle?
Többnyire semmit vagy nagyon keveset. A hangszínt a sávok határozzák meg, nem a mód. Módváltáskor a hang egy pillanatra
elhalkul; ez nem hiba.

## Gyakori hibák
- **Lassabban indul vagy késik a hang.** Ez a lineáris fázis ára. 48 kHz-es hangnál az **SPM** kb. 85, a **FIR** és az **FFT**
  kb. 128 ezredmásodpercet késik.
- **Halk „előszél” egy éles ütés előtt.** Lineáris fázisnál a nagyon meredek szűrők előtt kis előcsengés lehet. Ha zavar,
  válts IIR módra, vagy használj szélesebb sávokat.
- **A program mást ír ki, mint amit beállítottál.** Linuxon és macOS-en az „élő korlát” rövidebb módra válthat, hogy más
  programok hangja ne késsen. A beállításod megmarad.

## Korlátok
- A sávonkénti szűrő-beállítást hagyd úgy, ahogy a profil megadta. Másik értéknél ugyanaz a szám más görbét adhat.
- A lineáris fázis nem „jobb minőség”, hanem másik kompromisszum.
