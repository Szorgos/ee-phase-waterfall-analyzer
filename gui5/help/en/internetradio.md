---
id: internetradio
title: "Internet radio"
lang: en
group: kezdo
order: 5
platforms: [linux, pi, windows, macos]
keywords: [radio, station, stream, broadcast, genre, recommended]
phrases: [listen to the radio, how to add a radio station, the radio does not play, online station]
related: [zenelejatszas, nem-szol-semmi]
checked: 15b7bf5
---

**In short:** pick one of the recommended stations, search by genre, country or name, or add your own station.

## What is it for?
Radio plays with the same sound settings as your own music. You don't need a browser.

## When to use it
If you have a favourite station that also broadcasts on the internet.

## Steps
**From the recommended stations:**
1. On the [Library](ui:view.library) tab open [Radio](ui:lib.radio) and choose [Discover](ui:radio.discover).
2. Press the play sign on the station's picture: it starts right away.
3. If you like it, the plus sign adds it to [My stations](ui:radio.own).

**From everything there is:**
1. Choose a genre and press [Turn on station search](ui:lib.radioCatalogOn). Read the notice, and if you accept it, press
   [Turn on](ui:lib.radioCatalogOk).
2. Press the name of your country to see its stations, local ones too. The program knows the country from the computer's
   time zone.
3. You can narrow the list by country and quality, and turn the pages at the bottom.
4. Type the beginning of a name in the search field: from two letters it searches by itself.

**With an address:**
1. Find the listening address on the station's website. It is usually labelled “Listen” or “Stream”.
2. At the top, press [New station](ui:lib.radioAdd), enter the name and the address, then press [Save](ui:lib.save).

To turn it off, press [Stop](ui:lib.radioStop) at the top, or on the tile of the station that is playing.

On a station's tile, the [More](ui:lib.more) (⋯) menu lets you change the order ([Move up](ui:lib.moveUp),
[Move down](ui:lib.moveDown)), change the address ([Change address](ui:lib.radioEditUrl)) or delete the station
([Delete](ui:lib.delete)).

## What will you hear?
The station's live broadcast. The quality depends on the station; the program cannot make a poor stream sound good.

## Common mistakes
- **“This address is a web page, not an audio stream.”** You entered the address of the station's website, not of its stream.
  You need the listening address.
- **“This stream is encrypted, so it cannot be played.”** Such a stream is protected and the program cannot play it. Check
  whether the station has another address.
- **“This segmented (HLS) stream uses a format the program does not recognise.”** Most addresses ending in .m3u8 play, but
  there are a few rare audio formats the program does not know. Another address may help here too.
- **On Linux or Raspberry Pi the program asks for “curl”.** This is a small download tool; install it with the system's
  package manager.
- **It does not start because you are playing to a network player.** Radio can only play on this computer. Choose this
  computer again in the output selector in the bottom bar.

## Limits
- We picked the recommended stations, but a station's address can change. If one does not start, look for it in the full
  list.
- When you search, the servers of the station catalogue see your computer's internet address and what you search for. You can
  turn the search off at any time ([Turn off search](ui:lib.radioCatalogOff), at the bottom of the view); the stations
  you have added stay.
- The broadcast is live: after a pause it continues from where the station is now, or from about 10 seconds earlier at most.
- A segmented (HLS, address ending in .m3u8) stream starts more slowly and can be about half a minute behind live.
