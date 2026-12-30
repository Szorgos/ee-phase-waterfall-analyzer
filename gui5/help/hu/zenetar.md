---
id: zenetar
title: "A zenetár: albumok, mappák, sor"
lang: hu
group: zene
order: 1
platforms: [linux, pi, windows, macos]
keywords: [zenetár, album, mappa, sor, NAS, újrabejárás]
phrases: [nem látszik az új album, hiányoznak számok, keresés az albumok között, rossz sorrendben vannak az albumok]
related: [zenelejatszas, listak-okos-listak, most-szol-jelut]
checked: 15b7bf5
---

**Röviden:** itt találod a saját zenéidet albumok és mappák szerint, és itt rakod össze, mi szóljon egymás után.

## Mire jó?
A program végignézi a megadott mappákat, és a fájlokba írt adatok (előadó, album, cím) alapján rendezi őket. A fájlokat nem
mozgatja és nem írja át.

## Mikor használd?
Ha a zenéid fájlként vannak meg a gépen, külső lemezen vagy hálózati tárolón.

## A lapok
- [Albumok](ui:lib.albums) – borítókkal. Ezzel a legkönnyebb böngészni.
- [Mappák](ui:lib.folders) – ahogy a lemezen vannak. Akkor jó, ha a fájlok adatai hiányosak. Kattints egy mappára, és
  megnyílik; jobbra látod a nevét és azt, hogy hol jársz. A [Vissza](ui:lib.back) gomb egy szinttel feljebb visz.
- [Filmek](ui:lib.filmsTitle) – a mappáidban lévő filmek és sorozatok. Csak akkor látszik, ha a géped tud filmet lejátszani.
- [Listák](ui:lib.lists) – a saját listáid. Fent az okos listák állnak, alattuk a tieid. Amelyikre kattintasz, az jobbra
  megnyílik.
- [Sor](ui:lib.queue) – a most következő számok. A lista fölött egy szalag mutatja az egész sort.
- [Rádió](ui:lib.radio) – internetes adók, állomásonként egy csempén.

## Lépések
1. Nyisd meg a [Zenetár](ui:view.library) lapot.
2. Kattints egy albumra. Mellette megjelennek a számai. A [Lejátszás](ui:lib.play) gomb elindítja, és lecseréli a mostani sort.
3. Ha a mostani zenét nem akarod megszakítani, az [A sor végére](ui:lib.playLast) gombot nyomd meg. Alatta a
   [Következőként](ui:lib.playNext) gomb is ott van: azzal a mostani szám után jön.
4. A [Sor](ui:lib.queue) lapon átrendezheted vagy kiürítheted a sort. A rendező gombok akkor jelennek meg, amikor az
   egérrel egy számra mutatsz, vagy billentyűzettel rálépsz.
5. Ha tetszik az összeállítás, nyomd meg a [Mentés listaként](ui:lib.saveAsList) gombot.

Új mappát a [Zene- és filmmappák](ui:lib.roots) ablakban adhatsz hozzá.

## Hálózati mappa
1. Nyisd meg a [Zene- és filmmappák](ui:lib.roots) ablakot, és nyomd meg a [Hálózati mappa…](ui:library.btnNetwork) gombot.
2. **Windowson:** írd be a megosztott mappa útját, például `\\GÉPNÉV\Mappa`. Előbb nyisd meg a Fájlkezelőben, hogy a
   Windows megjegyezze a belépést.
3. **Linuxon és macOS-en:** előbb csatlakoztasd a hálózati tárolót a rendszerben, majd add meg a csatolt mappa útját
   (`/run/media/…`, `/mnt/…`, illetve `/Volumes/…`).
4. Nyomd meg a [Hozzáadás](ui:library.btnAdd), majd a [Mentés](ui:library.btnSave) gombot.

## Menü és több elem egyszerre
- **Menü:** kattints jobb gombbal egy mappára, albumra, számra vagy filmre. Ugyanez nyílik a három pontos gombról és a
  billentyűzet menügombjáról is.
- **Kijelölés:** Ctrl + kattintás egyenként jelöl, Shift + kattintás egy egész szakaszt. A kijelölt elemeket alul egy sáv
  indítja el, teszi a sorba vagy adja listához. Az Esc kilép.

## Filmek
- **[Polcok](ui:lib.viewShelves):** elöl a félbehagyott filmek, utánuk a sorozatok és a többi film. Sorozatra kattintva
  megnyílnak a részei, és onnan folytathatod, ahol tartasz.
- **[Lista](ui:lib.viewList):** balra minden film és sorozat, jobbra a kiválasztott, nagy képpel.
- **[Mappák szerint](ui:lib.viewFolders):** ahogy a lemezen vannak.
- **Hol tartasz:** a végignézett filmet a program magától megjegyzi. Ha máshol már láttál valamit, a menüjében válaszd a
  [Megnézettnek jelölés](ui:lib.markWatched) pontot; a [Még nem láttam](ui:lib.markUnwatched) leveszi a jelölést. Egész
  sorozatra is használhatod.
- A sorozatokat a program a fájlnevekből ismeri fel, például: S01E02 vagy 2. rész.

## Mit hallasz tőle?
A zenéidet, sorban. Egy albumon belül a számok szünet nélkül követik egymást, ha azonos a mintavételük.

## Gyakori hibák
- **Nem látszik az új album.** A [Zene- és filmmappák](ui:lib.roots) ablakban nyomd meg az [Újrabejárás](ui:library.btnRescan)
  gombot.
- **Egy album több darabban jelenik meg.** Eltér a fájlokban az album vagy az előadó neve. Egy címkeszerkesztő programmal
  javíthatod.
- **Egy sorozat részei külön filmként látszanak.** A fájlnevekben nincs felismerhető sorszám. Nevezd át őket egyformán, például:
  Cím S01E02.
- **Hiányzik néhány szám.** A sérült vagy nem olvasható fájlokat a program kihagyja, és kiírja, hány ilyen volt.

## Korlátok
- A hálózati tárolót (NAS) előbb a rendszerben kell csatlakoztatni.
- Ha nem adsz meg mappát, a program a rendszer Zene mappáját nézi.
- A zenetár azé a gépé, amelyiken az Aqulify fut. Telefonról is ezt látod.
