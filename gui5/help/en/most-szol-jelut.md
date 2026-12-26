---
id: most-szol-jelut
title: "Now Playing and the signal path"
lang: en
group: zene
order: 5
platforms: [linux, pi, windows, macos]
keywords: [now playing, cover, signal path, bit-perfect, format]
phrases: [what is playing, is anything changing the sound, playing in original quality, where is the format shown, album cover]
related: [dalszoveg, zenelejatszas, hangeszkoz-puffer, felmintavetelezes]
checked: 15b7bf5
---

**In short:** one page shows what is playing, and how the sound gets from the file to the sound card.

## What is it for?
The [Now Playing](ui:nav.cover) page has the cover, the track details and the active sound modules. The **signal path** shows
what happens to the sound on the way.

## When to use it
As a nice background while you listen. Look at the signal path if you wonder whether something changes the sound, or if it
seems to play in the wrong place.

## Steps
1. Choose [Now Playing](ui:nav.cover) in the menu.
2. On the [Sound](ui:view.sound) card, one click turns a module on or off.
3. Open the card with [Expand](ui:np.dspExpand), and find the [Active Signal Path](ui:sig.title) section.
4. Read it from left to right: [Source](ui:sig.source), [DSP](ui:sig.dsp), [Output](ui:sig.output).

## What do the parts mean?
- [Source](ui:sig.source) – where the sound comes from, and its sample rate.
- [DSP](ui:sig.dsp) – how many modules change the sound. If none do, and the
  sample rate does not change either, you may see [Bit-perfect](ui:sig.bitperfect).
- [Output](ui:sig.output) – which device is playing, and what it receives.

**Bit-perfect** means that the program does not change a single number in your audio data.

## Common mistakes
- **You think that anything not bit-perfect is bad.** If you turn on the EQ, the sound changes on purpose. That is its job.
- **You use a Bluetooth device.** Bluetooth compresses the sound. The signal path says so separately.
- **There is no cover.** On the [Settings](ui:nav.settings) → [General](ui:dev.tabGeneral) tab under [More settings](ui:set.more) you can turn on [Search for cover art online](ui:covsrch.toggle).

## Limits
- When searching for a cover, the artist, album and title go to an open internet database. If you don't want this, leave it
  off.
- The signal path shows the part the program knows. It can't see what the sound card or the amplifier does to the sound.
