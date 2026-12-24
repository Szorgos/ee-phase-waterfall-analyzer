---
id: brumm-zaj
title: "Hum and noise"
lang: en
group: meres
order: 8
platforms: [linux, pi, windows, macos]
keywords: [hum, noise, measurement, microphone, mains, signal-to-noise]
phrases: [microphone hums, buzzing during measurement, noisy room when measuring, mains hum]
related: [elso-szobameres, mikrofon-kalibracio, ellenorzo-meres, zaj-zenges]
checked: 8362dfa
---

**In short:** background noise during a measurement spoils the result. The program can recognise mains hum.

## What is it for?
**Hum** is a low drone coming from the mains (50 or 60 Hz and its multiples). If it is in the recording, it can change the
measured curve. The program reports it, and if the hum stays constant during the measurement, it can remove it.

## When to use it
When it warns about hum after a measurement, or the curve is noisy.

## Steps
1. Before measuring, close the window and switch off fans and noisy appliances.
2. After the measurement, check whether the program mentions mains hum.
3. If offered, tick [Remove hum in the next measurements](ui:hum.toggle) and measure again.
4. Where does the hum come from? Touch the metal part of the microphone plug. If the hum drops, it is not coming from the
   room.
5. If the noise is strong, raise the volume a little, or pick a longer [Test signal length](ui:room.sweepLen) (3, 6 or 12
   seconds).

## What will you hear?
Removing the hum improves the measured curve; it does not change the sound of your music.

## Common mistakes
- **It cannot be removed.** If the level of the drone changes during the measurement, it may not be mains hum but, for
  example, a fan.
- **A quiet test signal in a noisy room.** The program says the background noise is too high or the signal too quiet. First
  measure at a higher volume. If that is not enough, quiet the room.

## Limits
- It removes only the mains hum and its first two harmonics, not other noise.
- A longer test signal mainly helps with steady noise; in a quiet room there is hardly any difference.
- With a hum that has little effect, the program offers nothing.
