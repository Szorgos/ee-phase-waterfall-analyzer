---
id: gorbek-olvasasa
title: "How to read the measurement curves"
lang: en
group: meres
order: 1
platforms: [linux, pi, windows, macos]
keywords: [measurement, curve, frequency response, phase, waterfall, spectrogram, ringing, hum, decay]
phrases: [what does the curve mean, I do not understand the measurement, is my result good, read the graph after measuring]
related: [eredmeny-oldal, elso-szobameres, ellenorzo-meres, mikrofon-kalibracio, zaj-zenges, lecsenges-ajanlas, grafikon-tartomany]
checked: 15b7bf5
---

**In short:** the frequency response answers most questions; the other views show when a sound arrives and how long it lasts.

## What is it for?
After a measurement the program draws several curves from the same recording. Each one answers a different question: which
sound is strong, which one is late, and what rings too long in the room.

## When to use it
After a room measurement, if you want to understand why you got this correction, or where to put the speaker.

## The views
- [Frequency response](ui:meas.view.response) – how loud each sound is. Bass is on the left, treble on the right. This is the
  most important one.
- [Phase](ui:meas.view.phase) and [Group delay](ui:meas.view.group_delay) – which sound reaches your ears later.
- [Windowed (FDW)](ui:meas.view.fdw) – the same without most of the reflections: it shows the speaker more than the room.
- [Energy–time](ui:meas.view.etc) – the spikes are reflections. The further right they are, the later they arrive.
- [Step response](ui:meas.view.step) – how the speaker follows a sudden sound.
- [Spectrogram](ui:meas.view.spectrogram) – where the colour lasts long, that sound hums in the room for a long time.
- [Waterfall](ui:meas.view.csd) – where a long ridge remains, that sound hums in the room for a long time. Drag the picture to
  turn it.
- [Noise or ringing](ui:meas.view.noise) – what comes from the room, and what is a steady noise, such as mains hum.
- [Spectrogram](ui:meas.view.spectrogram) – time and pitch in one picture: what rings long, and what is noise.
- [Noise or ringing](ui:meas.view.noise) – a list of the ringing notes and the steady noises.
- [Reverberation times](ui:meas.view.acoustics) – how long the sound takes to fade, band by band. Above it,
  [Recommended decay](ui:decay.title) tells you whether the room is dry, pleasant or echoey.

## How much decay is good?
At home, an average between 0.2 and 0.5 seconds is recommended. A dead room is not good, and neither is an echoey one. The
article **How much decay is good?** explains why, and where the numbers come from.

## Steps
1. On the [Tools](ui:nav.tools) page, press [Open measurement](ui:meas.cardOpen).
2. Choose the [Analysis](ui:meas.page.analysis) page at the top, then a view above the graph. Start with [Frequency response](ui:meas.view.response).
   The [Spectrogram](ui:meas.view.spectrogram), the [Waterfall](ui:meas.view.csd), [Noise or ringing](ui:meas.view.noise) and the
   [Reverberation times](ui:meas.view.acoustics) are on the [Decay](ui:meas.page.decay) page.
3. Look at the **bass**, below 300 Hz. A wide hump is a boomy sound, a deep valley is a missing one.
4. Move the cursor to a point: the program shows the frequency and the level. A click locks the cursor.
5. If the curve is too hairy, choose a stronger [Smoothing](ui:meas.smooth.label) value. This only smooths the picture.
6. The [Help: how to read it](ui:meas.helpTitle) section always explains the view you have open.

## Common mistakes
- **You want to flatten every small tooth.** Your ears notice wide differences, and hardly notice narrow valleys.
- **You worry about a 1–2 dB difference.** In a room, swings of 10 dB are common.
- **You look at one point only.** A few centimetres away the curve is different. The average of several points tells you
  more.

## Limits
- Without a calibration file, the curve also contains the errors of the microphone.
- The part below 20 Hz is outside the range of the test sound, so it is not reliable.
