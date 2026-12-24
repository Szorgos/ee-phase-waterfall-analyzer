---
id: zaj-zenges
title: "Spektrogram: mi zaj és mi zengés?"
lang: hu
group: meres
order: 1.6
platforms: [linux, pi, windows, macos]
keywords: [spektrogram, zaj, zengés, csík, brumm, lecsengés]
phrases: [csík van a spektrogramon, honnan tudom hogy zaj vagy a szoba zeng, színes kép a mérésről, sokáig zúg egy mély hang]
related: [lecsenges-ajanlas, meres-vizeses, brumm-zaj, grafikon-tartomany]
checked: b7e9c07
---

**Röviden:** ami végig tart, az zaj. Ami a hang után lassan elhal, az a szobád zengése. A kettőnek más az orvossága.

## Mit látsz rajta?
A [Spektrogram](ui:meas.view.spectrogram) nézetben balról jobbra a mélytől a magasig haladnak a hangok, és **felülről lefelé telik az idő**. Olyan, mintha a
hang lecsorogna a képen.

A szín azt mutatja, milyen erős ott a hang. Alapból egyetlen barna szín árnyalatai látszanak. Világos témán a sötétebb a
hangosabb, sötét témán a világosabb. A kép melletti színoszlop írja ki, melyik árnyalat hány dB. Ha könnyebben olvasol több
színt, válaszd a [Színek](ui:spec.scale) résznél a [Színes](ui:spec.scale.multi) lehetőséget.

## Így különbözteted meg
- **Végig tartó függőleges csík: állandó zaj.** A kép tetejétől az aljáig ér, és alig változik az árnyalata. Már a mérőhang előtt
  is ott van. Ha 50 vagy 60 Hz-en, illetve ennek többszörösein áll, valószínűleg hálózati brumm.
- **Lefelé nyúló, elhalványuló nyelv: zengés.** A hanggal együtt indul, és lassan elfogy. Minél hosszabb a nyelv, annál tovább
  szól az a hang a szobában.
- **Csíkozott rész:** ott a program nem tudja eldönteni. Ilyenkor nem talál ki eredményt.

A [Hol a legerősebb](ui:spec.peaks) kapcsoló vonalat rajzol a képre: minden hangnál azt az időt mutatja, amikor a legerősebb volt.

A [Zaj vagy zengés](ui:meas.view.noise) nézet kisebb képét ugyanígy kell olvasni.

## Lépések
1. Az [Eszközök](ui:nav.tools) lapon nyomd meg a [Mérés megnyitása](ui:meas.cardOpen) gombot.
2. Felül válaszd a [Lecsengés](ui:meas.page.decay) oldalt, ott a [Spektrogram](ui:meas.view.spectrogram) nézetet.
3. Nyomd meg a [Mély (10–200 Hz)](ui:spec.band.low) gombot. A legtöbb gond ebben a részben van.
4. Vidd a kurzort egy csíkra vagy nyelvre: a program kiírja a frekvenciát, az időt és a szintet.
5. A [Zaj vagy zengés](ui:meas.view.noise) nézet listája számokkal is megmondja, melyik hang micsoda.

## Ha zaj
- A forrását keresd meg: ventilátor, hűtő, számítógép, tápegység. Kapcsold ki őket egyenként, és mérj újra.
- A hálózati brumm sokszor a kábelen át jöhet, nem a levegőben. Ehhez a **Brumm és zaj** cikk ad lépéseket.
- EQ-val ne javítsd. A zaj nem a zenéd része, a szűrő viszont a zenéből is elvenne.

## Ha zengés
- Ezt a szoba teszi a zenéhez. A függöny és a szőnyeg a mély hangokon keveset segíthet; oda inkább vastag hangelnyelő való.
- Az EQ nem rövidíti meg a zengést. Ha viszont visszaveszi a felerősödött hangot, a zengés is halkabb lehet, és kevésbé zavarhat.
- A hangfal és a hallgatási hely is számíthat: máshol más hangok erősödhetnek fel. A program nem választ helyet helyetted, a
  [Szobarajz](ui:meas.page.plan) oldalon viszont kiszámolja, amit kipróbálnál.

## Gyakori hibák
- **Minden nyelvet el akarsz tüntetni.** Minden szobában zeng valami. Az számít, ami hosszú és erős is.
- **A szélesebb csíkot erősebbnek nézed.** A szint a színben van, nem a szélességben.

## Korlátok
- A legmélyebb hangoknál az idő elmosódik a képen. Ott egy rövid hang is hosszabbnak látszik.
- Ha a mérés előtti csend nincs meg a felvételben, a zaj nehezebben ismerhető fel. Új mérés után az is látszik.
