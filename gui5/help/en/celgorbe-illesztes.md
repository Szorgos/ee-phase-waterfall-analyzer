---
id: celgorbe-illesztes
title: "Target curve and your own fit"
lang: en
group: eszkozok
order: 3
platforms: [linux, pi, windows, macos]
keywords: [target curve, fit, tilt, own taste, headphones]
phrases: [adjust to my taste, warmer headphone sound, make my own target, fit from my own measurement]
related: [kesz-profil-fejhallgatohoz, fejhallgatok-osszevetese, parametrikus-eq]
checked: 15b7bf5
---

**In short:** you say what sound you would like, and the program calculates the EQ of your headphones for it.

## What is it for?
Ready-made profiles are for an average taste. The **target curve** describes where you want to take the sound. If you like
more bass, you change the target, not the EQ bands one by one.

## When to use it
If the ready-made profile is close to what you like, but not quite there. For beginners the ready-made profile is enough.

## Steps
1. On the [Tools](ui:nav.tools) page press [Search & import](ui:tools.btnAutoEq), and find your headphones.
2. Next to the result, press [Fit to my target](ui:hpc.fitBtn).
3. Choose a target from the [Target curve](ui:hpc.target) list. The recommended one can be a good start.
4. Adjust it. [Tilt](ui:hpc.tilt) makes the whole sound warmer or brighter. The two shelves raise only the bass or only the
   treble.
5. Look at the preview, then press [Apply and save](ui:hpc.apply). A new profile is made.

You can draw your own target with [Target curve editor](ui:tgt.openEditor). Drag the points with the mouse, and keep the
finished curve with [Save to library](ui:tgt.save).

## What will you hear?
The tone you asked for with the target. Even a 1–2 dB change can be noticed if it covers a wide range.

## Common mistakes
- **You use a room target for headphones.** These are two separate things. This is why the program doesn't offer one in place
  of the other.
- **You choose an over-ear target for in-ears.** Set [Target curve kind](ui:tgt.kindLabel) to match your device.
- **The two sides sound odd.** If the left and right measurements differ a lot, try the [Shared correction](ui:rw.modeCommon)
  mode instead of [Per-channel](ui:hpc.modeSplit).

## Limits
- Where the headphones give very little sound, the program does not boost without limit. It tells you if it did not reach the
  target.
- You can store up to 200 target curves of your own.
- Some models have only a ready-made EQ and no measurement. Fitting is not available for those.
