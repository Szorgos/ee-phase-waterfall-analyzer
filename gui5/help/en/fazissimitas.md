---
id: fazissimitas
title: "Phase smoothing (advanced)"
lang: en
group: meres
order: 6
platforms: [linux, pi, windows, macos]
keywords: [phase, delay, bass, experimental]
phrases: [delay of low notes, fix the phase, bass arrives late]
related: [gorbek-olvasasa, basszus-osszhang, ellenorzo-meres]
checked: 8362dfa
---

**In short:** it can even out the delay of bass sounds relative to each other. It is experimental and advanced, and most
rooms don't need it.

## What is it for?
A speaker does not play every bass sound at exactly the same moment. The **common phase** view shows the delay that is the
same at every measurement point. You can smooth this by hand.

## When to use it
If your room correction is done and you want to experiment. If the bass is just boomy, this won't help: use the EQ for that.

## Steps
1. Measure at least 3, preferably 4–5 points, 30–50 cm apart.
2. Choose the [Common phase](ui:meas.view.excess_common) view.
3. Look at the strip below the graph. Only the parts marked [Correctable](ui:phase.common.state.correctable) are worth
   working on.
4. Under [Phase smoothing](ui:phase.smooth.title), press [Add section](ui:phase.smooth.add).
5. Put the centre of the section on a measured valley. The preview shows the effect right away.
6. Turn on [Common phase smoothing](ui:phase.smooth.enable). Until then the sound does not change.

## What will you hear?
Maybe nothing. If there is a difference, bass hits may sound tighter. Listen with it on and off, and if you can't hear it,
leave it off.

## Common mistakes
- **The points were too close together.** If the microphone hardly moved, a local error looks common.
- **You put a section where there is no valley.** There the filter only adds delay. The program warns you about this.
- **It has no effect.** Phase smoothing does not work in zone mode, with several outputs.

## Limits
- If the series has a phone measurement point, it cannot be switched on or changed. Smoothing that is already on can be
  switched off.
- It can only **add** delay, not remove it. It does not bring the bass forward.
- Sections can be placed between 30 and 300 Hz.
- The program does not fill in the values for you, and does not tell you which is best.
