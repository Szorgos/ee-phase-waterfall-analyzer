---
id: crossfeed
title: "Crossfeed: természetesebb tér fejhallgatón"
lang: hu
group: hangzas
order: 8
platforms: [linux, pi, windows, macos]
keywords: [crossfeed, fejhallgató, sztereó, fáradtság, tér]
phrases: [fárasztó a fejhallgató, mintha a fejemben szólna, túl széles sztereó fülesen, hangfalas érzés fejhallgatón]
related: [kesz-profil-fejhallgatohoz, stereo-tools, eredeti-feldolgozott]
checked: 15b7bf5
---

**Röviden:** fejhallgatónál a bal oldal hangjából egy keveset a jobb füledbe is ad, és fordítva, ahogy a hangfalaknál történik.

## Mire jó?
Hangfalnál mindkét füled hallja mindkét hangfalat. Fejhallgatónál nem: a bal hang csak balra jut, a jobb csak jobbra. Emiatt
a zene a fejed közepében szólhat, és hosszabb idő után fárasztó lehet. A Crossfeed ezt enyhíti.

## Mikor használd?
- Fejhallgatóhoz és fülhallgatóhoz.
- Főleg régi sztereó felvételekhez, ahol egy hangszer teljesen az egyik oldalon szól.

**Hangfalhoz kapcsold ki.** Ott ez a keveredés a szobában magától megtörténik, a modul csak összemosná a teret.

## Lépések
1. Nyisd meg a [Hangzás](ui:view.sound) lapot, és válaszd a [Crossfeed](ui:mod.crossfeed) modult.
2. Kapcsold be.
3. Válassz egyet a három kész beállítás közül. A gombokon a dB-érték mutatja az erősséget: a 3,5 dB a leggyengébb
   ([Közeltéri stúdió (600 Hz / 3,5 dB)](ui:cf.studio)), a 4,5 dB a közepes, a 9,5 dB a legerősebb.
4. Hallgass végig egy-két számot, és csak utána dönts. Ha előtte saját értéket állítottál be, az aktív gomb újbóli
   megnyomása azt hozza vissza.

Ha saját értéket szeretnél, az [Áthallási Szint (Feed Level)](ui:ctl.cfFeed) mondja meg, mennyi hang jusson át a másik oldalra.
Az [Átvágási Frekvencia (Cutoff)](ui:ctl.cfFcut) azt, milyen magas hangokig.

## Mit hallasz tőle?
A szélső hangszerek beljebb kerülnek, a hang összefüggőbb lesz. Finom hatás: elsőre lehet, hogy csak annyit veszel észre,
hogy kevésbé fáraszt.

## Gyakori hibák
- **Szűkebbnek érzed a teret.** Ez a lényege, de lehet sok is. Válaszd a gyengébb beállítást.
- **Nem hallasz különbséget.** Próbáld olyan régi felvétellel, ahol az ének vagy a gitár csak az egyik oldalon szól.
- **Bekapcsolva maradt hangfalnál.** A Crossfeed állapotát a profil nem tárolja, ezért kézzel kell
  ki- és bekapcsolni.

## Korlátok
- Nem varázsol a fejhallgatóból valódi hangfalat; a zenét nem feltétlenül fogod magad előtt hallani.
- Egycsatornás (mono) felvételen nincs mit keverni, mert a két oldal egyforma.
