---
id: hangeszkoz-puffer
title: "Sound device, buffer and sample rate"
lang: en
group: beallitasok
order: 1
platforms: [linux, pi, windows, macos]
keywords: [output, DAC, buffer, sample rate, stutter, pop]
phrases: [choose another sound card, where do I select speakers, sound card not listed, set the sound output]
related: [nem-szol-semmi, torz-vagy-recseg, kizarolagos-mod-asio, terhelesjelzo]
checked: 15b7bf5
---

**In short:** here you choose where the sound plays, and what to change if it stutters or lags.

## What is it for?
The **buffer** is a small reserve of sound that the computer prepares in advance. With a large buffer the music doesn't stop,
but it reacts later. The **sample rate** tells you how many times a second the file describes the sound.

## When to use it
Change the device if the sound doesn't play where you want it. Touch the rest only if there is a problem: the automatic
setting is fine on most computers.

## Steps
1. Open the [Settings](ui:nav.settings) → [Device](ui:dev.tabDevice) tab.
2. Choose the device from the [Output device (DAC)](ui:sink.label) list. [System default](ui:sink.systemDefault) always
   follows what you set on your computer.
3. For the rest, open the [Audio output](ui:dev.tabOutput) tab.
4. If the sound stutters, raise [Buffer size](ui:ao.buffer) by one step. If it lags behind a video, lower it.
5. On Linux, in the [Sample rate](ui:ao.rate) row, you can choose [Follow the source](ui:ao.rateFollow). Each file then plays
   at its own rate, if the DAC supports it.

There is another useful switch on Linux: [Keep sound card awake](ui:ao.keepAwake). It helps if your sound card pops, or
swallows the start of tracks.

## What will you hear?
With a good setting nothing, just music without breaks. There may be a short pause when you change the device or the rate.

## Common mistakes
- **The buffer is too small.** The sound crackles and stutters. Set it back to [Automatic](ui:ao.auto).
- **You fix the highest sample rate.** This doesn't make the sound better; the computer just works harder.
- **You can't see the device.** Turn it on, plug it in again, and check that it is in the system's sound settings.

## Limits
- The buffer can be set on Linux, Raspberry Pi and macOS. On Windows the system manages it.
- Choosing the sample rate and keeping the card awake are available only on Linux and Raspberry Pi.
- With Bluetooth, most of the delay comes from the connection itself, and this buffer hardly helps.
