---
id: mikrofon-kalibracio
title: "Mikrofon-kalibráció"
lang: hu
group: meres
order: 2
platforms: [linux, pi, windows, macos]
keywords: [mikrofon, kalibráció, 90 fok, cal, sorozatszám]
phrases: [mikrofonhoz kapott fájl, hova töltöm a mikrofon fájlját, hiányzik a kalibráció]
related: [melyik-mikrofon, elso-szobameres, telefon-mikrofon, gorbek-olvasasa]
checked: 8362dfa
---

**Röviden:** a kalibrációs fájl leírja a mikrofonod saját hibáit, a program pedig levonja őket a mérésből.

## Mire jó?
Egyetlen mikrofon sem teljesen pontos. Ha a tiéd a magas hangokat 3 dB-lel halkabban hallja, kalibráció nélkül a program azt
hiszi, hogy a hangfalad gyenge a magasban. A fájl ezt helyreteszi.

## Mikor használd?
Mindig, ha van a mikrofonodhoz ilyen fájl. A mérőmikrofonok gyártói a mikrofon sorozatszáma alapján adják, többnyire a
honlapjukon. Ha még nincs mikrofonod, lásd: Melyik mérőmikrofont válaszd?

## Lépések
1. Szerezd meg a gyártótól a fájlt. Ha több van, a **90°-osat** válaszd: a mérésnél a mikrofon felfelé néz.
2. Az [Eszközök](ui:nav.tools) lapon nyomd meg a [Mérés megnyitása](ui:meas.cardOpen) gombot, és indíts új mérést.
3. Az első lépésben válaszd ki a mikrofont.
4. A [Kalibráció ehhez a mikrofonhoz](ui:mcal.title) résznél nyomd meg a [Fájl feltöltése…](ui:mcal.upload) gombot. Az
   elfogadott végződések: .cal, .txt, .frd és .csv.
5. Ha a program kiír egy sorozatszámot, vesd össze a mikrofonon lévővel.

A fájlt elég egyszer betölteni. Legközelebb a program ugyanehhez a mikrofonhoz magától ezt használja, a telefonról indított
vezérlésnél is.

A telefon mikrofonjához a telefonos alkalmazásban is köthetsz kalibrációt. A telefonos mérés azonban kísérleti, és korrekció nem készül
belőle, lásd: Telefon mint mikrofon.

## Mit hallasz tőle?
Közvetlenül semmit. A javítás lesz pontosabb, főleg a magas hangoknál és a legmélyebb basszusnál.

## Gyakori hibák
- **0°-os fájl felfelé fordított mikrofonhoz.** A magas hangoknál téves eredményt ad.
- **Másik példány fájlja.** Két azonos típusú mikrofon is eltér, ezért számít a sorozatszám.
- **Mikrofont cseréltél.** Minden mikrofonhoz külön kell fájlt kötni. A [Kalibráció a tárból](ui:mcal.pick) listából a
  korábbit is kiválaszthatod.
- **Kalibráció váltása egy mérés közepén.** A régi és az új pontok átlaga így nem lesz megbízható. Kezdj új sorozatot.

## Korlátok
- Egy fájl legfeljebb 256 KB lehet, és 64 fér el a tárban.
- Ha nincs fájlod, akkor is mérhetsz. Ilyenkor az eredménynél nyomd meg a
  [Hangzást megőrző cél (ajánlott)](ui:rw.preserveRecBtn) gombot, mert az a hangszínt nem állítja be.
