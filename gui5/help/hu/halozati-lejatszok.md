---
id: halozati-lejatszok
title: "Zene küldése hálózati lejátszóra"
lang: hu
group: zene
order: 4
platforms: [linux, pi, windows, macos]
keywords: [hálózati lejátszó, streamer, DLNA, UPnP, erősítő]
phrases: [zene küldése az erősítőre, lejátszás wifis hangszórón, hálózati erősítő, okoshangszóró, a nappaliban szóljon]
related: [zenetar, halozati-vevo-upnp, nem-szol-semmi]
checked: 15b7bf5
---

**Röviden:** a zenetárad egy másik készüléken is szólhat, például egy hálózati erősítőn. Kísérleti funkció.

## Mire jó?
Sok erősítő és hálózati lejátszó tud a helyi hálózatról zenét fogadni. Az Aqulify itt távirányító: megmondja a készüléknek,
mit játsszon le, a készülék pedig az **eredeti fájlt** tölti le a gépedről.

## Mikor használd?
Ha a jobb hangrendszered hálózati lejátszóra van kötve, a zenéid viszont a gépen vannak.

## Lépések
1. Kapcsold be a lejátszót, és legyen ugyanazon a hálózaton, mint a géped.
2. Az ablak alján, a lejátszósávban nyisd meg a [Hol szóljon?](ui:streamer.where) gombot.
3. Nyomd meg a [Keresés](ui:ao.streamersSearch) gombot.
4. Válaszd ki a készüléket a listából.
5. Indíts el egy albumot a [Zenetár](ui:view.library) lapon.
6. Ha vissza akarsz térni, ugyanott válaszd az [Ez a gép](ui:streamer.thisDevice) sort.

## Mit hallasz tőle?
A zenét a másik készüléken, annak a saját hangján.

## Gyakori hibák
- **Nem indul el a zene.** Leggyakrabban a gép tűzfala állja útját. Engedélyezd a helyi hálózat felé a TCP 47825-ös portot.
- **Hiába állítod az EQ-t.** A készülék az eredeti fájlt kapja, ezért az Aqulify hangbeállításai ott nem hatnak.
- **Kimarad egy szám.** A készülék nem ismeri azt a formátumot. A program kiírja, melyik maradt ki.
- **Másik alkalmazás vette át a készüléket.** A lejátszás gombbal visszaveheted.

## Korlátok
- Csak a zenetár sora küldhető át. A rádió és a többi program hangja nem.
- Néhány készüléket a program felismer, de vezérelni nem tud. Ezeknél a [csak felismerés](ui:streamer.discoveryOnly) felirat
  látszik.
- Az átvitel a helyi hálózaton titkosítás nélkül megy. Idegen, nyilvános hálózaton ne használd.
