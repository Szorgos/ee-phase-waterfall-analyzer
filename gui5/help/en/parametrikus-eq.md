---
id: parametrikus-eq
title: "Parametric EQ"
lang: en
group: hangzas
order: 1
platforms: [linux, pi, windows, macos]
keywords: [EQ, equalizer, band, bass, treble, Q]
phrases: [change the tone, equalizer, sound is too sharp, too much treble, harsh highs, dull sound, bring out voices]
related: [preamp-tulvezerles, kesz-profil-fejhallgatohoz, eq-szuromodok, grafikon-kezelese]
checked: 15b7bf5
---

**In short:** the EQ (equalizer) lets you turn one part of the sound up or down.

## What is it for?
If the bass booms, the treble is sharp or voices sound dull, you can adjust it here. “Parametric” means that you decide
where the sound changes, by how much, and how wide the change is. One such change is called a **band**.

## When to use it
- To make small changes to the sound of your headphones or speakers.
- When you have loaded a profile but would like a little more bass or a little less treble.

For headphones, it is best to start with a ready-made profile. For speakers in a room, measure first, then adjust by hand.

## Steps
1. Open the [Sound](ui:view.sound) page and choose the [Equalizer](ui:mod.eq) module.
2. Double-click the curve where you want a change. A new band appears and the EQ turns on.
3. Drag the point up (louder) or down (quieter). Drag it sideways to choose a different part of the sound.
4. **Q** sets the width. A small number is a wide change, a large number is a narrow one.
   Double-click one of the band's sliders to go back to its default, such as 0 dB.
5. Listen, then switch between [Processed](ui:ab.processed) and [Original](ui:ab.original).

2–3 dB can be a good start; let your ears decide. The dB is the unit for differences in loudness. The [Delete](ui:band.delete) button removes a
band you don't want; you can undo this for a few seconds. The [Band table](ui:eq.table) below the chart also lists the bands as numbers; it
opens by itself with the first band.

## Which band type does what?
Choose from the [Type:](ui:band.type) list in the band's settings. You will mostly need these:
- **Bell** – raises or lowers one area. This is the usual choice.
- **Lo-shelf** – all the bass together, below the chosen point.
- **Hi-shelf** – all the treble together, above the chosen point.
- **Hi-pass** – cuts everything below the point. **Lo-pass** cuts everything above it.

## What will you hear?
The tone changes. Around 100 Hz it is the body of the bass, from 1 to 4 kHz the clarity of voices and speech, and above 8 kHz
the sparkle. (Hz tells you how high a sound is: small numbers are low, large numbers are high.) These values are approximate.

## Common mistakes
- **Pulling everything up.** Louder seems better at first. Try lowering what bothers you instead.
- **The music got quieter.** This is intentional. If a boost would cause distortion, the program lowers the overall level.
- **You are afraid of ruining the profile.** If you change a downloaded or imported profile, the program makes a new one whose
  name ends in “– custom”. In your own profile, however, it saves the change automatically. Save under a new name before you
  experiment.
- **Only one side changes.** You have turned on [Split L / R](ui:eq.splitBtn) in the [More settings](ui:eq.moreMenu) menu, so the left and right sides have their own
  bands. The [Link…](ui:eq.mergeBtnDots) button applies the left side's bands to both.

## Limits
- You can have up to 32 bands.
- The EQ cannot remove the echo of a room, or add bass that a speaker is not able to play.
- Above a 384 kHz sample rate the EQ does not work and the signal passes through unchanged. Such files are very rare.
