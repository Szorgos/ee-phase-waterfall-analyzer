---
id: mono-melyvagas
title: "Mono bass"
lang: en
group: hangzas
order: 11
platforms: [linux, pi, windows, macos]
keywords: [mono, bass, subwoofer, vinyl]
phrases: [mono subwoofer, same bass on both sides]
related: [melyvagas, elso-szobameres, bass-enhancer, video-kesik]
checked: d8a8008b
---

**In short:** the mono mix makes the bass the same on both sides.

## What is it for?
Your ears can hardly tell where the lowest sounds come from. If the bass differs between the two sides, the two speakers
partly cancel each other. The mono mix gives both sides the same bass.

Removing sounds too low to hear is a separate row in the list: [Subsonic cut](ui:ctl.monoSubsonic).

## When to use it
Use it if the bass is weak or uncertain where you sit.

## Step by step
1. Open the [Sound](ui:view.sound) page and turn on the [Mono](ui:mod.mono) module.
2. From the presets, choose [Music listening](ui:mono.presetMusic) or [Vinyl](ui:mono.presetVinyl).
3. Switch between [Processed](ui:ab.processed) and [Original](ui:ab.original). While Original is playing, the subsonic cut is
   skipped too.

If you want your own value, [Mono cutoff](ui:ctl.monoFreq) sets how high the shared sound goes. 80–120 Hz is
usual.

## What will you hear?
The bass can become tighter. If the bass on the recording is already in the middle, there is no difference.

## Common mistakes
- **The space became narrower.** The mono cutoff is too high. Set it below 100 Hz.
- **Sound lags behind the video.** You chose [Linear phase (FIR)](ui:mono.modeFir). For video, use [IIR](ui:mono.modeIir),
  which has no delay.
