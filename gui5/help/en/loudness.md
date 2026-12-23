---
id: loudness
title: "Loudness: full sound at low volume"
lang: en
group: hangzas
order: 6
platforms: [linux, pi, windows, macos]
keywords: [loudness, quiet, night, bass, hearing, volume]
phrases: [no bass at low volume, listening quietly at night, sounds thin when quiet, late night listening]
related: [bass-enhancer, preamp-tulvezerles, autogain]
checked: 15b7bf5
---

**In short:** when you listen quietly, it brings back the bass and treble that your ears pick up less well.

## What is it for?
At low volume, our ears do not hear everything equally: the lowest and highest sounds fade more than the middle. That is why
music sounds thin when you turn it down at night. Loudness lowers the volume but takes away less of the bass and treble.

## When to use it
- In the evening or at the office, when you listen quietly.
- When the music sounds good loud but flat when quiet.

Turn it off for loud listening, because there is nothing to make up for.

## Steps
1. Play music you know and set the volume the way you like it when you listen **loud**.
2. Open the [Sound](ui:view.sound) page, choose the [Loudness](ui:mod.loudness) module and turn it on.
3. Now turn the music down here, not on the amplifier: lower the [Volume](ui:ctl.loudVolume) slider. In the evening,
   −20 dB can be a good start, but no value is required: let your ears decide.
4. Switch between [Processed](ui:ab.processed) and [Original](ui:ab.original). Both play at the same loudness, so you are only
   comparing the tone.

## Other settings
- [Standard](ui:ctl.loudStd) – which hearing study to use for the calculation. You can safely keep the default.
- [Mode](ui:ctl.loudMode) – FFT is more accurate but delays the sound. For video, use
  [IIR (Zero Latency)](ui:loud.modeIir).
- [Clipping protection](ui:ctl.loudHclip) – cuts off peaks that are too large. You only need it if you hear distortion.

## What will you hear?
Fuller bass and clearer treble, even at low volume. The lower you set the slider, the stronger the effect.

## Common mistakes
- **You turned it on and nothing changed.** [Volume](ui:ctl.loudVolume) is probably still at 0 dB.
- **It booms.** You turned the sound down in Loudness but turned it up on the amplifier. Set the amplifier back.
- **Something else is boosting the bass too.** Turn off the amplifier's own “Loudness” button and the
  [Bass Enhancer](ui:mod.bass) module.

## Limits
- The program does not know how loud the sound really is in your room. That is why step 1 matters.
- It does not follow the system volume. If you turn that down, the effect does not get stronger.
