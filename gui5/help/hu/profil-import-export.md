---
id: profil-import-export
title: "Profil importálása és exportálása"
lang: hu
group: eszkozok
order: 1
platforms: [linux, pi, windows, macos]
keywords: [import, export, profil, impulzusválasz, mappa]
phrases: [beállítás átvitele másik gépre, fájlból betöltés, elküldeném a beállításom, máshonnan kapott eq]
related: [kesz-profil-fejhallgatohoz, profil-mentese, convolver, preamp-tulvezerles]
checked: 15b7bf5
---

**Röviden:** máshonnan kapott hangszínbeállítást fájlból vagy beillesztett szövegből is betölthetsz, a sajátodat pedig
kimentheted.

## Mire jó?
Fórumokon, tesztoldalakon sok kész beállítás van szöveges formában. Ezeket nem kell kézzel átmásolnod: a program beolvassa
őket, és profilt készít belőlük.

## Mikor használd?
Ha a fejhallgatód nincs meg a beépített keresőben, ha valakitől beállítást kaptál, vagy ha a sajátodat akarod átvinni egy
másik gépre.

## Importálás
1. Az [Eszközök](ui:nav.tools) lapon nyomd meg a [Keresés és importálás](ui:tools.btnAutoEq) gombot, és válaszd a kézi
   importálás fülét.
2. Töltsd be a fájlt a [Fájl / Mappa Tallózása...](ui:imp.browse) gombbal, vagy illeszd be a szöveget a mezőbe.
3. Nézd meg, mit ismert fel a program: hány sávot, és kimaradt-e sor.
4. Nyomd meg a [Profil Létrehozása & Alkalmazás](ui:imp.create) gombot.

Ha sok fájlod van, a [Mappa hozzáadása](ui:imp.addFolder) gombbal egy egész mappát átnézhetsz, és kijelölheted, melyikből
legyen profil.

## Exportálás
1. Nyisd meg a [Hangzás](ui:view.sound) lapot, és válaszd ki a profilt.
2. A profil neve mellett nyomd meg a három pontot ([További profilműveletek](ui:preset.moreTitle)).
3. Válaszd az **Export** kezdetű pontot. Egy szöveges fájlt kapsz, amelyet más programok is be tudnak olvasni.

## Mit hallasz tőle?
A profil azonnal szól. Gyakran halkabb, mint előtte, mert a program helyet hagy a kiemelt hangoknak.

## Gyakori hibák
- **Mérési görbét töltöttél be beállítás helyett.** A mért görbe nem szűrőlista. Ahhoz a
  [Saját mérés betöltése](ui:hpc.ownBtn) gomb való.
- **Kimaradtak sorok.** A program csak azokat a szűrőket veszi át, amelyeket ismer. Kiírja, hányat hagyott ki és miért.
- **Impulzusválaszt importáltál, és kikapcsolt az EQ.** Ez így helyes: az ilyen profil a Konvolvert kapcsolja be helyette.

## Korlátok
- Az export csak az EQ-t és az alaphangerőt tartalmazza, a többi modult nem.
- A profilok együtt legfeljebb 12 MB-ot foglalhatnak. Ez nagyjából 15 000 profil.
