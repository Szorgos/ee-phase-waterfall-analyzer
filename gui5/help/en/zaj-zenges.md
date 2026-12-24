---
id: zaj-zenges
title: "Spectrogram: what is noise and what is ringing?"
lang: en
group: meres
order: 1.6
platforms: [linux, pi, windows, macos]
keywords: [spectrogram, noise, ringing, stripe, hum, decay]
phrases: [there is a stripe on the spectrogram, is it noise or does my room ring, coloured picture of the measurement, one low note keeps humming]
related: [lecsenges-ajanlas, meres-vizeses, brumm-zaj, grafikon-tartomany]
checked: b7e9c07
---

**In short:** what lasts all the way is noise. What slowly dies away after the sound is your room ringing. The two need
different cures.

## What does it show?
In the [Spectrogram](ui:meas.view.spectrogram) view, sounds run from low on the left to high on the right, and **time passes from the top down**. It looks
as if the sound were trickling down the picture.

The colour shows how strong the sound is there. By default you see shades of a single brown. With a light theme darker means
louder, with a dark theme lighter means louder. The colour bar next to the picture tells you which shade is how many dB. If you
find several colours easier to read, choose [Colourful](ui:spec.scale.multi) under [Colours](ui:spec.scale).

## How to tell them apart
- **A vertical stripe that never ends: steady noise.** It runs from the top to the bottom of the picture, and its shade hardly
  changes. It is there even before the test sound. If it stands at 50 or 60 Hz or at a multiple of these, it is probably mains
  hum.
- **A tongue that reaches down and fades: ringing.** It starts with the sound and slowly runs out. The longer the tongue, the
  longer that note stays in the room.
- **Hatched area:** the program cannot tell there. It does not make up a result.

The [Where it is loudest](ui:spec.peaks) switch draws a line on the picture: for each note it shows the time when it was at its strongest.

The smaller picture of the [Noise or ringing](ui:meas.view.noise) view is read in the same way.

## Steps
1. On the [Tools](ui:nav.tools) page press [Open measurement](ui:meas.cardOpen).
2. Choose the [Decay](ui:meas.page.decay) page at the top, then the [Spectrogram](ui:meas.view.spectrogram) view.
3. Press the [Bass (10–200 Hz)](ui:spec.band.low) button. Most of the trouble is in this part.
4. Move the cursor to a stripe or a tongue: the program shows the frequency, the time and the level.
5. The list in the [Noise or ringing](ui:meas.view.noise) view also tells you in numbers which note is which.

## If it is noise
- Look for its source: a fan, a fridge, a computer, a power supply. Switch them off one by one and measure again.
- Mains hum may often come through the cable, not through the air. The **Hum and noise** article gives you steps.
- Do not fix it with EQ. The noise is not part of your music, but the filter would take away from the music too.

## If it is ringing
- The room adds this to the music. Curtains and carpets may do little for low notes; thick absorbers may help more there.
- EQ does not make the ringing shorter. But if it turns down a note that has become too strong, the ringing may get quieter too, and disturb you less.
- The speakers and the listening position may matter as well: elsewhere, other notes may become stronger. The program does not choose
  a place for you, but on the [Room plan](ui:meas.page.plan) page it calculates what you would like to try.

## Common mistakes
- **You want to remove every tongue.** Something rings in every room. What matters is what is both long and strong.
- **You take the wider stripe for the stronger one.** The level is in the colour, not in the width.

## Limits
- For the lowest notes, time is blurred in the picture. Even a short sound looks longer there.
- If the silence before the measurement is not in the recording, noise is harder to recognise. A new measurement will show it.
