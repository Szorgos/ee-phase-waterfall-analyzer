---
id: korrekcio-beallitasai
title: "A korrekció beállításai"
lang: hu
group: meres
order: 3
platforms: [linux, pi, windows, macos]
keywords: [korrekció, célgörbe, mélyek, magasak, hangerő-tartalék, A/B]
phrases: [túl sok vagy túl kevés a javítás, milyen legyen a szobakorrekció, mennyi basszus maradjon]
related: [eredmeny-oldal, elso-szobameres, ellenorzo-meres, profil-mentese, preamp-tulvezerles]
checked: 8362dfa
---

**Röviden:** a mérés után itt döntöd el, milyen legyen a javítás, mielőtt alkalmazod.

## Mire jó?
A mérés megmutatja, mit tesz a szoba. A beállításokkal megadod, milyen hangzást szeretnél, és a program ehhez számol
javítószűrőket (EQ, azaz hangszínszabályzó sávokat). Ez az oldalsó panelen a [Szobakorrekció (EQ)](ui:meas.eqTitle) rész.

## Mikor használd?
A mérés után, ha a javaslat túl vastag, túl vékony vagy nem tetszik.

## Lépések
1. Ha mindkét csatornát mérted, a [Korrekció módja:](ui:rw.modeLabel) legyen
   [Csatornánként (ajánlott)](ui:rw.modeSplit), vagy [Közös korrekció](ui:rw.modeCommon).
2. A [Mélyek](ui:rw.bass) és a [Magasak](ui:rw.treble) csúszkával formáld a célgörbét (a kívánt hangzást).
3. A [Hangerő-tartalék (Headroom)](ui:rw.headroom) azt a hely, amit a program az emelésnek hagy.
4. A [Javasolt szűrők](ui:rw.filtersTitle) listájában egyenként ki-be kapcsolhatod a sávokat.
5. Nyomd meg a [Korrekció alkalmazása](ui:room.applyBtn) gombot; a [Hallgasd meg](ui:res.listen.title) kártyáról is elérhető.
6. Hasonlítsd össze az [Eredmény](ui:meas.page.result) oldalon az [Eredeti](ui:res.listen.original) és a [Korrigált](ui:res.listen.corrected) gombbal. Ha nem tetszik: [Visszavonás](ui:room.undoBtn).
7. Ha jó: [Mentés profilként](ui:room.saveProfileBtn).

A [Haladó részletek ▼](ui:rw.advancedToggle) alatt más célgörbét, simítást és töréspontot (a mélyek és magasak határa)
is választhatsz.

## Mit hallasz tőle?
Kevesebb dübörgést és egyenletesebb mélyet. A [Hallgasd meg](ui:res.listen.title) résznél hallod a különbséget.

## Gyakori hibák
- **Elvesznek a saját EQ-sávjaid.** Az alkalmazás lecseréli őket, ezért előbb mentsd profilba.
- **A kapcsolók nem hatnak azonnal.** Csak a Korrekció alkalmazása gombbal lépnek érvénybe.
- **Az egyik hangfal hangosabb.** Ezt a program kiírja, de nem javítja; a hangerő-egyensúllyal állítsd.

## Korlátok
- Telefonos mikrofonnal mért sorozatból nem készül korrekció.
- A program főleg az 500 Hz alatti kiemeléseket vágja. Emelni legfeljebb 3 dB-t emel összesen.
- A [Hangzást megőrző (csak a szoba hibái) – egyszerű mikrofonnal is](ui:rw.targetPreserve) célnál a mélyek, magasak és a töréspont nem állítható.
- Ha a korrekció előerősítést (a teljes hang halkítását) kér, a program a limitert is bekapcsolja, hogy ne torzítson.
- A [Mélyvágás](ui:subrec.title) javaslat magától nem kapcsol be.
