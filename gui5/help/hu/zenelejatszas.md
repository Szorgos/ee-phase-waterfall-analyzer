---
id: zenelejatszas
title: "Zenelejátszás a saját mappáidból"
lang: hu
group: kezdo
order: 4
platforms: [linux, pi, windows, macos]
keywords: [zenetár, mappa, album, NAS, FLAC, MP3, lejátszási sor]
phrases: [hol adom hozzá a zenéimet, saját zenéim lejátszása, mappa hozzáadása, mp3 lejátszás, külső merevlemez zenéi]
related: [internetradio, nem-szol-semmi, mashogy-szol]
checked: 15b7bf5
---

**Röviden:** add meg, hol vannak a zenéid, és a program albumokba rendezve játssza le őket.

## Mire jó?
Az Aqulify-nak saját lejátszója van. Nem kell hozzá másik program, és a hangszínbeállításaid ezen is működnek.

## Mikor használd?
Ha a zenéid fájlként vannak meg a gépen, külső lemezen vagy hálózati tárolón. Ha böngészőből vagy zenei alkalmazásból
hallgatsz, erre nincs szükséged: azoknak a hangját a program külön lépés nélkül is átveszi.

## Lépések
1. Nyisd meg a [Zenetár](ui:view.library) lapot, és nyomd meg a [Zene- és filmmappák](ui:lib.roots) gombot.
2. Nyomd meg a [Mappa ezen a gépen…](ui:library.btnBrowseFolder) gombot, és válaszd ki a mappát. Ha ez a gomb nem látszik,
   használd a [Mappa a lejátszó gépen…](ui:library.browseBtn) gombot.
3. Nyomd meg a [Mentés](ui:library.btnSave) gombot. A program végignézi a mappát; nagy gyűjteménynél ez eltart egy ideig.
4. Az [Albumok](ui:lib.albums) fülön kattints egy albumra, majd mellette a [Lejátszás](ui:lib.play) gombra.
   Ha inkább mappák szerint keresel, a [Mappák](ui:lib.folders) fület válaszd.
5. A zenét az ablak alján lévő sávban állíthatod meg, léptetheted és hangosíthatod.

Ha egy album után mást is hallgatnál, kattints a következőre, és nyomd meg az [A sor végére](ui:lib.playLast) gombot. A **sor** a most
következő számok listája.

## Mit hallasz tőle?
A saját zenéidet, a bekapcsolt hangbeállításokkal együtt.

## Gyakori hibák
- **Üres a zenetár.** Ha nem adtál meg mappát, a program a rendszer Zene mappáját nézi. Ha máshol tárolod a zenét, add hozzá.
- **Új albumot másoltál be, és nem látszik.** A [Zene- és filmmappák](ui:lib.roots) ablakban nyomd meg az
  [Újrabejárás](ui:library.btnRescan) gombot.
- **macOS-en nem olvasható a mappa.** Engedélyezd itt: Rendszerbeállítások → Adatvédelem és biztonság → Fájlok és mappák.
- **A hálózati tároló (NAS) nem látszik.** Előbb a rendszerben kell csatlakoztatni. Windowson hálózati meghajtóként,
  Linuxon és Raspberry Pi-n a rendszer fájlkezelésében felcsatolva.
- **Elalszik a külső lemez, vagy lassú a hálózat, és megakad a zene.** Kapcsold be a
  [Beállítások](ui:nav.settings) → [Lejátszó](ui:dev.tabPlayer) lapon a
  [Szám betöltése a memóriába](ui:ao.preload) lehetőséget (a [További beállítások](ui:set.more) alatt). A szóló szám
  lejátszás közben a memóriába töltődik, utána a sor következő száma is. A kettő együtt legfeljebb a gép memóriájának
  nyolcadát, de legfeljebb 2 GB-ot foglal. Ami nem fér be, az az eredeti helyéről szól.

## Korlátok
- Lejátszható formátumok: FLAC, WAV, AIFF, ALAC, MP3, AAC, Ogg Vorbis, Opus, WavPack és DSD.
- Másolásvédett, bolti letöltésű fájlt nem játszik le.
