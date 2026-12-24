---
id: internetradio
title: "Internetrádió"
lang: hu
group: kezdo
order: 5
platforms: [linux, pi, windows, macos]
keywords: [rádió, állomás, adás, stream]
phrases: [rádiót hallgatnék, hogyan adok hozzá rádiót, nem szól a rádió, online adó]
related: [zenelejatszas, nem-szol-semmi]
checked: 15b7bf5
---

**Röviden:** vedd fel a kedvenc rádióid címét, vagy keresd meg őket név szerint, és hallgasd őket itt.

## Mire jó?
A rádió ugyanazokkal a hangbeállításokkal szól, mint a saját zenéid. Nem kell hozzá böngésző.

## Mikor használd?
Ha van kedvenc adód, amely az interneten is szól.

## Lépések
**Kereséssel (ez az egyszerűbb):**
1. Nyisd meg a [Zenetár](ui:view.library) lapon a [Rádió](ui:lib.radio) fület.
2. Jobb oldalon nyomd meg az [Állomáskereső bekapcsolása](ui:lib.radioCatalogOn) gombot. Olvasd el a tájékoztatót, és
   ha elfogadod, nyomd meg a [Bekapcsolom](ui:lib.radioCatalogOk) gombot.
3. Írd be az állomás nevét vagy egy részét, és indítsd el a keresést.
4. A találat mellett válaszd a [Felvétel a listába](ui:lib.radioAddThis) gombot.
5. Az állomás csempéjén nyomd meg a [Lejátszás](ui:lib.radioPlay) gombot.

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
- **„Ez szegmentált (HLS) adás”.** Ezt az adásfajtát a program még nem ismeri. Nézd meg, van-e a rádiónak másik címe.
- **Linuxon vagy Raspberry Pi-n a program a „curl” programot kéri.** Ez egy kis letöltőprogram; telepítsd a rendszer
  csomagkezelőjével.
- **Nem indul, mert hálózati lejátszóra játszol.** A rádió csak ezen a gépen szólhat. Válaszd vissza ezt a gépet az
  alsó sávban, a kimenetválasztóban.

## Korlátok
- Előre felvett állomás nincs, a listát te állítod össze.
- Kereséskor az állomáskatalógus szerverei látják a géped internetcímét és a keresett szöveget. A keresőt bármikor
  kikapcsolhatod ([Kereső kikapcsolása](ui:lib.radioCatalogOff), a kereső alján), a felvett állomásaid megmaradnak.
- Az adás élő: szünet után onnan folytatódik, ahol az adás éppen tart, vagy legfeljebb kb. 10 másodperccel korábbról.
