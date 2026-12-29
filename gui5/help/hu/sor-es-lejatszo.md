---
id: sor-es-lejatszo
title: "Sor és lejátszó"
lang: hu
group: zene
order: 3
platforms: [linux, pi, windows, macos]
keywords: [lejátszási sor, keverés, ismétlés, lista, szünetmentes, ReplayGain]
phrases: [véletlenszerű lejátszás, ismétlés, következő szám, szünet a számok között, mi jön ezután]
related: [zenelejatszas, zenetar, listak-okos-listak]
checked: cad1727
---

**Röviden:** a lejátszási sor mutatja, mi szól most, és mi jön utána.

## Mire jó?
Sorba rakhatod a számokat, megváltoztathatod a sorrendet, keverhetsz és ismételhetsz. A sor a programban van, ezért a
telefonról ugyanazt látod, mint a gépen.

## Mikor használd?
Ha nem egyetlen albumot hallgatsz végig, hanem te döntöd el, mi következzen.

## Lépések
1. A [Zenetár](ui:view.library) lapon egy számnál vagy albumnál válaszd: [Következőként](ui:lib.playNext) vagy
   [A sor végére](ui:lib.playLast).
2. A lejátszósávon a [Lejátszási sor](ui:np.queue) gombbal nyisd meg a sort.
3. Kattints egy számra, ha oda ugranál.
4. A [Feljebb](ui:lib.moveUp) és [Lejjebb](ui:lib.moveDown) gombbal rendezd, az [Eltávolítás](ui:lib.remove) gombbal
   vedd ki. A Zenetár [Sor](ui:lib.queue) részén ezek akkor jelennek meg, amikor az egérrel egy számra mutatsz, vagy
   billentyűzettel rálépsz.
5. A [Keverés](ui:np.shuffle) és az ismétlés gombjával választhatsz: ki, az egész sor, vagy ez a szám.
6. Ha megtartanád: a Zenetár [Sor](ui:lib.queue) részén [Mentés listaként](ui:lib.saveAsList).

A Zenetár [Sor](ui:lib.queue) részén a lista fölött egy szalag mutatja az egész sort. Minden szám egy darab, a hosszabb
szám szélesebb. Ami már elhangzott, ki van töltve; a most szóló ki van emelve. Ha egy szám hossza nem ismert, a darabja
csíkozott. Hosszú sornál a darabok összeérnek, és a szalag alatt az áll, hányadik szám szól a hányból.

## Időzítő, ismétlés, jelölés
A lejátszósáv három pontja alatt vannak, ha a motor tudja őket.

- **[Elalvásidőzítő](ui:video.sleep):** a megadott idő után megáll a zene. Egy perccel előtte szól, és kitolhatod. A [Ki](ui:video.subOff) gombbal kikapcsolod.
- **[Megállás a szám végén](ui:np.stopAtEnd):** a következő szám nem indul el.
- **[Részlet ismétlése](ui:video.loop):** az első kattintás a részlet kezdete, a második a vége, a harmadik abbahagyja. A két fogantyú az idővonalon húzható.
- **[Jelölés ide](ui:video.markHere):** megjegyzi a helyet. A [Jelöléseim](ui:video.myMarks) alatt odaugorhatsz, átnevezheted vagy törölheted.

Rádiónál csak a megállás van meg, hálózati lejátszónál az ismétlés nincs. Más program hangjánál a gomb nem látszik.

## Mit hallasz tőle?
Ha a számok mintavételi frekvenciája (a másodpercenkénti hangminták száma) azonos, nincs szünet köztük. Ha eltér, rövid
szünet lehet.

## Gyakori hibák
- **Az [Előző](ui:np.prev) gomb az elejére ugrik.** Ez akkor történik, ha a szám már több mint 3 másodperce szól, vagy az
  első a sorban.
- **Újraindítás után nem szól.** A sor megmarad, de magától nem indul el. Nyomd meg a lejátszást.
- **Ürítés.** Az [Ürítés](ui:lib.clear) az egész sort törli.

## Korlátok
- A sorban legfeljebb 10000 elem lehet.
- A hangerő a lejátszósávon vagy az egér görgőjével állítható.
- A [ReplayGain](ui:ao.replayGain) (a számok hangerejét kiegyenlítő beállítás) helye: [Beállítások](ui:nav.settings) → [Lejátszó](ui:dev.tabPlayer).
  [Ki (bitpontos)](ui:ao.rgOff) állásban nem változtat a hangerőn.
