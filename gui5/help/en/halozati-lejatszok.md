---
id: halozati-lejatszok
title: "Sending music to a network player"
lang: en
group: zene
order: 4
platforms: [linux, pi, windows, macos]
keywords: [network player, streamer, DLNA, UPnP, amplifier]
phrases: [send music to my amplifier, play on wifi speaker, network amplifier, smart speaker, play in the living room]
related: [zenetar, halozati-vevo-upnp, nem-szol-semmi]
checked: 15b7bf5
---

**In short:** your library can play on another device too, such as a network amplifier. This feature is experimental.

## What is it for?
Many amplifiers and network players can receive music from the home network. Here Aqulify is a remote control: it tells the
device what to play, and the device downloads the **original file** from your computer.

## When to use it
If your better sound system is connected to a network player, but your music is on the computer.

## Steps
1. Turn on the player, and make sure it is on the same network as your computer.
2. At the bottom of the window, in the player bar, open [Where to play?](ui:streamer.where).
3. Press [Search](ui:ao.streamersSearch).
4. Choose the device from the list.
5. Start an album on the [Library](ui:view.library) page.
6. To come back, choose [This computer](ui:streamer.thisDevice) in the same place.

## What will you hear?
The music on the other device, with that device's own sound.

## Common mistakes
- **The music doesn't start.** Most often the computer's firewall is in the way. Allow TCP port 47825 for the home network.
- **The EQ has no effect.** The device gets the original file, so Aqulify's sound settings do not apply there.
- **A track is skipped.** The device does not know that format. The program shows which one was skipped.
- **Another app took over the device.** You can take it back with the play button.

## Limits
- Only the library queue can be sent. Radio and the sound of other programs cannot.
- The program can see some devices but cannot control them. These show the text [detection only](ui:streamer.discoveryOnly).
- The transfer on the home network is not encrypted. Don't use it on a public network.
