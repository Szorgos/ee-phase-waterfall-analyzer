---
id: felmintavetelezes
title: "Upsampling"
lang: en
group: beallitasok
order: 4
platforms: [linux, pi, windows, macos]
keywords: [upsampling, sample rate, filter, 96 kHz, DAC]
phrases: [higher resolution sound, 96 instead of 44100, upscale music, hi-res sound, upsampling]
related: [hangeszkoz-puffer, terhelesjelzo, most-szol-jelut]
checked: cad1727
---

**In short:** it converts the music to a higher sample rate before playback. It is on in a new installation. It does not
add new detail, and you can turn it off at any time.

## What is it for?
DACs do this kind of conversion themselves, with a simpler filter. Here the computer does the same, more precisely. It can
make sense mostly with older DACs and 44.1 kHz music.

## When to use it
Leave it on if your computer can handle it. If you want the file to play unchanged, turn it off.

## Steps
1. Open the [Settings](ui:nav.settings) → [Sample rate](ui:dev.tabRate) tab.
2. In the [Rule](ui:ups.rule) list, see what is selected. In a new installation it is
   [Synchronous: the DAC’s highest same-family rate (recommended)](ui:ups.ruleSync). It works with whole multiples, for
   example 44.1 → 88.2 kHz.
3. Leave the other values at their defaults.
4. Start a track and look at [Signal path](ui:ups.chainTitle): it shows what became what.
5. If you don't need it, choose [Off](ui:ups.ruleOff).

For the sound of the browser and other programs, use the [All audio (system audio too)](ui:ups.systemAudio) switch.

## What will you hear?
With a modern DAC, probably nothing. If you do hear a difference, it will be subtle, in the highest sounds.

## Common mistakes
- **You expect it to make the file hi-res.** It does not add what is not in the recording.
- **Your computer is slow and the sound stutters.** Choose a lower target or turn it off. Twice the rate is already enough.
- **The sound lags behind a video.** [All audio (system audio too)](ui:ups.systemAudio) adds about 100–1100 ms of delay. Turn
  it off for video.
- **The DAC still shows the original rate.** The system converts it back. Use exclusive mode, or on Linux
  [Follow the source](ui:ao.rateFollow).

## Limits
- It does not convert DSD files or files above 192 kHz.
- On Windows, [All audio (system audio too)](ui:ups.systemAudio) also needs a separate virtual audio cable (a program that looks like a sound card). The installer can download and
  install it on request (about 1.3 MB, another maker's program); it appears after a restart. Uninstalling Aqulify does not
  remove it. When switched on, Aqulify sets it as the Windows output itself, and restores the previous one when switched off.
- Above 384 kHz the EQ and the other modules no longer have an effect.
