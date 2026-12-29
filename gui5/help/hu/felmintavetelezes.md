---
id: felmintavetelezes
title: "Felmintavételezés"
lang: hu
group: beallitasok
order: 4
platforms: [linux, pi, windows, macos]
keywords: [felmintavételezés, mintavétel, szűrő, 96 kHz, DAC]
phrases: [magasabb felbontású hang, 44100 helyett 96 kHz, feljavítani a zenét, hi-res hang, upsampling]
related: [hangeszkoz-puffer, terhelesjelzo, most-szol-jelut]
checked: cad1727
---

**Röviden:** a zenét lejátszás előtt nagyobb mintavételre alakítja. Új telepítésnél be van kapcsolva. Új részletet nem
ad hozzá, bármikor kikapcsolhatod.

## Mire jó?
A DAC-ok maguk is végeznek ilyen átalakítást, egyszerűbb szűrővel. Itt ugyanezt a gép számolja, pontosabban. Főleg régebbi
DAC-oknál és 44,1 kHz-es zenénél lehet értelme.

## Mikor használd?
Hagyd bekapcsolva, ha a géped bírja. Ha azt szeretnéd, hogy a fájl változatlanul szóljon, kapcsold ki.

## Lépések
1. Nyisd meg a [Beállítások](ui:nav.settings) → [Mintavételezés](ui:dev.tabRate) lapot.
2. A [Szabály](ui:ups.rule) listában nézd meg, mi van kiválasztva. Új telepítésnél ez a
   [Szinkron: a DAC legnagyobb azonos családú rátája (ajánlott)](ui:ups.ruleSync). Ez egész számú szorzóval dolgozik,
   például 44,1 → 88,2 kHz.
3. A többi értéket hagyd az alapértéken.
4. Indíts el egy számot, és nézd meg [A hang útja](ui:ups.chainTitle) részt: kiírja, miből mi lett.
5. Ha nem kell, válaszd a [Kikapcsolva](ui:ups.ruleOff) sort.

A böngésző és más programok hangjára a [Minden hang (rendszerhang is)](ui:ups.systemAudio) kapcsoló való.

## Mit hallasz tőle?
Modern DAC-kal valószínűleg semmit. Ha hallasz különbséget, az finom lesz, a legmagasabb hangoknál.

## Gyakori hibák
- **Azt várod, hogy hi-res lesz a fájlból.** Ami nincs a felvételen, azt nem teszi hozzá.
- **Lassú a géped, és akadozik a hang.** Válassz kisebb célt, vagy kapcsold ki. Már a kétszeres mintavétel is elég.
- **Késik a hang videónál.** A [Minden hang (rendszerhang is)](ui:ups.systemAudio) kb. 100–1100 ms késést ad. Videóhoz
  kapcsold ki.
- **Mégis az eredeti mintavétel látszik a DAC-on.** A rendszer visszaalakítja. Használj kizárólagos módot, Linuxon pedig
  [A forrást követi](ui:ao.rateFollow) módot.

## Korlátok
- DSD-fájlt és 192 kHz fölötti fájlt nem alakít át.
- Windowson a [Minden hang (rendszerhang is)](ui:ups.systemAudio) lehetőséghez külön virtuális hangkábel is kell. (Ez olyan program, amely hangkártyának látszik.) A telepítő kérésre
  letölti és telepíti (kb. 1,3 MB, más gyártó programja); a gép újraindítása után jelenik meg. Az Aqulify eltávolítása a
  kábelt nem törli. Bekapcsoláskor az Aqulify maga állítja rá a Windows kimenetét, kikapcsoláskor visszaállítja.
- 384 kHz fölött az EQ és a többi modul már nem hat.
