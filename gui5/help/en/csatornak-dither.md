---
id: csatornak-dither
title: "Channels and dither"
lang: en
group: hangzas
order: 14
platforms: [linux, pi, windows, macos]
keywords: [left, right, delay, listening position, polarity, dither, bit depth]
phrases: [one side is louder, sound comes only from the left, voice not in the centre, I sit off centre]
related: [stereo-tools, elso-szobameres, eredeti-feldolgozott]
checked: cad1727
---

**In short:** if you don't sit midway between your speakers, this is where you can move the sound back to the middle.

## What is it for?
This module contains two things.
- **Channels:** if you sit closer to one speaker, its sound reaches you earlier and louder, so the voice is pulled that way. If
  you delay the closer speaker a little and turn it down, the image moves back to the middle.
- **Dither:** very quiet, deliberate noise that hides the rounding errors of the calculation.

## When to use it
- Use the channels for speakers, if your seat is not in the middle. You don't need them for headphones.
- Use dither if you use the EQ or another module. It is optional, and the difference is very small.

## Moving the sound to the middle
1. Use a tape measure to find the distance from your ears to each speaker.
2. Subtract one from the other. Divide the difference in centimetres by 34.3. This is the number of milliseconds (ms) you need.
   For example, a 34 cm difference is about 1 ms.
3. Open the [Sound](ui:view.sound) page, choose the [Channels](ui:os.tab) module and turn it on.
4. On the side of the **closer** speaker, enter the [Delay](ui:ctl.osDelay).
5. On the same side, lower the [Level](ui:ctl.osGain) until the voice comes from the middle. 1–2 dB can be a good
   start.

## Setting dither
1. Leave [Sound card bit depth](ui:ctl.osBits) at 24 if you don't know it. **Bit depth** tells you how fine the steps are in
   which the sound card receives the sound.
2. Set [Dither](ui:ctl.osDither) to [TPDF](ui:os.ditherTpdf). For a 16-bit sound card,
   [Noise-shaped](ui:os.ditherShaped) is better.

## What will you hear?
With the right delay, the voice comes from straight ahead. At normal volume you probably won't hear the dither.

## Common mistakes
- **The sound is pulled even further to one side.** You delayed the more distant speaker. Swap them.
- **The sound is thin and empty.** You turned on [Polarity inverted](ui:ctl.osInvert) on one side. You only need this if one
  speaker's cable is connected the wrong way round.

## Limits
- The setting is right for one seat only. It may be worse for the person next to you.
- If no module changes the sound, dither does not run by itself.
- The “Best” sound quality level turns this module on by itself, with noise-shaped dither, but only if no level, polarity
  or delay is set here.
