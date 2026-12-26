---
id: szobarajz
title: "Szobarajz: a hangfalak helye és a mély hang"
lang: hu
group: meres
order: 7.5
platforms: [linux, pi, windows, macos]
keywords: [szobarajz, alaprajz, hangfalak helye, sarok, nyílás, átjáró, szimmetria, panel, hangelnyelő, visszaverődés, 3d, tetőtér, ferde mennyezet, l alakú szoba, bútor, elnyelés, kőzetgyapot, átjáró, ablak]
phrases: [hova tegyem a hangfalakat, sarokba tett hangfal, nyitott átjáró a falon, tetőtéri szoba, l alakú szoba, hova tegyek elnyelő panelt, milyen vastag panel kell, hová üljek a szobában, szoba méretei]
related: [elso-szobameres, eredmeny-oldal, gorbek-olvasasa, lecsenges-ajanlas]
checked: 2b20168
---

**Röviden:** megrajzolod a szobádat, és a program kiszámolja, hogyan szólhat a mély hang ott, ahol ülsz. Mikrofon nem kell
hozzá. **Ez tájékoztató számítás: nem helyettesíti a mérőmikrofonos mérést.**

## Mire jó?
A mély hang a falakról visszaverődik, és a szoba egyes pontjain erősebb, máshol gyengébb lesz. A rajzon elhúzhatod a
hangfalakat és a hallgatót, és azonnal látod, merre mozdul a görbe. Így kevesebbet kell bútort tologatni.

## Lépések
1. Az [Eszközök](ui:nav.tools) lapon nyomd meg a [Mérés megnyitása](ui:meas.cardOpen) gombot, és felül válaszd a
   [Szobarajz](ui:meas.page.plan) oldalt.
2. Add meg a szoba [Méretek](ui:roomplan.sizes) értékeit: szélesség, mélység, magasság.
3. Húzd a helyükre a hangfalakat és a hallgatót, vagy írd be a távolságokat a [Helyek (m)](ui:roomplan.places) táblázatba.
4. A görbe fölött válaszd ki, hogy a bal, a jobb vagy mindkét hangfal szóljon.
5. Próbálj ki más helyet, és hasonlítsd össze a görbét.

## Tetőtér, L alak, beugró
Ha a szobád nem téglalap, fent válaszd a [Bármilyen alak · 3D](ui:shape.modeShape) módot. Ez kísérleti.

- **Alak.** A [Felülnézet](ui:shape.viewPlan) lapon húzd a sarkokat. A kijelölt falon a + jel új sarkot tesz, a sarkot dupla
  kattintás veszi le. Kezdhetsz L alakkal is.
- **Szög és ív.** A falak bármilyen szögben állhatnak: húzd a sarkot, vagy írd be a szöget. Az
  [Ívelt fal](ui:shape.arc) négyzettel a fal körívvé válik; megadhatod a rádiuszát, és hogy kifelé vagy befelé ível.
- **Ferde mennyezet.** Jelölj ki egy falat, és kapcsold be a
  [Ferde mennyezet e fal fölött](ui:shape.slope) négyzetet. Megadhatod, milyen magas az alacsony rész és milyen széles a ferde.
  Bármelyik fal fölött lehet ferde rész, több fölött is.
- **3D.** A szobát húzással forgathatod, görgővel nagyíthatod. A hangfalat, a hallgatót és a bútort megfogva arrébb teheted.
- **Pontos hely.** A [Helyek (m)](ui:roomplan.places) kártyán beírhatod, milyen messze van a hangfal és a hallgató a két legközelebbi
  faltól és a padlótól. A falak sorszáma a felülnézeten látszik. A nyilakkal 5 cm-enként, a Shifttel együtt 1 cm-enként is léptethető.
- **Átjáró és ablak.** Jelölj ki egy egyenes falat, és nyomd meg az [Átjáró](ui:shape.addDoor) vagy az [Ablak](ui:shape.window) gombot. Az
  átjárón a hang kimegy; a mögötte lévő helyiséget a program nem ismeri.
