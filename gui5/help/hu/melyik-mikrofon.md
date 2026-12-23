---
id: melyik-mikrofon
title: "Melyik mérőmikrofont válaszd?"
lang: hu
group: meres
order: 10
platforms: [linux, pi, windows, macos]
keywords: [mérőmikrofon, UMIK-1, UMIK-2, iMM-6, iMM-6C, UMM-6, sorozatszám, vásárlás]
phrases: [milyen mikrofont vegyek, mérőmikrofon ajánlás, melyik mikrofon jó méréshez, nincs mérőmikrofonom, USB mikrofon szobaméréshez]
related: [mikrofon-kalibracio, elso-szobameres, telefon-mikrofon]
checked: 7cfeec7
---

**Röviden:** olyan mérőmikrofont vegyél, amelyhez a gyártó a te példányodhoz, a sorozatszáma alapján ad kalibrációs fájlt.

## Miért a sorozatszám a lényeg?
Két azonos típusú mikrofon sem egyforma. A **kalibrációs fájl** a mikrofon saját hibáit írja le, és a program ezeket levonja
a mérésből. Ha a fájl csak a típusra általában szól, a te példányod eltérését nem ismeri.

## Néhány példa
| Típus | Csatlakozás | Kinek való? |
| --- | --- | --- |
| miniDSP UMIK-1 | USB | Számítógéphez. 48 kHz-en mér, és 0°-os meg 90°-os fájl is van hozzá. |
| miniDSP UMIK-2 | USB | Számítógéphez, ha 48 kHz-nél nagyobb mintavétel is kell. Ehhez is van 0°-os és 90°-os fájl. |
| Dayton Audio UMM-6 | USB (a kábel jár hozzá) | Számítógéphez. |
| Dayton Audio iMM-6C | USB-C | Olyan géphez, amelyen van USB-C csatlakozó. Kicsi, könnyen szállítható. |
| Dayton Audio iMM-6 | 3,5 mm-es, négypólusú jack | Olyan géphez, amelyen közös fejhallgató- és mikrofoncsatlakozó (headset-bemenet) van. |

Mindegyikhez a sorozatszám alapján jár kalibrációs fájl a gyártó honlapján. Az iMM-6C-hez a gyártó letöltőoldalán az
iMM-6 típust kell kiválasztani.

Ezek csak példák. Más mérőmikrofon is jó, ha a gyártó példányonként kalibrálja.

## Merre nézzen a mikrofon?
- **90°-os fájl:** a mikrofon felfelé, a plafon felé nézzen. Ha van ilyen fájlod, ezt használd.
- **0°-os fájl:** a mikrofon a hangfalak felé nézzen.
- **Nem tudod, melyik a tiéd?** A Dayton Audio termékoldalai és leírásai nem írják meg, melyik irányhoz készült a fájl.
  Kérdezd meg a gyártót, mielőtt a magas hangokat a mérés alapján javítanád.

Az irány főleg a magas hangoknál számít. A fájl és a mikrofon állása mindig egyezzen.

## Számítógéphez vagy telefonhoz?
Korrekcióhoz a géphez csatlakoztasd a mikrofont. A telefonos mérés kísérleti: az eredményt csak megnézheted, korrekció nem
készül belőle. Egyes telefonok az USB-s mikrofon mély hangjait is levágják.

## Lépések, ha megvan a mikrofon
1. Írd fel a sorozatszámát, és töltsd le hozzá a fájlt a gyártó honlapjáról.
2. Csatlakoztasd a géphez, és az [Eszközök](ui:nav.tools) lapon nyomd meg a [Mérés megnyitása](ui:meas.cardOpen) gombot.
3. Indíts új mérést. Az első lépésben válaszd ki a mikrofont, és töltsd be a fájlt.

## Gyakori hibák
- **Sima beszédmikrofont veszel.** Az a hangot szándékosan színezi, és nincs hozzá kalibrációs fájl.
- **Másik példány fájlját töltöd be.** Nézd meg, hogy egyezik-e a sorozatszám.
- **A jackes mikrofont fejhallgató-kimenetbe dugod.** Ha a csatlakozó mikrofont nem kezel, a program nem kap hangot.
- **Bluetooth-mikrofont választasz.** Méréshez nem használható.
