---
id: csatornak-dither
title: "Csatornák és dither"
lang: hu
group: hangzas
order: 14
platforms: [linux, pi, windows, macos]
keywords: [bal, jobb, késleltetés, hallgatási hely, polaritás, dither, bitmélység]
phrases: [az egyik oldal hangosabb, csak balról jön a hang, nem középen szól, nem középen ülök]
related: [stereo-tools, elso-szobameres, eredeti-feldolgozott]
checked: cad1727
---

**Röviden:** ha nem középen ülsz a hangfalak között, itt teheted vissza középre a hangot.

## Mire jó?
Ebben a modulban két dolog van.
- **Csatornák:** ha közelebb ülsz az egyik hangfalhoz, annak a hangja előbb és hangosabban ér oda. Az ének ezért arra húz. Ha
  a közelebbi hangfalat kicsit késlelteted és halkítod, a kép visszakerül középre.
- **Dither:** nagyon halk, szándékos zaj, amely a számítás kerekítési hibáit rejti el.

## Mikor használd?
- A csatornákat hangfalhoz, ha a helyed nem középen van. Fejhallgatóhoz nem kell.
- A dithert akkor, ha EQ-t vagy más modult használsz. Nem kötelező, a különbség nagyon kicsi.

## A hang középre állítása
1. Mérd meg mérőszalaggal, milyen messze van a füled a két hangfaltól.
2. Vond ki egymásból a két távolságot. A különbséget centiméterben oszd el 34,3-mal. Ennyi ezredmásodperc (ms) kell. Példa:
   34 cm különbség kb. 1 ms.
3. Nyisd meg a [Hangzás](ui:view.sound) lapot, válaszd a [Csatornák](ui:os.tab) modult, és kapcsold be.
4. A **közelebbi** hangfal oldalán írd be a [Késleltetés](ui:ctl.osDelay) értékét.
5. Ugyanott vedd lejjebb a [Szint](ui:ctl.osGain) értékét, amíg az ének középről nem szól. 1–2 dB jó kiindulás lehet.

## Dither beállítása
1. A [Hangkártya bitmélysége](ui:ctl.osBits) maradjon 24, ha nem tudod, mennyi. A **bitmélység** azt mondja meg, milyen
   finom lépésekben fogadja a hangkártya a hangot.
2. A [Dither](ui:ctl.osDither) legyen [TPDF](ui:os.ditherTpdf). 16 bites hangkártyánál a [Zajformált](ui:os.ditherShaped) jobb.

## Mit hallasz tőle?
A jól beállított késleltetéstől az ének pontosan előtted szól. A dithert normál hangerőn valószínűleg nem fogod hallani.

## Gyakori hibák
- **Még jobban elhúz az egyik oldalra.** A távolabbi hangfalat késleltetted. Cseréld meg.
- **Vékony, üres a hang.** Bekapcsoltad az egyik oldalon a [Polaritás fordítva](ui:ctl.osInvert) kapcsolót. Ez csak akkor kell,
  ha az egyik hangfal kábele fordítva van bekötve.

## Korlátok
- A beállítás egyetlen helyre jó. Aki melletted ül, annak rosszabb lehet.
- Ha a hanghoz egyik modul sem nyúl hozzá, a dither magától nem fut.
- A „Legjobb” hangminőség-fokozat ezt a modult a zajformált ditherrel együtt magától bekapcsolja, de csak ha itt nincs
  beállított szint, polaritás vagy késleltetés.
