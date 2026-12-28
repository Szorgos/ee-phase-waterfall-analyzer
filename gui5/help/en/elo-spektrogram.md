---
id: elo-spektrogram
title: "Spectrogram: the music seen from above"
lang: en
group: hangzas
order: 22
platforms: [linux, pi, windows, macos]
keywords: [spectrogram, spectrum, pitch, top view, time, heat map, pause picture]
phrases: [picture of the music from above, what do the colours mean, where is the bass in the picture, turn on the hidden view]
related: [vizeses, grafikon-kezelese, latvany-nezet, zaj-zenges]
checked: e0ae9da3
---

**In short:** it shows the last 15 seconds of the music live: when, how high and how strong the sounds were.

## How do you turn it on?
The view is hidden by default.
1. Open the [Sound](ui:view.sound) page.
2. In the “…” menu next to the profile picker choose [Spectrogram view](ui:sgram.menu). The view opens, and its tab stays next
   to the others.
3. You can hide it in the same place. The program remembers your choice.

## What do you see?
- **Time from left to right:** the right edge is what is playing now, the left edge is 15 seconds ago.
- **Pitch from bottom to top:** bass at the bottom, cymbals and hissing sounds at the top.
- **Colour is the level:** the scale is above the picture, between [Quiet](ui:sgram.quiet) and [Loud](ui:sgram.loud). On a light
  theme the louder parts are darker, on a dark theme they are brighter.

A held note is a horizontal line, a drum hit is a vertical one. Parallel lines above each other are the harmonics of one
note.

## Steps
1. Start some music.
2. Point at the picture: the time, the pitch and the level appear. On the keyboard the arrows step, and Shift takes larger steps.
3. Use [Pause picture](ui:sgram.freeze) to look at the details at your own pace. The music keeps playing. After
   [Resume picture](ui:sgram.resume) the time you skipped stays empty.
4. Click [Fullscreen](ui:analog.fullscreen.enter) or double-click the picture to enlarge it.

## What will you hear?
Nothing. This is only a picture; it does not change the sound.

## Common problems
- **The picture is empty.** No music is playing, or there is no connection to the engine; the text in the middle tells you which.
- **It moves rarely, in steps.** Reduced motion is turned on in your system.

## Limits
- It shows the sound leaving the program, left and right together. It does not show the sound of your room.
- The level is in dBFS: 0 dB is the upper limit of the digital signal. It is a guide, not a precise measurement.
- The picture is coarser for very low notes.
