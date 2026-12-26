---
id: most-szol-jelut
title: "Most szól és a jelút"
lang: hu
group: zene
order: 5
platforms: [linux, pi, windows, macos]
keywords: [most szól, borító, jelút, bitpontos, formátum]
phrases: [mi szól most, változtat-e valami a hangon, eredeti minőségben szól, hol látom a formátumot, albumborító]
related: [dalszoveg, zenelejatszas, hangeszkoz-puffer, felmintavetelezes]
checked: 15b7bf5
---

**Röviden:** egy lapon látod, mi szól, és milyen úton jut el a hang a fájltól a hangkártyáig.

## Mire jó?
A [Most szól](ui:nav.cover) lapon van a borító, a szám adatai és a bekapcsolt hangmodulok. A **jelút** azt mutatja, mi
történik közben a hanggal.

## Mikor használd?
Zenehallgatáskor szép háttérnek. A jelutat akkor nézd meg, ha kíváncsi vagy, változtat-e valami a hangon, vagy ha gyanús,
hogy nem jó helyen szól.

## Lépések
1. A menüben válaszd a [Most szól](ui:nav.cover) lapot.
2. A [Hangzás](ui:view.sound) kártyán egy kattintással be- vagy kikapcsolhatod a modulokat.
3. Nyisd ki a kártyát a [Kinyitás](ui:np.dspExpand) gombbal, és keresd meg az [Aktív jelút](ui:sig.title) részt.
4. Olvasd balról jobbra: [Forrás](ui:sig.source), [DSP](ui:sig.dsp), [Kimenet](ui:sig.output).

## Mit jelentenek a részek?
- [Forrás](ui:sig.source) – honnan jön a hang, és milyen a mintavétele.
- [DSP](ui:sig.dsp) – hány modul változtat a hangon. Ha egy sem, és a hang mintavétele sem változik, a
  [Bitpontos](ui:sig.bitperfect) felirat jelenhet meg.
- [Kimenet](ui:sig.output) – melyik eszköz szól, és mit kap.

A **bitpontos** azt jelenti, hogy a program egyetlen számot sem változtat meg a hangadatokban.

## Gyakori hibák
- **Azt hiszed, hogy ami nem bitpontos, az rossz.** Ha bekapcsolod az EQ-t, a hang szándékosan változik. Ez a dolga.
- **Bluetooth-eszközt használsz.** A Bluetooth tömöríti a hangot. A jelút ezt külön kiírja.
- **Nincs borító.** A [Beállítások](ui:nav.settings) → [Általános](ui:dev.tabGeneral) lapon, a [További beállítások](ui:set.more) részben bekapcsolhatod a [Borítókép keresése az interneten](ui:covsrch.toggle) lehetőséget.

## Korlátok
- A borító keresésekor az előadó, az album és a cím kimegy egy nyílt internetes adatbázisba. Ha ezt nem szeretnéd, hagyd
  kikapcsolva.
- A jelút a program által ismert részt mutatja. Azt nem látja, mit csinál a hanggal maga a hangkártya vagy az erősítő.
