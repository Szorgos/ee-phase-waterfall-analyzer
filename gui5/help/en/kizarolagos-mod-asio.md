---
id: kizarolagos-mod-asio
title: "Exclusive mode and ASIO"
lang: en
group: beallitasok
order: 2
platforms: [linux, pi, windows, macos]
keywords: [exclusive, WASAPI, ALSA, hog mode, ASIO, DAC]
phrases: [browser went silent, other programs have no sound, use the sound card alone, bypass the system mixer]
related: [hangeszkoz-puffer, dsd, most-szol-jelut, nem-szol-semmi]
checked: 15b7bf5
---

**In short:** the built-in player uses the sound card directly and alone, so the system does not touch the sound.

## What is it for?
Normally the computer mixes the sound of all programs, and may convert the music while doing so. Exclusive mode skips this:
the file plays at its own sample rate.

## When to use it
With an external DAC and your own music, when you don't need sound from other programs. You don't need it for everyday use.

## Steps
1. Choose the DAC on the [Settings](ui:nav.settings) → [Device](ui:dev.tabDevice) tab.
2. Open the [Player](ui:dev.tabPlayer) tab.
3. Turn on exclusive mode. Its name differs by system, but it starts with the words “Exclusive mode”.
4. Start a track and look at the signal path: it shows whether it worked.

## ASIO (Windows only)
**ASIO** is the DAC maker's own route to the sound card.
1. Install the driver from the maker's website.
2. On the [Player](ui:dev.tabPlayer) tab, turn on [ASIO output (through the DAC maker's driver)](ui:ao.asio).
3. If there are several, choose yours from the [ASIO driver](ui:ao.asioDriver) list.

## What will you hear?
Usually no difference. The benefit is that you know nobody converts the sound on the way.

## Common mistakes
- **The browser went silent.** This comes with it: while the player holds the sound card, no other program can play on it.
- **It doesn't start.** Another program is using the device, or the device doesn't support the file's sample rate. The music
  then plays the usual way. On Windows, if that could be louder, it pauses instead; with ASIO it always pauses. The program
  shows the reason, and the Play button tries again.
- **The volume slider does nothing.** On Windows, change [Volume in exclusive mode](ui:ao.exclVol) to
  [Digital (default)](ui:ao.exclVolDigital).

## Limits
- It applies only to the built-in player, not to the browser or other programs.
- It is not worth using with a Bluetooth device, because that compresses the sound anyway.
- On Linux and macOS the change takes effect from the next track.
