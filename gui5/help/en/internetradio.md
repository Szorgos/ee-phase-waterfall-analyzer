---
id: internetradio
title: "Internet radio"
lang: en
group: kezdo
order: 5
platforms: [linux, pi, windows, macos]
keywords: [radio, station, stream, broadcast]
phrases: [listen to the radio, how to add a radio station, the radio does not play, online station]
related: [zenelejatszas, nem-szol-semmi]
checked: 15b7bf5
---

**In short:** add the address of your favourite stations, or find them by name, and listen here.

## What is it for?
Radio plays with the same sound settings as your own music. You don't need a browser.

## When to use it
If you have a favourite station that also broadcasts on the internet.

## Steps
**By searching (the easier way):**
1. On the [Library](ui:view.library) tab open [Radio](ui:lib.radio).
2. On the right, press [Turn on station search](ui:lib.radioCatalogOn). Read the notice, and if you accept it, press
   [Turn on](ui:lib.radioCatalogOk).
3. Type the station name or part of it and start the search.
4. Next to the result choose [Add to list](ui:lib.radioAddThis).
5. On the station's tile press [Play](ui:lib.radioPlay).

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
- **“This is a segmented (HLS) stream”.** The program does not support this kind of stream yet. Check whether the station
  has another address.
- **On Linux or Raspberry Pi the program asks for “curl”.** This is a small download tool; install it with the system's
  package manager.
- **It does not start because you are playing to a network player.** Radio can only play on this computer. Choose this
  computer again in the output selector in the bottom bar.

## Limits
- No stations are included; you build the list yourself.
- When you search, the servers of the station catalogue see your computer's internet address and the search text. You can
  turn the search off at any time ([Turn off search](ui:lib.radioCatalogOff), at the bottom of the search card); the stations
  you have added stay.
- The broadcast is live: after a pause it continues from where the station is now, or from about 10 seconds earlier at most.
