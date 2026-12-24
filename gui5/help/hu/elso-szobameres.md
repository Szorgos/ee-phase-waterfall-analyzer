---
id: elso-szobameres
title: "Első szobamérés"
lang: hu
group: kezdo
order: 3
platforms: [linux, pi, windows, macos]
keywords: [szoba, mikrofon, kalibráció, basszus, hangfal, korrekció]
phrases: [dübörög a szobám, kong a basszus a szobában, szobához igazítás, hangfal beállítása a szobához, hogyan mérjek]
related: [melyik-mikrofon, korrekcio-beallitasai, telefon-mikrofon, brumm-zaj, profil-mentese]
checked: 8362dfa
---

**Röviden:** a program lejátszik egy mérőhangot, mikrofonnal felveszi, és megmutatja, mit tesz a szobád a hanggal.

## Mire jó?
A szoba egyes mély hangokat felerősít, másokat gyengít. Ezért düböröghet a basszus az egyik helyen, és tűnhet el a
másikon. A mérés ezt görbén mutatja meg, a program pedig javaslatot tesz a javításra.

## Mikor használd?
Hangfalhoz, ha nagyjából mindig ugyanott ülsz. Mérj újra, ha átrendezted a szobát, vagy elmozdult a hangfal.
Fejhallgatóhoz nem ez való.

## Mi kell hozzá?
- Mérőmikrofon, lehetőleg a saját **kalibrációs fájljával**. Ez a fájl a mikrofon saját hibáit írja le.
- Mikrofonállvány, csend, és körülbelül negyed óra.

Bluetooth-mikrofon nem használható. A laptop beépített mikrofonja csak tájékoztató képet ad.

## Lépések
1. Kapcsold ki a rendszer hangjavításait a mikrofonnál (zajcsökkentés, automatikus erősítés).
2. Tedd a mikrofont a hallgatási helyre, fülmagasságba, felfelé fordítva. Ehhez a 90°-os kalibrációs fájl kell.
3. Az [Eszközök](ui:nav.tools) lapon nyomd meg a [Mérés megnyitása](ui:meas.cardOpen) gombot, majd az
   [Első mérés indítása…](ui:meas.emptyStart) gombot.
4. **Első lépés:** válaszd ki a mikrofont, és töltsd be a kalibrációs fájlt. Utána [Tovább](ui:rw.navNext).
5. **Második lépés:** nyomd meg a [Teszthang indítása](ui:rw.levelStart) gombot. Halkról indulj, és addig emeld a
   hangerőt, amíg a program [jó szint](ui:rw.levelOk) feliratot mutat.
6. **Harmadik lépés:** nyomd meg a [Mérés indítása](ui:rw.startSweep) gombot, és maradj csendben. Először halk zajt és
   egy halk csippanást hallasz, majd a mélytől magasig futó hangot, a végén még egy halk csippanást.
7. Mérj még 2–4 ponton, a hallgatási hely körül kissé arrébb tett mikrofonnal.
8. Az eredménynél nézd meg a javaslatot, majd nyomd meg a [Korrekció alkalmazása](ui:room.applyBtn) gombot. Ha
   kalibrációs fájl nélkül mértél, előbb nyomd meg a [Hangzást megőrző cél (ajánlott)](ui:rw.preserveRecBtn) gombot: ez
   a kiugró csúcsokat és a két hangfal eltérését javítja, a hangszínt nem állítja be.
9. Hallgass ismert zenét, és váltogass az [Eredmény](ui:meas.page.result) oldalon, a grafikonok alatt az [Eredeti](ui:res.listen.original) és a [Korrigált](ui:res.listen.corrected) gombbal. Ha nem tetszik:
   [Visszavonás](ui:room.undoBtn).

Ha a mérőhang túl hangos, az [Azonnali leállítás](ui:rw.emergencyStop) gomb megállítja.

**Ha már mértél korábban:** a mérés megmarad, a program bezárása után is. Az [Új mérés…](ui:meas.new) gombnál a program
megkérdezi: [Hová kerüljön az új mérés?](ui:meas.appendLegend) Hozzáadhatod a meglévőkhöz, vagy indíthatsz
[Új mérési sorozat](ui:meas.appendNo)ot. A gomb mellett az is ott áll, hány pont törlődik. A régi pontok csak az új mérés
sikeres befejezésekor törlődnek. 30 napnál régebbi mérésre a program figyelmeztet.

A telefonos mérés **kísérleti**: az eredmény csak megnézhető, korrekció nem készül belőle, és a hozzá való telefonos
alkalmazás még nincs kiadva. Erről a Telefon mint mikrofon cikk szól.

## Mit hallasz tőle?
Jellemzően kevésbé dübörög a mély, és egyenletesebb a basszus. A különbség szobánként más. Lehet, hogy elsőre kevésnek
érzed a mélyet, mert a kiemeléshez szoktál.

## Gyakori hibák
- **Csak egy pontot mérsz.** Az csak arra az egy helyre igaz. Jobb a 3–5 pont.
- **Rossz kalibrációs fájl.** Felfelé fordított mikrofonhoz a 0°-os fájl hibás eredményt ad.
- **Eltűnt a saját EQ-beállításod.** A korrekció lecseréli a mostani hangszínbeállítást. Előbb mentsd el profilba.

## Korlátok
- A program főleg az 500 Hz alatti, vagyis a mély kiemeléseket vágja vissza. Emelni legfeljebb 3 dB-t emel, az 500 Hz
  fölötti részen pedig csak enyhén igazít. (A dB a hangerő-különbség mértéke; 3 dB már jól hallható.)
- Ha egy mély hang szinte eltűnik a szobában, azt nem lehet felerősítéssel pótolni. Ezen a hangfal vagy a hallgatási
  hely mozgatása segít.
- A két csippanásból a program észreveszi, ha a lejátszás megakadt, és kiigazítja a mikrofon és a hangkártya órájának kis
  eltérését. A néhány ezredmásodperces megakadást nem veszi észre. Ha a csippanás nem hallatszik (például csak
  mélysugárzó szól), a mérés ez az ellenőrzés nélkül megy tovább.
- A visszhangot nem szünteti meg; arra szőnyeg, függöny, bútor vagy hangelnyelő kell.
- A szobamérés kísérleti funkció: a javaslatot a füleddel is ellenőrizd.
