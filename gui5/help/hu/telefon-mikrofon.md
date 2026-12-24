---
id: telefon-mikrofon
title: "Telefon mint mikrofon"
lang: hu
group: meres
order: 9
platforms: [linux, pi, windows, macos]
keywords: [telefon, mikrofon, mérés, útvonal-próba, kalibráció, Android]
phrases: [mérés telefonnal, a mobilom legyen a mikrofon, nincs mérőmikrofonom]
related: [elso-szobameres, mikrofon-kalibracio, vezerles-telefonrol]
checked: 8362dfa
---

**Röviden:** a telefonos mérés **kísérleti**. Az eredményt csak megnézheted: korrekció nem készül belőle. A hozzá való
telefonos alkalmazás még nincs kiadva.

## Mire jó?
Nem kell hosszú kábelt húzni: a telefont a hallgatási helyre teszed, a felvétel Wi-Fi-n a géphez jut.

A telefon a mély és a magas hangokat levághatja, és ezt a próba nem mutatja ki. Ezért a program telefonos mérésből nem
javasol szűrőket. A gépen a [Telefonos mérőmikrofon](ui:rmic.title) felirat mellett ezért áll ott:
[Kísérleti](ui:rmic.experimental).

## Mikor használd?
Ha csak tájékozódni szeretnél, milyen a görbe. Korrekcióhoz a géphez csatlakoztatott mikrofonnal mérj.

## Mi kell hozzá?
- Android 10 vagy újabb telefon, a gépedhez párosítva.
- Rendszergazdai jog a telefonnak (a gépen állítod be a [Telefonos távirányító](ui:remote.title) résznél).
- Wi-Fi-kapcsolat. A telefon mikrofonengedélye.
- Ha van, kalibrációs fájl.

## Lépések
1. A telefonos alkalmazásban nyisd meg a [Mérőmikrofon és kalibráció](ui:ph.mic.open) képernyőt.
2. Válaszd ki a mikrofont; ha van kalibrációs fájlod, a [Kalibráció…](ui:ph.mic.chooseCal) gombbal add hozzá.
3. Nyomd meg az [Élesítés 10 percre](ui:ph.mic.arm) gombot.
4. A gépen a szobamérés 1. lépésénél a [Telefonos mérőmikrofon](ui:rmic.title) résznél nyomd meg a
   [Próba most](ui:rmic.testNow) gombot (kb. 25 másodperc, a kimeneten zaj szól). Ne mozgasd a telefont.
5. Ha az út igazolt, tedd a telefont a hallgatási helyre, és indítsd el a mérést a gépen vagy a telefonon a
   [Mérés indítása](ui:ph.mic.measureStart) gombbal.

Az eredményt a gép Mérés nézetében nézheted meg. Korrigált görbe és javasolt szűrő nincs, a
[Korrekció alkalmazása](ui:room.applyBtn) gomb nem nyomható meg.

## Mit hallasz tőle?
Mérés közben a gép mérőjelet játszik le a hangfalakon.

## Gyakori hibák
- **Nem indítasz útvonal-próbát.** Telefonnal mérni csak igazolt útvonalon lehet.
- **Bluetooth-mikrofon.** Nem használható, mert a hangot tömöríti.
- **A próba tilt.** Ez azt jelenti, hogy a telefon módosítja a felvételt, vagy zaj, hangerő vagy óraeltérés zavarta meg.
  Ismételd meg.

## Korlátok
- Telefonos mérésből nem készül korrekció, finomítás, basszus-javaslat és mélyvágás-javaslat, és a fázissimítás sem
  kapcsolható be.
- Ha a sorozatban géphez csatlakoztatott mikrofonnal mért pont is van, töröld a telefonos pontokat: a korrekció újra
  elérhető lesz.
- Az „Ajánlott” jelzés csak a telefonos mikrofonok közötti választásra szól.
- Beépített mikrofonhoz általában nincs kalibrációs fájl, ezért az eredmény pontatlanabb.
- A felvétel a helyi hálózaton titkosítatlanul megy a géphez.
- A próba nem minden hangfeldolgozást talál meg.
- A felvétel nem kerül fájlba.
