---
id: analog-nezet
title: "Analóg nézet: magnó, lemezjátszó, mutatós műszer"
lang: hu
group: hangzas
order: 20
platforms: [linux, pi, windows, macos]
keywords: [analóg, VU, mutató, magnó, lemezjátszó, LED, csúcs]
phrases: [régi hifi kinézet, kazettás magnó tekercs, mutatós kijelző, kivezérlésmérő]
related: [vizeses, limiter, preamp-tulvezerles]
checked: 15b7bf5
---

**Röviden:** régi hifi-készülékek képe, amely a valódi zenével együtt mozog.

## Mire jó?
Főleg látvány, de a műszerek valódi értéket mutatnak: a két oldal hangerejét. A **VU-mérő** a régi erősítők mutatós műszere;
nem a pillanatnyi csúcsot, hanem az átlagos hangerőt jelzi, ahogy a fül is hallja.

## Mikor használd?
Ha zenehallgatás közben szép képet szeretnél, vagy gyorsan látni akarod, szól-e mindkét oldal.

## Lépések
1. Nyisd meg a [Hangzás](ui:view.sound) lapot, és felül válaszd az [Analóg](ui:analog.tab) nézetet.
2. Válassz gépet: [Orsós magnó](ui:analog.machine.reel), [Lemezjátszó](ui:analog.machine.tt),
   [VU-mérő](ui:analog.machine.vu) vagy [LED-sáv](ui:analog.machine.led).
3. Válassz megjelenést, például [Fém](ui:analog.style.metal), [Fa](ui:analog.style.wood) vagy
   [Fotó – élő](ui:analog.style.photo). A LED-sávnak egyféle kinézete van.
4. Indíts el egy zenét.

## Mit jelentenek a jelzések?
- **A mutató a piros mezőben:** hangos a zene átlaga. Ez nem hiba, és nem torzítás.
- **[Csúcs](ui:analog.peak) lámpa:** a jel egy pillanatra a felső határ közelébe ért. Ha sokszor villan, vegyél vissza az EQ
  kiemeléseiből.
- **[TÚLVEZ.](ui:analog.clipOn) a LED-sávnál:** a jel elérte a határt, itt már lehet torzítás. A
  [Csúcs törlése](ui:analog.resetPeak) gomb törli a jelzést.
- **–18, –14, –12:** a VU-mérő érzékenysége. Ha a mutató mindig a pirosban van, válaszd a –12-t. Ha alig mozdul, a –18-at.

## Mit hallasz tőle?
Semmit. A nézet nem nyúl a hanghoz, és nem ad hozzá „analóg” hangzást.

## Gyakori hibák
- **A két tekercs egyforma, vagy a hangkar középen áll.** A program ilyenkor nem tudja, hol tart a szám. Rádiónál ez mindig így
  van.
- **A mutató nem követi a hangerőgombot.** Nem is kell: a zene jelét méri, a rendszer és az erősítő hangereje nélkül.
- **Nem forog semmi.** Nem szól zene, vagy a rendszerben kevesebb mozgást kértél.

## Korlátok
- A mutató és a lámpa a kimenő jelet mutatja, nem azt, milyen hangos a szobában.
- Hangfelvételi szintbeállításhoz nem hitelesített műszer.