- **Bútorok és anyagok.** A bútorok méretét, színét és a felületek anyagát is megadhatod. A legmélyebb hangokon a bútor keveset
  segít, ezért a mélyhang-görbe továbbra is üres szobával számol.
- **Mentés.** A kész szobát a [Mentés fájlba](ui:shape.save) gombbal elteheted, és bármikor újra megnyithatod.

A számítást a videokártya végzi, ha tudja; ha nem, a processzor, lassabban.

## Hol segíthet az elnyelés?
A 3D mellett válaszd az [Elnyelés](ui:shape.viewHeat) nézetet. A program több millió hangsugarat indít, és kiszámolja, melyik
falról, mennyezetrészről vagy padlórészről érkezik hozzád a legtöbb korai visszavert hang. Ez fél percig is eltarthat.

Első alkalommal megkérdezi, hány fok van a szobában: melegben gyorsabb a hang. Megadhatod °C-ban, °F-ban vagy kelvinben.

1. **Nézd a foltokat.** A pirosabb folt több hangot küld oda, ahol ülsz. A számozott lista erősség szerint sorolja a helyeket.
   A mozgó vonalak a hang útját mutatják lassítva: kék a [Közvetlen hang](ui:shape.direct), sárga a [Visszavert hang](ui:shape.reflected).
   A mozgást a [Szünet](ui:shape.pause) gomb állítja meg.
2. **Válassz egy számot,** és alatta látod, melyik anyag mennyivel gyengítheti az innen jövő hangot.
3. **Kattints egy anyagra,** és a program próbaképpen felteszi: újraszámolja a foltokat és azt, mennyi ideig cseng a szoba.
   Az [Előtte](ui:shape.before) – [Utána](ui:shape.after) csúszkával összevetheted a kettőt.
4. **Állíts össze saját panelt** a [Saját panel](ui:shape.own) részben: anyag, vastagság, légrés és sűrűség. A vastagabb panel és a
   nagyobb légrés mélyebb hangokra is hathat.

A program a helyeket és a hatást számolja ki; azt, hogy végül hova mi kerüljön, te döntöd el. Nagyjából 250 Hz alatt a
hang már nem sugárként terjed, ott a mélyhang-görbe és a szobamérés ad támpontot. Az anyagok értéke táblázatból vagy becslésből
való, a megvett panel ettől eltérhet.

## Sarokba állított hangfal
A [Hangfalak a sarokba](ui:roomplan.corners) gomb mindkét hangfalat az elülső sarkokhoz teszi. A sarok általában felerősíti
a legmélyebb hangokat. Ez lehet jó is, de dübörgést is okozhat: nézd meg a görbén, mielőtt átrendezed a szobát.

## Nyílás a falon
Ha az egyik falon ajtó nélküli átjáró van, vagy hiányzik egy falszakasz, nyomd meg a
[Nyílás hozzáadása](ui:roomplan.openingAdd) gombot. Add meg, melyik falon van, hol kezdődik, milyen széles és milyen magas.
A rajzon is tolhatod. Legfeljebb két nyílás adható meg.

A program úgy számol, mintha a nyíláson a hang kimenne, és nem jönne vissza. Ha csak az egyik oldalfalon van nyílás, a két
hangfal mélyhangja eltérhet; ezt a [Nem szimmetrikus](ui:roomplan.symOff) felirat alatt olvashatod.

## Hova kerülhetne panel?
A rajz fölött kapcsold be a [Panelhelyek](ui:roomplan.panels) kapcsolót. A program kiszámolja, a falak, a mennyezet és a
padló melyik pontjáról verődhet vissza először a hang a két hangfalból oda, ahol ülsz. Ezeken a helyeken segíthet a legtöbbet
egy hangelnyelő panel, a padlón egy szőnyeg.

