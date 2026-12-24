---
id: basszus-osszhang
title: "Bass harmony: both speakers together"
lang: en
group: meres
order: 5
platforms: [linux, pi, windows, macos]
keywords: [bass, two speakers, stereo, room correction]
phrases: [two speakers cancel each other, weak bass when both play, align left and right bass]
related: [elso-szobameres, ellenorzo-meres, bal-jobb-bekotes]
checked: 8362dfa
---

**In short:** it sets the bass of the two speakers together, because they also play together in the room.

## What is it for?
The left and the right speaker may each be fine alone, but in the room their bass can strengthen or weaken each other. This
feature looks at their combined result and calculates filters for that.

## When to use it
With two speakers, if the bass is still uneven after the usual room correction. It has no role with headphones or a single
speaker.

## Steps
1. Make a new measurement with the [Both channels (stereo)](ui:rw.chBoth) setting. You need at least 2 points at and around
   your seat.
2. In the measurement view, open the [Bass harmony](ui:bj.title) section.
3. Leave the band and the other values at their defaults the first time.
4. Press [Compute](ui:bj.run). This can take a few seconds.
5. In the table, look at the deviation before and after. Read the check on the left-out points too.
6. If it looks good, press [Apply](ui:bj.apply). The [Undo](ui:bj.undo) button brings back the earlier EQ.
7. With [Check measurement (together)](ui:bj.sum.run) you can also measure how the two speakers sound at the same time.

## What will you hear?
More even bass: single notes stand out less. The middle and the treble do not change, unless the EQ mode changes. If the proposal was
made in FFT mode, the EQ switches to it and [Bass bands:](ui:eq.lowBands) becomes [Fully linear](ui:eq.lowBandsLinear). The
[Undo](ui:bj.undo) button restores both.

## Common mistakes
- **You measured points far apart.** The calculation is for one seat. Stay close to the chair.
- **The program says the proposal does not hold.** Measure more points, or make the band narrower.
- **The sound lags behind a video.** A linear phase filter adds delay. Choose the [Minimum phase](ui:bj.mode.min) mode.

## Limits
- If the series has a phone measurement point, no proposal is made. Delete the phone points, or measure a new series.
- It works only in the bass, up to 250 Hz.
- Applying it replaces your current bass EQ bands. Save your profile first.
- It does not give a good result for several seats at once.
