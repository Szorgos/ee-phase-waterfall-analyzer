---
id: meres-vizeses
title: "A mérés vízesése: mit mutat, és mire jó?"
lang: hu
group: meres
order: 1.7
platforms: [linux, pi, windows, macos]
keywords: [vízesés, mérés, lecsengés, gerinc, szelet, CSD, forgatás, nézőpont]
phrases: [mit jelentenek a gerincek a mérésen, térbeli kép a szobámról, miért nyúlik el a mély hang, vízesés a szobamérésben]
related: [zaj-zenges, lecsenges-ajanlas, gorbek-olvasasa, grafikon-tartomany]
checked: b7e9c07
---

**Röviden:** azt mutatja, hogyan halkulnak el a hangok a szobádban, miután a mérőhang elhallgatott.

## Mit látsz rajta?
Térbeli képet, amelyet **el is forgathatsz**. Balról jobbra a mélytől a magasig haladnak a hangok. A magasság a hangerő. A kép
szeletekből áll: hátul az első pillanat van, és minden közelebbi szelet egy kicsit későbbi.

Ahol a felület gyorsan lesüllyed, ott hamar elhal a hang. Ahol hosszú **gerinc** nyúlik feléd, az a hang sokáig zeng.

A [Szín](ui:csd.color) váltóval választod ki, mit jelentsen a szín: a hang erejét vagy az eltelt időt.

Ez nem ugyanaz, mint a Hangzás lap 3D vízesése. Az a zenédet mutatja élőben, ez pedig a szobádat, egy mérésből.

## Lépések
1. Az [Eszközök](ui:nav.tools) lapon nyomd meg a [Mérés megnyitása](ui:meas.cardOpen) gombot.
2. Felül válaszd a [Lecsengés](ui:meas.page.decay) oldalt, ott a [Vízesés](ui:meas.view.csd) nézetet.
3. Nyomd meg a [Tartomány](ui:chart.range) gombot, válaszd a [Mély (10–200 Hz)](ui:chart.range.bass) tartományt, és keresd a leghosszabb gerincet.
4. Vidd rá a kurzort: a program kiírja a frekvenciát, az időt és a szintet.

## A kép forgatása
- **Húzás az egérrel:** forgatás. **Görgő:** közelítés. **Shift + húzás:** eltolás.
- [Szemből](ui:wf3d.view.front): így indul a kép, és így a legkönnyebb olvasni.
- [Oldalról](ui:wf3d.view.side): jól látszik, melyik hang meddig tart.
- [Felülről](ui:wf3d.view.top): olyan, mint a spektrogram.
- [Alaphelyzet](ui:wf3d.home) vagy dupla kattintás: vissza az induló nézethez.
- **Billentyűvel:** a nyilak forgatnak, a + és a − közelít, a Home visszaállít.

A [Rajz](ui:wf3d.style) résznél eldöntheted, milyen legyen a felület: [Függönyök](ui:wf3d.style.curtains),
[Lágy felület](ui:wf3d.style.surface) vagy [Csak élek](ui:wf3d.style.lines).

A program megjegyzi, honnan nézted utoljára. A forgatás csak a képet változtatja, a mérést nem.

## Mire jó?
- Egy pillantással megmutatja, melyik mély hang zeng a legtovább.
- Segít megérteni, miért dübörög egy hang akkor is, ha a frekvenciamenet ott nem kiugró.
- Két mérés összehasonlítására, ha közben változtattál a szobán. Ilyenkor ugyanaz a tartomány legyen beállítva mindkettőnél.

## Mire nem jó?
- **Pontos leolvasásra.** Térbeli képen nehéz számot leolvasni, és az elöl álló szeletek takarhatják a hátsókat. Erre a [Spektrogram](ui:meas.view.spectrogram) és a
  [Frekvenciamenet](ui:meas.view.response) való.
- **A zaj felismerésére.** Az állandó zaj is hosszú gerincnek látszik. Ezt a [Zaj vagy zengés](ui:meas.view.noise) nézet választja szét.
- **Annak eldöntésére, jó-e a szobád.** Ahhoz az [Utózengési idők](ui:meas.view.acoustics) nézet ad számot.
- **A korrekció ellenőrzésére.** Az EQ hatását új méréssel látod.

## Gyakori hibák
- **Megijedsz a mély gerincektől.** A mély hang lakószobában rendszerint tovább szólhat, mint a magas.
- **Két képet eltérő skálával vagy más irányból nézve hasonlítasz össze.** Ugyanaz a szoba így egészen másnak látszik.

## Korlátok
- Mélyen a kép az időt csak elmosva tudja mutatni. A néhány század másodperces különbségeket ott ne vedd komolyan.
- A mérés zajszintje alatt már nem a szobát látod, hanem a háttérzajt.
- Ha a gépen nincs 3D gyorsítás, vagy a Hangzás lap vízesése 2D fokozaton van, álló kép látszik, szemből.