- **Szín és sorszám.** A sáv színe azt mutatja, mennyire erős lehet a visszavert hang: erős, közepes vagy gyenge. A jobb oldali
  lista erősség szerint rendezi a helyeket.
- **A panel.** A rajz alatt kiválaszthatod az anyagát, a vastagságát és a légrést a fal előtt. A görbe azt mutatja, melyik
  hangból mennyit nyelhet el. A vastagabb panel és a légrés mélyebb hangokra is hathat.
- **Húzás.** A fotelt és a hangfalakat itt is húzhatod, és minden azonnal követi.
- **Vissza a méretekhez.** A szoba méretei, a nyílások és a mélyhang-görbe a kapcsoló kikapcsolása után ismét látszanak.

Ez is számítás, nem mérés. A bútort, a függönyt és a hangfal irányát nem ismeri. Az anyagoknál jellemző értékkel számol, nem egy
adott termék adatával, és kb. 120 Hz alatt az elnyelés csak becslés. A legmélyebb hangokon inkább sarokcsapda segíthet.
## Ha már mértél is
A számított görbére rákerül a mért görbe. A szintjét a program a számítotthoz igazítja, ezért az alakjukat vesd össze, ne a
magasságukat. A telefonos mérés nem kerül rá, mert a telefon a mély hangokat levághatja.

## Miért tér el a számítás a méréstől?
A program üres szobával számol, amelynek minden fala egyforma kemény. A te szobád más:

- **Bútor.** A kanapé, az ágy és a teli könyvespolc a mély hangból is elnyelhet. A program minden szobánál ugyanakkora elnyeléssel
  számol, ezért a kiugrások a valóságban magasabbak vagy laposabbak is lehetnek.
- **Ajtó, ablak, könnyű fal.** Ezek a mély hang egy részét átengedhetik. Az is számít, hogy méréskor nyitva volt-e az ajtó.
- **Ferde fal, beugró, gerenda.** Máshonnan verhetik vissza a hangot, így egy-egy kiugrás másik hangra kerülhet. A
  ferde falat és a beugrót a [Bármilyen alak · 3D](ui:shape.modeShape) módban megadhatod.
- **A hangfal iránya.** A számításban a hangfal minden irányba egyformán szól. A valódi a legmélyebb hangoknál közel ilyen,
  feljebb viszont egyre inkább előrefelé sugároz, ezért ott már számít, merre fordítod. A hangfalad saját
  hangját sem ismeri a program.
- **Pontatlan méret.** Tíz centi eltérés is elmozdíthatja a völgyeket.

Ha a kiugrások nagyjából ugyanazokon a hangokon vannak, a rajz jól írja le a szobádat. Ha nem, nézd át a méreteket, a helyeket
és a nyílásokat. Ha a kettő ellentmond egymásnak, a mérésnek higgy.

## Mire nem jó?
- **Nem mérés.** A görbe [Számított, nem mért](ui:roomplan.notMeasured). Korrekció nem készül belőle.
- **Nem keres neked helyet.** Csak azt számolja ki, amit letettél.
- **Csak a mély hangokra való,** 20 és 300 Hz között. A hangszínről és a térhatásról nem mond semmit.
- **A mélyhang-görbe nem ismeri a bútort** és a hangfalad saját hangját. Az elnyelés nézete a bútort igen, a hangfal irányát nem.

## Gyakori hibák
- **A görbét pontosan hiszed.** Az irányt mutatja meg, nem a dB-eket. A döntést méréssel ellenőrizd.
- **A mozdulat a másik hangfalat is viszi.** Ilyenkor be van jelölve
  [A két hangfal tükrösen mozogjon együtt](ui:roomplan.mirror). Vedd ki a jelölést, ha külön mozgatnád őket.
- **Túl közel tetted a hallgatót.** Hangfaltól legalább fél méter kell a számításhoz.
