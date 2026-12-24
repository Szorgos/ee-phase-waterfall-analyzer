---
id: mono-melyvagas
title: "Mono bass and subsonic cut"
lang: en
group: hangzas
order: 11
platforms: [linux, pi, windows, macos]
keywords: [subsonic cut, mono, vinyl, rumble, subwoofer]
phrases: [record player rumble, cut very low notes, speaker cone moves too much, mono subwoofer]
related: [elso-szobameres, bass-enhancer, video-kesik]
checked: 8362dfa
---

**In short:** the subsonic cut removes sounds too low to hear, and the mono mix makes the bass the same on both sides.

## What is it for?
This module contains two separate things.
- **Subsonic cut:** speakers work for nothing on very low, barely audible sounds, and this can spoil the other sounds too. The
  subsonic cut removes them.
- **Mono mix:** your ears can hardly tell where the lowest sounds come from. If the bass differs between the two sides, the two
  speakers partly cancel each other. The mono mix gives both sides the same bass.

## When to use it
- With **vinyl records**, if the woofer moves by itself or there is a rumble.
- With **small speakers**, to spare them bass they cannot play anyway.
- Use the **mono mix** if the bass is weak or uncertain where you sit.

## Subsonic cut step by step
1. Open the [Sound](ui:view.sound) page and choose the [Mono](ui:mod.mono) module.
2. Turn on the [Subsonic cut](ui:ctl.monoSubsonic) switch. You don't need the module's own switch for this.
3. Set [Cut frequency](ui:mono.subFreq) to 15 Hz for music, or 25 Hz for vinyl.

After a room measurement, the program may also suggest a value for your speakers. It does not do so for a series that
contains a point measured with a phone.

## Mono mix step by step
1. Turn on the [Mono](ui:mod.mono) module.
2. From the presets, choose [Music listening](ui:mono.presetMusic) or [Vinyl](ui:mono.presetVinyl).
3. Switch between [Processed](ui:ab.processed) and [Original](ui:ab.original).

If you want your own value, [Mono cutoff](ui:ctl.monoFreq) sets how high the shared sound goes. 80–120 Hz is
usual.

## What will you hear?
From the subsonic cut, ideally nothing, or cleaner bass at most. The mono mix can make the bass tighter. If the bass on the
recording is already in the middle, there is no difference.

## Common mistakes
- **The bass became thin.** You set the subsonic cut too high. Go back to 15–25 Hz.
- **The space became narrower.** The mono cutoff is too high. Set it below 100 Hz.
- **Sound lags behind the video.** You chose [Linear phase (FIR)](ui:mono.modeFir). For video, use [IIR](ui:mono.modeIir),
  which has no delay.

## Limits
- The subsonic cut can be set between 10 and 60 Hz.
- It does not protect against every overload: music that is too loud can still damage a speaker.
