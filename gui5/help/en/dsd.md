---
id: dsd
title: "Playing DSD files"
lang: en
group: beallitasok
order: 3
platforms: [linux, pi, windows, macos]
keywords: [DSD, DoP, DSF, DFF, SACD, DAC]
phrases: [dsd file will not play, play a sacd image, dac does not show dsd]
related: [kizarolagos-mod-asio, felmintavetelezes, zenelejatszas]
checked: 15b7bf5
---

**In short:** DSD files play without any setup; if your DAC supports DSD, it can also receive them without conversion.

## What is it for?
**DSD** is an audio format that differs from the usual one (**PCM**). Super Audio CD used it too. By default the program
converts it to PCM, so it plays on any device, and the EQ works on it.

## When to use it
Use direct, so-called native playback if you have DSD files (.dsf or .dff) and the description of your DAC mentions DSD.

## Steps
1. Turn on exclusive mode on the [Settings](ui:nav.settings) → [Player](ui:dev.tabPlayer) tab. On Windows, ASIO works too.
2. **Turn down the volume** on the amplifier.
3. Turn on [DSD natively (native DSD or DoP)](ui:ao.dsdDop) (under [More settings](ui:set.more)), and read the warning.
4. Start a DSD file. If you hear music, all is well.
5. If you hear loud noise, stop it at once and turn the option off. The DAC does not know this format.

## What will you hear?
You are unlikely to hear a difference between the two ways. The display of the DAC may show DSD, though.

## Common mistakes
- **The EQ has no effect.** With native DSD, the EQ and all modules are skipped. If you want the EQ, turn this option off.
- **The volume has no effect.** Use the volume of the DAC or the amplifier instead.
- **The switch is grey.** It can be used only in exclusive mode or with ASIO.

## Limits
- On macOS, DSD is always converted to PCM; there is no native playback there.
- The largest kind, DSD1024, plays converted to PCM.
- If the DAC does not accept the rate of the file, the program converts to PCM and shows the reason.
