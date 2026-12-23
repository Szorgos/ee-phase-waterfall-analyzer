---
id: halozati-vevo-upnp
title: "Hálózati vevő és UPnP: zene a telefonról"
lang: hu
group: beallitasok
order: 6
platforms: [linux, pi, windows, macos]
keywords: [UPnP, DLNA, hálózati vevő, telefon, NAS, távoli]
phrases: [telefonról küldenék zenét a gépre, a gép legyen hálózati hangszóró, másik készülékről fogadni zenét]
related: [vezerles-telefonrol, halozati-lejatszok, internetradio]
checked: 15b7bf5
---

**Röviden:** más készülékek küldhetnek zenét az Aqulify-nak a helyi hálózaton, és az a gép hangfalán szól.

## Mire jó?
A géped így hálózati lejátszóvá válik. A telefonon kiválasztod a zenét, a hang pedig a jó hangrendszereden szól, a
hangbeállításaiddal együtt.

## Mikor használd?
Kétféle van, mindkettő alapból kikapcsolva:
- [UPnP / DLNA lejátszó](ui:ao.upnp) – olyan alkalmazáshoz, amely UPnP vagy DLNA lejátszóra tud küldeni. Az eredeti fájl
  szól. Minden rendszeren működik.
- [Hálózati vevő](ui:ao.netRecv) – ha a telefonod vagy a géped a saját hangkimenetei között keres hálózati hangszórót. Kb.
  CD-minőség. Csak Linuxon és Raspberry Pi-n van.

## Lépések
1. Nyisd meg a [Beállítások](ui:nav.settings) → [Hangkimenet](ui:dev.tabOutput) lapot.
2. Kapcsold be azt, amelyik kell.
3. Ha akarod, adj nevet neki. A telefonon ezt fogod látni.
4. Várd meg, amíg az állapotsor kiírja, hogy fut.
5. A telefonon válaszd ki ezt a nevet lejátszónak, és indítsd el a zenét.

## Mit hallasz tőle?
A telefonon választott zenét, a gép hangfalán. A két készüléknek ugyanazon a hálózaton kell lennie.

## Gyakori hibák
- **Nem látszik a telefonon.** Vendéghálózaton vagy, vagy a gép tűzfala nem engedi. UPnP-hez az UDP 1900 és a TCP 49494 port
  kell.
- **A [Hálózati vevő](ui:ao.netRecv) nem indul el.** Egy külön programra van szüksége. A felület kiírja, mit telepíts a
  csomagkezelővel.
- **A telefonról nem változik a hangerő.** Be van kapcsolva a [Fix hangerő (bitpontos)](ui:ao.upnpFixed) lehetőség.

## Korlátok
- A UPnP-nek nincs jelszava: a helyi hálózaton bárki vezérelheti. A [Csak ezekről a címekről](ui:ao.upnpAllow) mezőben
  megadhatod, melyik készüléktől fogadja el.
- A [Hálózati vevő](ui:ao.netRecv) nem bitpontos, és nagy felbontású zenét nem visz át.
