---
id: megjelenes-nyelv
title: "Megjelenés, nyelv és oldalsó panel"
lang: hu
group: beallitasok
order: 7
platforms: [linux, pi, windows, macos]
keywords: [téma, sötét, világos, nyelv, grafika, oldalsó panel, oldalsáv]
phrases: [sötét mód, angolra váltani, más színek, más nyelv, túl világos a képernyő, lassú animáció]
related: [terhelesjelzo, pi-kis-kijelzo, frissites-hibabejelentes]
checked: 15b7bf5
---

**Röviden:** itt állítod be a program színeit, nyelvét, és azt, mennyi mozgás legyen a képernyőn.

## Mire jó?
A hangot ezek nem változtatják meg. A programot viszont kényelmesebbé tehetik, és gyengébb gépen gyorsabbá is.

## Mikor használd?
Az első indításkor, vagy ha szaggat a kép, sötétben zavar a világos ablak, esetleg más nyelven használnád.

## Lépések
1. Nyisd meg a [Beállítások](ui:nav.settings) → [Általános](ui:dev.tabGeneral) lapot.
2. A [Téma](ui:ui5.themeFamily) listából válassz kinézetet. A legfelső sor a géped sötét vagy világos beállítását követi.
3. A [Nyelv](ui:ui5.language) listából válassz nyelvet.
4. Ha szaggat a kép, nyisd ki a [További beállítások](ui:set.more) részt, és a [Grafika](ui:pref.gfx) sorban válaszd az [Alacsony grafika](ui:pref.gfxLow) értéket.
5. Az [Oldalsó panel helye](ui:dock.title) sorban eldöntheted, hol legyen a beállításokat tartalmazó panel: jobbra, balra vagy alul.

## Más hasznos beállítás ugyanitt
Ezek a [További beállítások](ui:set.more) részben vannak.

- [Ablak bezárásakor:](ui:close.setting) – az ablak bezárásakor leálljon-e a program, vagy szóljon tovább a háttérben.
- [Szintcsík a lejátszósávban](ui:pref.playerLevelMeter) – kis kivezérlésmérő a lenti sávban.
- [Gombstílus](ui:pref.btnStyle) – a gombok fémesek vagy simák legyenek.

## Gyakori hibák
- **Bezártad az ablakot, és elhallgatott az EQ.** A teljes bezárás leállítja a programot. Válaszd a háttérben futást.
- **Nem mozognak az animációk.** A program a rendszer beállítását követi. Ha a gépeden csökkentett mozgás van beállítva, itt
  is az lesz.
- **Alul van a panel, de az ablak keskeny.** Ilyenkor a panel fiókként nyílik, bárhova is tetted.

## Korlátok
- Néhány nyelven egy-egy újabb felirat még angolul jelenhet meg.
- A kinézet a gépen lévő ablakra vonatkozik. A telefonos alkalmazásnak saját beállítása van.
