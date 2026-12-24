---
id: lecsenges-ajanlas
title: "Mennyi lecsengés a jó?"
lang: hu
group: meres
order: 1.8
platforms: [linux, pi, windows, macos]
keywords: [lecsengés, utózengés, visszhang, ajánlott, száraz, stúdió]
phrases: [visszhangos a szobám, túl süket a szoba, mennyi utózengés kell zenéhez, jó-e a szobám akusztikája, kell-e szőnyeg vagy függöny]
related: [zaj-zenges, meres-vizeses, gorbek-olvasasa, szobarajz]
checked: b7e9c07
---

**Röviden:** otthoni zenehallgatáshoz 0,2 és 0,5 másodperc közötti lecsengés a jó kiindulás. Ez **ajánlás, nem szabály**: ha
neked máshogy tetszik, az sem hiba.

## Mi az a lecsengés?
Ennyi ideig marad a hang a szobában, miután a zene elhallgatott. Pontosabban: ennyi idő alatt halkul 60 dB-t. A program a
200 Hz és 4 kHz közötti hangok átlagát nézi.

## Hol látod?
1. Az [Eszközök](ui:nav.tools) lapon nyomd meg a [Mérés megnyitása](ui:meas.cardOpen) gombot, és felül válaszd a
   [Lecsengés](ui:meas.page.decay) oldalt.
2. Nyisd meg az [Utózengési idők](ui:meas.view.acoustics) nézetet.
3. Válassz viszonyítást: [Otthoni zenehallgatás](ui:decay.home) vagy [Stúdió (EBU / ITU)](ui:decay.studio).
4. Nézd meg, hol fut a mért görbe az [ajánlott sáv](ui:decay.band) területéhez képest, és olvasd el alatta a mondatot.

A stúdió viszonyításhoz a szoba térfogata is kell. A program a [Szobarajz](ui:meas.page.plan) méreteiből számolja, vagy
beírhatod a [A szoba térfogata (m³)](ui:decay.volume) mezőbe.

## A négy fokozat
| Átlagos lecsengés | Mit jelent? |
| --- | --- |
| 0,2 s alatt | Nagyon száraz. A zene élettelennek hathat. |
| 0,2–0,4 s | Kellemes. A stúdiókra ajánlott tartományban van. |
| 0,4–0,5 s | Otthonra jó, kicsit élénk. |
| 0,5 s fölött | Visszhangos. Szőnyeg, függöny, könyvespolc vagy hangelnyelő sokat segíthet. |

## Miért nem jó a túl néma szoba?
A visszaverődések egy része a zenéhez tartozik: ettől szólhat térben és élőn. Ha mindet elnyeled, a hang közel jöhet, és szárazzá válhat. Ráadásul a vékony hangelnyelő
főleg a magas hangokat foghatja meg. A mély közben tovább zenghet, így a hang tompa és dübörgő is lehet egyszerre.

## Miért más a mély?
Kis szobában 200 Hz alatt nem az egész szoba cseng le egyenletesen, hanem egy-egy hang zeng külön. Az átlag erről nem mond
semmit, ezért a program ott hangonként néz.

Minél mélyebb egy hang, annál tovább szólhat, mielőtt zavarna. Kutatási adat szerint zenénél ez a határ 63 Hz-en kb. 0,5 s,
250 Hz-en kb. 0,12 s lehet. A program ezt nem ellenőrzi. A [Zaj vagy zengés](ui:meas.view.noise) nézet viszont megmutatja, melyik mély
hang mennyi idő alatt hal el, így te is összevetheted.

## Ha hosszú a lecsengés
- Közép- és magas hangokra a puha, nagy felületek hathatnak: szőnyeg, függöny, kárpitozott bútor, könyvespolc.
- Mély hangokra inkább vastag hangelnyelő segíthet.
- Az EQ a szoba visszhangját nem rövidíti meg. Mély zengésnél a felerősödött hang visszavétele segíthet.

## Honnan vannak a számok?
- **EBU Tech 3276** (1998): stúdiókra 0,2–0,4 s. Nagyobb szobához hosszabb idő tartozik, például 100 m³-hez 0,25 s.
- **ITU-R BS.1116-3** (2015): meghallgatási próbák szobáira ugyanez a képlet.
- **F. Toole**, Acoustics Today (2013): otthoni szobára legfeljebb kb. 0,5 s, hogy a beszéd érthető maradjon.
- **Fazenda, Stephenson és Goldberg**, Journal of the Acoustical Society of America (2015): mennyi ideig zenghet egy mély
  hang, mielőtt meghalljuk.

## Gyakori hibák
- **A számot hajszolod.** 0,35 és 0,45 s között kicsi a különbség. Előbb a kiugró hangokat keresd.
- **Üres szobában mérsz.** Úgy mérj, ahogy hallgatni szoktál: berendezve, csukott ajtóval.

## Korlátok
- Zajos mérésből nem mindig számolható lecsengés. Ilyenkor a program nem mond ítéletet.
- Az ajánlás hangfalas hallgatásra szól. Fejhallgatónál a szobád nem számít.
