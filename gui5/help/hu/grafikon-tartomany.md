---
id: grafikon-tartomany
title: "A mérési grafikon tartományának beállítása"
lang: hu
group: meres
order: 1.9
platforms: [linux, pi, windows, macos]
keywords: [tartomány, grafikon, skála, nagyítás, tengely, mérés]
phrases: [csak a mély részt akarom látni, a grafikon skálájának átállítása, 10 Hz-től 200 Hz-ig nézném, kilóg a mérés a képből]
related: [gorbek-olvasasa, zaj-zenges, meres-vizeses, grafikon-kezelese]
checked: b7e9c07
---

**Röviden:** a [Tartomány](ui:chart.range) gombbal te mondod meg, mettől meddig mutassa a grafikon a frekvenciát, a szintet és az időt.

## Mire jó?
Ha csak a mély részre vagy kíváncsi, a teljes kép kicsi hozzá. Két mérés összehasonlításához is jó, ha pontosan ugyanaz a
skála látszik.

## Lépések
1. Az [Eszközök](ui:nav.tools) lapon nyomd meg a [Mérés megnyitása](ui:meas.cardOpen) gombot, és válassz egy grafikont.
2. Nyomd meg fölötte a [Tartomány](ui:chart.range) gombot.
3. Írd be a [Legkisebb](ui:chart.range.min) és a [Legnagyobb](ui:chart.range.max) értéket. A kép azonnal követi.

Csak azok a mezők jelennek meg, amelyeknek az adott grafikonon van értelmük. Idő például csak ott van, ahol a grafikon időt
is mutat.

## Gyorsgombok
- [Mély (10–200 Hz)](ui:chart.range.bass): a szoba zengéseinek tartománya.
- [Teljes (20 Hz – 20 kHz)](ui:chart.range.full): a teljes hallható tartomány.
- [Igazítás a méréshez](ui:chart.range.fit): a kép a látható görbékhez igazodik.
- [Alaphelyzet](ui:chart.range.reset): visszaáll az eredeti tartomány.

A Mély és a Teljes gomb csak a teljes hangtartományt mutató grafikonokon van ott.

## Az egér is ugyanezt állítja
A lapos grafikonokon a görgővel nagyíthatsz is. A program ugyanazt a tartományt változtatja, ezért a mezők mindig azt mutatják, amit látsz. Ha a
görgő nem nagyít, tartsd közben lenyomva a Ctrl billentyűt. Nagyítva az egérrel el is húzhatod a képet. A dupla kattintás visszaadja a teljes nézetet. A térbeli vízesésen a görgő a nézőpontot közelíti, nem a tartományt állítja.

## Mit jegyez meg a program?
- Amit a [Tartomány](ui:chart.range) ablakban állítasz be, az megmarad, minden grafikonnál külön. A puszta görgős nagyítás a program
  bezárásáig szól.
- Az [Előtte](ui:res.before) és az [Utána (számított)](ui:res.after) grafikon tartománya közös, hogy össze tudd vetni őket.
- A beállított tartomány a képre, a táblázatra és az exportra is érvényes.

## Mit hallasz tőle?
Semmit. Csak a kép változik, a mérés és a korrekció nem.

## Gyakori hibák
- **Eltűnt a görbe.** Olyan tartományt állítottál be, ahol nincs adat. Nyomd meg az [Alaphelyzet](ui:chart.range.reset) gombot.
- **A mező hibát jelez.** A legkisebb érték nem lehet nagyobb a legnagyobbnál, és a kettő nem lehet túl közel egymáshoz. Amíg
  hibás a szám, a grafikon nem változik.
- **Laposnak látod a görbét.** Nagyon tág a szint tartománya. Szűkebb skálán ugyanaz a görbe jóval hullámosabbnak látszik.

## Korlátok
- A fázis grafikonján a függőleges tengely nem állítható.
- 20 Hz alatt a kép látszik ugyan, de a mérőhang nem ér le odáig, ezért az a rész nem megbízható.
