---
id: celgorbe-illesztes
title: "Célgörbe és saját illesztés"
lang: hu
group: eszkozok
order: 3
platforms: [linux, pi, windows, macos]
keywords: [célgörbe, illesztés, dőlés, saját ízlés, fejhallgató]
phrases: [saját ízlésemre szabnám, milyen hangzást szeretnék, melegebb hangzás a fejhallgatón, saját mérésből javítás]
related: [kesz-profil-fejhallgatohoz, fejhallgatok-osszevetese, parametrikus-eq]
checked: 15b7bf5
---

**Röviden:** te mondod meg, milyen hangot szeretnél, és a program ahhoz számolja ki a fejhallgatód EQ-ját.

## Mire jó?
A kész profilok egy általános ízléshez készültek. A **célgörbe** azt írja le, hova szeretnéd vinni a hangot. Ha több mélyet
szeretsz, a célt módosítod, és nem az EQ-sávokat egyenként.

## Mikor használd?
Ha a kész profil közel van ahhoz, amit szeretsz, de nem teljesen az. Kezdőként elég a kész profil.

## Lépések
1. Az [Eszközök](ui:nav.tools) lapon nyomd meg a [Keresés és importálás](ui:tools.btnAutoEq) gombot, és keresd meg a
   fejhallgatódat.
2. A találatnál nyomd meg az [Igazítás saját célhoz](ui:hpc.fitBtn) gombot.
3. Válassz célt a [Célgörbe](ui:hpc.target) listából. Elsőre az ajánlott jó kiindulás lehet.
4. Igazíts rajta. A [Dőlés](ui:hpc.tilt) az egész hangot melegebbé vagy fényesebbé teszi. A két polc csak a mélyet vagy csak
   a magasat emeli.
5. Nézd meg az előnézetet, majd nyomd meg az [Alkalmazás és mentés](ui:hpc.apply) gombot. Új profil készül.

Saját célt a [Célgörbe-szerkesztő](ui:tgt.openEditor) gombbal rajzolhatsz. A pontokat egérrel húzhatod, a kész görbét a
[Mentés a tárba](ui:tgt.save) gombbal teheted el.

## Mit hallasz tőle?
Azt a hangszínt, amelyet a céllal megadtál. 1–2 dB-es változás is észrevehető, ha széles tartományt érint.

## Gyakori hibák
- **Szobához való célt használsz fejhallgatóhoz.** Ez két külön dolog. A program ezért nem kínálja fel őket egymás helyett.
- **Fülhallgatóhoz a fejhallgató célját választod.** A [Célgörbe fajtája](ui:tgt.kindLabel) legyen a készülékedhez illő.
- **Furcsán szól a két oldal.** Ha a mérés bal és jobb fele nagyon eltér, a [Csatornánként](ui:hpc.modeSplit) helyett próbáld
  a [Közös korrekció](ui:rw.modeCommon) módot.

## Korlátok
- Ahol a fejhallgató nagyon keveset ad, ott a program nem emel korlátlanul. Kiírja, ha a célt nem érte el.
- Legfeljebb 200 saját célgörbét tárolhatsz.
- Néhány típushoz csak kész EQ van, mérés nem. Ezeknél az illesztés nem érhető el.
