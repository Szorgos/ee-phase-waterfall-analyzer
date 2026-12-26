---
id: internetradio
title: "Internetrádió"
lang: hu
group: kezdo
order: 5
platforms: [linux, pi, windows, macos]
keywords: [rádió, állomás, adás, stream, műfaj, ajánlott]
phrases: [rádiót hallgatnék, hogyan adok hozzá rádiót, nem szól a rádió, online adó]
related: [zenelejatszas, nem-szol-semmi]
checked: 15b7bf5
---

**Röviden:** válassz az ajánlott állomások közül, keress műfaj, ország vagy név szerint, vagy vedd fel a saját rádiódat.

## Mire jó?
A rádió ugyanazokkal a hangbeállításokkal szól, mint a saját zenéid. Nem kell hozzá böngésző.

## Mikor használd?
Ha van kedvenc adód, amely az interneten is szól.

## Lépések
**Az ajánlottak közül:**
1. Nyisd meg a [Zenetár](ui:view.library) lapon a [Rádió](ui:lib.radio) fület, és válaszd a [Felfedezés](ui:radio.discover)
   gombot.
2. Nyomd meg az állomás képén a lejátszás jelét: rögtön szól.
3. Ha tetszik, a plusz jellel felveheted a [Saját állomásaim](ui:radio.own) közé.

**A teljes kínálatból:**
1. Válassz egy műfajt, és nyomd meg az [Állomáskereső bekapcsolása](ui:lib.radioCatalogOn) gombot. Olvasd el a
   tájékoztatót, és ha elfogadod, nyomd meg a [Bekapcsolom](ui:lib.radioCatalogOk) gombot.
2. Az országod nevére kattintva a hazai adókat látod, a helyieket is. A program az országot a gép időzónájából tudja.
3. Szűkítheted ország és minőség szerint, alul pedig lapozhatsz.
4. A keresőmezőbe írd be a név elejét: két betűtől magától keres.

**Saját címmel:**
1. Keresd meg a rádió honlapján a hallgatási címet. Általában „Hallgatás” vagy „Stream” néven találod.
2. Fent nyomd meg az [Új állomás](ui:lib.radioAdd) gombot, írd be a nevet és a címet, majd [Mentés](ui:lib.save).

Kikapcsolni a fenti [Leállítás](ui:lib.radioStop) gombbal lehet, vagy a szóló állomás csempéjén.

Az állomás csempéjén a [Továbbiak](ui:lib.more) (⋯) menüben rendezheted a sorrendet ([Feljebb](ui:lib.moveUp),
[Lejjebb](ui:lib.moveDown)), átírhatod a címet ([Cím módosítása](ui:lib.radioEditUrl)), vagy törölheted az állomást
([Törlés](ui:lib.delete)).

## Mit hallasz tőle?
A rádió élő adását. A minőség az adótól függ; gyenge minőségű adásból a program sem tud jót csinálni.

## Gyakori hibák
- **„Ez a cím egy weboldal, nem hangfolyam.”** A rádió honlapjának címét adtad meg, nem az adásét. A hallgatási cím kell.
- **„Ez az adás titkosított, ezért nem játszható le.”** Az ilyen adás védett, a program nem tudja megszólaltatni. Nézd
  meg, van-e a rádiónak másik címe.
- **„Ez a szegmentált (HLS) adás olyan formátumú, amelyet a program nem ismer.”** Az .m3u8 végű címek többsége szól, de
  néhány ritka hangformátumot a program nem ismer. Itt is egy másik cím segíthet.
- **Linuxon vagy Raspberry Pi-n a program a „curl” programot kéri.** Ez egy kis letöltőprogram; telepítsd a rendszer
  csomagkezelőjével.
- **Nem indul, mert hálózati lejátszóra játszol.** A rádió csak ezen a gépen szólhat. Válaszd vissza ezt a gépet az
  alsó sávban, a kimenetválasztóban.

## Korlátok
- Az ajánlott állomásokat mi válogattuk, de az adók címe megváltozhat. Ha valamelyik nem indul, keresd meg a teljes
  kínálatban.
- Kereséskor az állomáskatalógus szerverei látják a géped internetcímét és azt, amit keresel. A keresőt bármikor
  kikapcsolhatod ([Kereső kikapcsolása](ui:lib.radioCatalogOff), a nézet alján), a felvett állomásaid megmaradnak.
- Az adás élő: szünet után onnan folytatódik, ahol az adás éppen tart, vagy legfeljebb kb. 10 másodperccel korábbról.
- A szegmentált (HLS, .m3u8 végű) adás lassabban indul, és kb. fél perccel az élő mögött járhat.
