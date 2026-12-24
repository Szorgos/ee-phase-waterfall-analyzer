---
id: meres-vizeses
title: "The measurement waterfall: what it shows and what it is for"
lang: en
group: meres
order: 1.7
platforms: [linux, pi, windows, macos]
keywords: [waterfall, measurement, decay, ridge, slice, CSD, rotate, viewpoint]
phrases: [what do the ridges in the measurement mean, three dimensional picture of my room, why does the bass linger, waterfall in the room measurement]
related: [zaj-zenges, lecsenges-ajanlas, gorbek-olvasasa, grafikon-tartomany]
checked: b7e9c07
---

**In short:** it shows how sounds fade in your room after the test sound has stopped.

## What does it show?
A three-dimensional picture that you can **rotate**. Sounds run from low on the left to high on the right. Height is loudness. The
picture is made of slices: the first moment is at the back, and every slice closer to you is a little later.

Where the surface drops quickly, the sound dies soon. Where a long **ridge** reaches towards you, that note rings for a long
time.

With the [Colour](ui:csd.color) switch you choose what the colour means: the strength of the sound or the time that has passed.

This is not the same as the 3D waterfall on the Sound page. That one shows your music live; this one shows your room, from a
measurement.

## Steps
1. On the [Tools](ui:nav.tools) page press [Open measurement](ui:meas.cardOpen).
2. Choose the [Decay](ui:meas.page.decay) page at the top, then the [Waterfall](ui:meas.view.csd) view.
3. Press [Range](ui:chart.range), choose [Bass (10–200 Hz)](ui:chart.range.bass), and look for the longest ridge.
4. Move the cursor to it: the program shows the frequency, the time and the level.

## Rotating the picture
- **Drag with the mouse:** rotate. **Mouse wheel:** zoom. **Shift + drag:** move.
- [Front](ui:wf3d.view.front): this is how the picture starts, and it is the easiest to read.
- [Side](ui:wf3d.view.side): shows well how long each note lasts.
- [Top](ui:wf3d.view.top): looks like the spectrogram.
- [Reset view](ui:wf3d.home) or a double-click: back to the starting view.
- **With the keyboard:** the arrows rotate, + and − zoom, Home resets.

Under [Drawing](ui:wf3d.style) you can choose how the surface looks: [Curtains](ui:wf3d.style.curtains),
[Soft surface](ui:wf3d.style.surface) or [Lines only](ui:wf3d.style.lines).

The program remembers where you last looked from. Rotating changes only the picture, not the measurement.

## What is it good for?
- It shows at a glance which low note rings the longest.
- It helps you understand why a note booms even where the frequency response does not stand out.
- For comparing two measurements when you changed the room in between. Set the same range for both.

## What is it not for?
- **Exact reading.** It is hard to read numbers from a three-dimensional picture, and the slices in front can hide the
  ones behind. Use the [Spectrogram](ui:meas.view.spectrogram) and the
  [Frequency response](ui:meas.view.response) for that.
- **Recognising noise.** Steady noise also looks like a long ridge. The [Noise or ringing](ui:meas.view.noise) view separates the two.
- **Deciding whether your room is good.** The [Reverberation times](ui:meas.view.acoustics) view gives you a number for that.
- **Checking the correction.** You see the effect of the EQ with a new measurement.

## Common mistakes
- **The ridges in the bass frighten you.** In a living room, low notes may usually last longer than high ones.
- **You compare two pictures with different scales or viewed from different directions.** The same room then looks quite
  different.

## Limits
- In the bass, the picture can only show time blurred. Do not take differences of a few hundredths of a second seriously there.
- Below the noise level of the measurement you no longer see the room, but the background noise.
- If the computer has no 3D acceleration, or the waterfall on the Sound page is set to 2D, you see a still picture from the front.
