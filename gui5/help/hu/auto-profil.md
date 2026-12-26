---
id: auto-profil
title: "Auto Profil: magától vált"
lang: hu
group: eszkozok
order: 5
platforms: [linux, pi, windows, macos]
keywords: [automatikus, profil, váltás, Bluetooth, DAC, fejhallgató]
phrases: [magától váltson beállítást, más beállítás a fülesre és a hangfalra, automatikusan váltson bluetoothnál]
related: [profil-mentese, hangeszkoz-puffer, kesz-profil-fejhallgatohoz]
checked: 8288b38
---

**Röviden:** ha átváltasz fejhallgatóról hangfalra, a program magától betölti a hozzá való profilt.

## Mire jó?
A fejhallgatóhoz készült beállítás hangfalon rosszul szólhat. Az Auto Profil figyeli, hol szól a hang, és kicseréli a
profilt, így nem kell rá gondolnod.

## Mikor használd?
Ha legalább két hangeszközt használsz, és mindkettőhöz van profilod.

## Lépések
1. Az [Eszközök](ui:nav.tools) lapon, az [Auto Profil](ui:profile.autoSwitch) résznél nyomd meg a
   [Szabályok beállítása](ui:tools.btnAutoProfile) gombot.
2. Kapcsold be az automatikus váltást.
3. Válassz profilt az eszközök fajtái szerint: fejhallgató, hangszóró, külső USB DAC, Bluetooth.
4. Amihez nem kell külön profil, ott hagyd a [(Nincs hozzárendelve)](ui:profile.unassigned) értéket.

## Egy adott eszközhöz
1. Szóljon a hang azon az eszközön.
2. A [Hangzás](ui:view.sound) lapon válaszd ki a profilt, és nyomd meg mellette a három pontot.
3. Válaszd az [Ehhez az eszközhöz](ui:preset.deviceAssignPlain) pontot.

Az egy adott eszközhöz kötött profil **erősebb** a fajta szerintinél. Ha tehát minden Bluetooth-eszköznek van egy profilja,
az autós készüléked attól még kaphat sajátot.

## Mit hallasz tőle?
Az eszköz váltásakor megváltozik a hangszín. Az ablaknak nem kell nyitva lennie hozzá.

## Ha valamit még nem mentettél el
Ha a váltás előtt olyan beállítás szólt, amely egyik profilban sincs benne, például egy friss szobakorrekció, a program új
profilként megőrzi. Utána megkérdezi, mi legyen vele: [Megtartom](ui:autokept.keep),
[Visszaváltok rá](ui:autokept.back) vagy [Törlöm](ui:autokept.drop). Ha nem volt nyitva az ablak, a profiljaid között találod.

## Gyakori hibák
- **Nem vált.** Nézd meg, be van-e kapcsolva az automatikus váltás, és van-e profil az adott sorban.
- **Rossz profil töltődik be.** Lehet, hogy az eszközhöz külön profil van kötve. Az
  [Eszközönkénti profil](ui:profile.devicesTitle) listában törölheted.
- **Fejhallgatót dugtál a DAC-ba, és nem változott semmi.** A gép csak a DAC-ot látja, azt nem, hogy mi van benne.

## Korlátok
- Az EQ-t vagy a Konvolvert cseréli. A többi modul állása csak akkor vált, ha a profil [Teljes lánc](ui:chainp.tag)
  választással készült.
- A program az eszköz neve alapján dönt. Szokatlan nevű eszköznél az eszközhöz kötés a biztosabb.
