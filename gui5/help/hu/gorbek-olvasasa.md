---
id: gorbek-olvasasa
title: "Hogyan olvasd a mérési görbéket?"
lang: hu
group: meres
order: 1
platforms: [linux, pi, windows, macos]
keywords: [mérés, görbe, frekvenciamenet, fázis, vízesés, spektrogram, zengés, brumm, lecsengés]
phrases: [mit jelent a görbe, nem értem a mérést, mit mutat a grafikon mérés után, jó-e az eredményem]
related: [eredmeny-oldal, elso-szobameres, ellenorzo-meres, mikrofon-kalibracio, zaj-zenges, lecsenges-ajanlas, grafikon-tartomany]
checked: 15b7bf5
---

**Röviden:** a legtöbb kérdésre a frekvenciamenet válaszol; a többi nézet azt mutatja meg, mikor és meddig szól a hang.

## Mire jó?
Mérés után a program többféle görbét rajzol ugyanabból a felvételből. Mindegyik másra felel: melyik hang erős, melyik késik,
és mi cseng túl sokáig a szobában.

## Mikor használd?
Szobamérés után, ha érteni szeretnéd, miért ezt a javítást kaptad, vagy hova érdemes tenni a hangfalat.

## A nézetek
- [Frekvenciamenet](ui:meas.view.response) – melyik hang mennyire hangos. Balra a mély, jobbra a magas. Ez a legfontosabb.
- [Fázis](ui:meas.view.phase) és [Csoportkésleltetés](ui:meas.view.group_delay) – melyik hang ér később a füledhez.
- [Ablakolt (FDW)](ui:meas.view.fdw) – ugyanaz a visszaverődések nagy része nélkül: inkább a hangfalat mutatja, mint a
  szobát.
- [Energia–idő](ui:meas.view.etc) – a tüskék visszaverődések. Minél jobbra vannak, annál később érkeznek.
- [Lépésválasz](ui:meas.view.step) – hogyan követi a hangfal a hirtelen hangot.
- [Spektrogram](ui:meas.view.spectrogram) – ahol a szín sokáig megmarad, az a hang sokáig búg a szobában.
- [Vízesés](ui:meas.view.csd) – ahol hosszú gerinc marad, az a hang sokáig búg a szobában. A képet húzással forgathatod.
- [Zaj vagy zengés](ui:meas.view.noise) – mi jön a szobától, és mi állandó zaj, például hálózati brumm.
- [Spektrogram](ui:meas.view.spectrogram) – idő és hangmagasság egy képen: mi cseng sokáig, és mi zaj.
- [Zaj vagy zengés](ui:meas.view.noise) – a zengő hangok és az állandó zajok listája.
- [Utózengési idők](ui:meas.view.acoustics) – mennyi idő alatt halkul el a hang, sávonként. Fölötte az
  [Ajánlott lecsengés](ui:decay.title) megmondja, hogy a szoba száraz, kellemes vagy visszhangos.

## Mekkora lecsengés jó?
Otthon 0,2 és 0,5 másodperc közötti átlag az ajánlás. A néma szoba sem jó, a visszhangos sem. Hogy miért, és honnan vannak a
számok, azt a **Mennyi lecsengés a jó?** cikkben olvashatod.

## Lépések
1. Az [Eszközök](ui:nav.tools) lapon nyomd meg a [Mérés megnyitása](ui:meas.cardOpen) gombot.
2. Felül válaszd az [Elemzés](ui:meas.page.analysis) oldalt, majd egy nézetet a grafikon fölött. Kezdd a [Frekvenciamenet](ui:meas.view.response) nézettel.
   A [Spektrogram](ui:meas.view.spectrogram), a [Vízesés](ui:meas.view.csd), a [Zaj vagy zengés](ui:meas.view.noise) és az [Utózengési idők](ui:meas.view.acoustics) a
   [Lecsengés](ui:meas.page.decay) oldalon van.
3. Nézd a **mély** részt, 300 Hz alatt. A széles púp dübörgő hang, a mély völgy hiányzó hang.
4. Vidd a kurzort egy pontra: a program kiírja a frekvenciát és a szintet. Kattintásra a kurzor rögzül.
5. Ha túl szőrös a görbe, válassz erősebb [Simítás](ui:meas.smooth.label) értéket. Ez csak a képet simítja.
6. A [Súgó: hogyan olvasd](ui:meas.helpTitle) rész mindig az éppen nyitott nézetet magyarázza.

## Gyakori hibák
- **Minden kis fogat ki akarsz simítani.** A füled a széles eltéréseket hallja, a keskeny völgyeket alig.
- **Az 1–2 dB-es eltérés miatt aggódsz.** Egy szobában a 10 dB-es ingadozás is megszokott.
- **Csak egy pontot nézel.** Pár centivel arrébb más a görbe. A pontok átlaga többet mond.

## Korlátok
- A görbe a mikrofon hibáit is tartalmazza, ha nincs hozzá kalibrációs fájl.
- A 20 Hz alatti rész a mérőhang tartományán kívül esik, ezért nem megbízható.
