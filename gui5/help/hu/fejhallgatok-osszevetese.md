---
id: fejhallgatok-osszevetese
title: "Fejhallgatók összevetése"
lang: hu
group: eszkozok
order: 2
platforms: [linux, pi, windows, macos]
keywords: [összehasonlítás, fejhallgató, fülhallgató, mérés, vásárlás]
phrases: [melyik fejhallgatót vegyem, két fülest összehasonlítanék, miben más a két fejhallgató]
related: [kesz-profil-fejhallgatohoz, celgorbe-illesztes]
checked: 15b7bf5
---

**Röviden:** legfeljebb három fejhallgató mért görbéjét rajzolja egymásra, hogy lásd, miben térnek el.

## Mire jó?
Leírásból nehéz elképzelni, mit jelent a „meleg” vagy az „éles” hang. A görbéken látszik, melyik ad több mélyet, és melyiknek
kiugró a magasa.

## Mikor használd?
Vásárlás előtt, vagy ha érteni szeretnéd, miért szól másképp a két fejhallgatód.

## Lépések
1. Az [Eszközök](ui:nav.tools) lapon, a [Fejhallgatók összevetése](ui:hpc.cardTitle) résznél nyomd meg az
   [Összevetés megnyitása](ui:hpc.cardOpen) gombot.
2. A [Modell-katalógus](ui:hpc.catalogTitle) részben keress rá az első típusra, és kattints rá.
3. Add hozzá a másodikat, és ha akarod, a harmadikat.
4. Nézd meg a görbéket. Balra a mély, jobbra a magas. A sáv a célt mutatja, vagyis a kiegyensúlyozott hangot.
5. A [Javítás számolása](ui:hpc.computeFit) gombbal megnézheted, mennyire javítható EQ-val egy-egy típus.

Az [Aktív EQ](ui:hpc.activeEqBtn) gomb a mostani EQ-beállításodat rajzolja rá a görbére. Csak annál a fejhallgatónál
látszik, amelyikhez az [Igazítás saját célhoz](ui:hpc.fitBtn) gombbal készítettél profilt.

## Mit hallasz tőle?
Semmit, ez csak rajz. A mostani hangod nem változik.

## Gyakori hibák
- **Eltérő mérőfejjel mért görbéket vetsz össze.** A mérőfej egy műfül. Más műfüllel ugyanaz a fejhallgató is más görbét
  ad. A listában a típus neve alatt látod, ki mérte, és sokszor a mérőfejet is. Válassz egyformát; a keresőbe a mérő
  nevét is beírhatod.
- **Apró fogakból vonsz le következtetést.** 8 kHz fölött a görbe a felhelyezéstől is sokat változik.
- **Fejhallgatót mérsz össze fülhallgatóval.** Más a céljuk, ezért a két görbe közvetlenül nem hasonlítható.

## Korlátok
- A görbe a hangszínt mutatja. A kényelmet, a térérzetet és a hangerőt nem.
- A méréseket mások készítették, egy-egy darabon. A program letölti őket, ezért internet kell hozzá.
- Saját mérést a [Saját fájl…](ui:hpc.uploadOwn) gombbal tölthetsz be, .txt vagy .csv fájlból.
