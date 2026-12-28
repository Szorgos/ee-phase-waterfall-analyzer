---
id: elso-inditas
title: "Első indítás: mi hol van?"
lang: hu
group: kezdo
order: 1
platforms: [linux, pi, windows, macos]
keywords: [kezdés, lapok, nyelv, téma, engedély, motor]
phrases: [hogyan kezdjem, most telepítettem, mire jó ez a program, hol találom a dolgokat]
related: [kesz-profil-fejhallgatohoz, zenelejatszas, nem-szol-semmi]
checked: cad1727
---

**Röviden:** az Aqulify a gépeden szóló zenét javítja és alakítja, és saját zenelejátszója is van.

## Mire jó?
Két része van. Az egyik az ablak, amelyet látsz. A másik a **motor**: ez a háttérben dolgozik a hangon, akkor is, ha az
ablak nincs nyitva. Ha a motor nem fut, a beállítások nem hatnak a hangra.

## Mikor olvasd el?
Ha most látod először a programot, vagy nem találsz benne valamit.

## Lépések
1. Nézd meg a jobb felső sarokban a motor állapotát. Ha „Motor” és egy verziószám áll ott, minden rendben.
2. Engedélyezd a hangot, ha a rendszer kéri. Ez gépenként más:
   - **Linux, Raspberry Pi:** a rendszer hangbeállításaiban legyen az **Aqulify** a kimenet.
   - **Windows:** a telepítő mindent beköt. Ha új hangkártyát csatlakoztatsz, a program szól, ha azt külön be kell kapcsolni.
   - **macOS 14.2-től:** első indításkor engedélyezd a rendszerhang rögzítését. Régebbi macOS-en egy ingyenes virtuális
     hangeszköz is kell (olyan program, amely hangkártyának látszik); az Aqulify kiírja a nevét. Ha a kimeneted
     mikrofonos is (például USB-headset), vagy a virtuális eszközt használod, a Mikrofon engedélye is kell. A mikrofonról
     ilyenkor nem veszünk fel hangot.
3. A nyelvet a felső sávban választod ki, a [Nyelv](ui:ui5.language) listában.
4. Indíts el egy zenét bármelyik programban, és nyisd meg a [Hangzás](ui:view.sound) lapot. A görbe mögött mozog a
   zene képe.

## Mi hol van?
- [Hangzás](ui:view.sound): a hang alakítása, például a hangszínszabályzó.
- [Zenetár](ui:view.library): a saját zenéid, a listák és a rádió.
- [Most szól](ui:nav.cover): az éppen szóló szám és a hang útja.
- [Eszközök](ui:nav.tools): fejhallgató-profil keresése, szobamérés, távirányító.
- [Beállítások](ui:nav.settings): hangeszköz, lejátszó, megjelenés, frissítés.

Ha egy beállítást nem találsz, írd be a nevét a [Beállítások](ui:nav.settings) lapon a [Keresés a beállítások között](ui:set.search) mezőbe. A ritkábban
használtak a [További beállítások](ui:set.more) alatt vannak.

Billentyűvel is válthatsz: Alt+1-től Alt+5-ig. A Hangzás lapon az első Tab az [Ugrás a DSP-lánchoz](ui:chain.skip) gombot
mutatja meg; Enterrel a modulokhoz lépsz. Az [Eszközök](ui:nav.tools) lap ott nyílik meg, ahol legutóbb jártál; a
teljes listához a bal felső [Eszközök](ui:nav.tools) gomb visz vissza.

Az ablak szélén álló **oldalsó panelen** vannak a részletes beállítások, például a hangmodulok listája. Kis ablakban
elrejtőzik. Ilyenkor a felső [Oldalsó panel](ui:ui5.inspectorToggle) gomb hozza elő.

## Mit hallasz tőle?
Alapállapotban semmit, amíg be nem kapcsolsz valamit. Kezdésnek egy fejhallgató-profil adja a legtöbbet.

## Gyakori hibák
- **Bezártad az ablakot, és a hang is megváltozott.** Bezáráskor a program megkérdezi, mit szeretnél. Ha a
  [Bezárás](ui:close.quit) gombot választod, a motor is leáll, és a hang visszaáll az eredetire. Ha azt akarod, hogy fusson
  tovább, Windowson a [Tálcára](ui:close.trayWin), macOS-en a [Menüsorra](ui:close.trayMac), Linuxon a
  [Háttérbe](ui:close.trayLinux) gombot válaszd.
- **Induláskor kérdez a program.** A [Visszaállítás](ui:restore.restore) a legutóbbi beállításaidat hozza vissza, az
  [Alapállapot](ui:restore.default) mindent kikapcsolva indít.

## Korlátok
- Linuxon a háttérben futáshoz ikonterület kell az asztali környezetben. Ha nincs, csak a bezárás választható.
