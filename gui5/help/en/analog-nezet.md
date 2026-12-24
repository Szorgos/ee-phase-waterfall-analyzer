---
id: analog-nezet
title: "Analog view: tape, turntable and needle meters"
lang: en
group: hangzas
order: 20
platforms: [linux, pi, windows, macos]
keywords: [analog, VU, needle, tape, turntable, LED, peak]
phrases: [old hi-fi look, tape reels, needle meter, record player picture]
related: [vizeses, limiter, preamp-tulvezerles]
checked: 15b7bf5
---

**In short:** pictures of old hi-fi equipment that move with the real music.

## What is it for?
It is mostly for show, but the meters display a real value: the level of the two sides. A **VU meter** is the needle meter of old
amplifiers; it shows the average level, as your ears hear it, not the momentary peak.

## When to use it
If you want a beautiful picture while you listen, or want to see quickly whether both sides are playing.

## Steps
1. Open the [Sound](ui:view.sound) page and choose the [Analog](ui:analog.tab) view at the top.
2. Choose a machine: [Reel-to-reel](ui:analog.machine.reel), [Turntable](ui:analog.machine.tt),
   [VU meter](ui:analog.machine.vu) or [LED bar](ui:analog.machine.led).
3. Choose a look, for example [Metal](ui:analog.style.metal), [Wood](ui:analog.style.wood) or
   [Photo – live](ui:analog.style.photo). The LED bar has only one look.
4. Play some music.

## What do the signs mean?
- **The needle is in the red:** the music is loud on average. This is not a fault, and it is not distortion.
- **[Peak](ui:analog.peak) lamp:** the signal came close to the upper limit for a moment. If it flashes often, reduce the boosts
  in the EQ.
- **[CLIP](ui:analog.clipOn) on the LED bar:** the signal reached the limit, so there may be distortion. The
  [Reset peak](ui:analog.resetPeak) button clears the sign.
- **–18, –14, –12:** the sensitivity of the VU meter. If the needle is always in the red, choose –12. If it hardly moves, –18.

## What will you hear?
Nothing. The view does not touch the sound and does not add an “analog” sound.

## Common mistakes
- **Both reels are the same size, or the arm stays in the middle.** The program does not know how far the track has got. With
  radio, this is always the case.
- **The needle does not follow the volume control.** It isn't supposed to: it measures the music signal, without the volume of
  the system or the amplifier.
- **Nothing turns.** No music is playing, or you have asked your system for less motion.

## Limits
- The needle and the lamp show the outgoing signal, not how loud it is in the room.
- It is not a calibrated instrument for setting recording levels.
