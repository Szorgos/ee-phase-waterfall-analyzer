---
id: melyvagas
title: "Subsonic cut"
lang: en
group: hangzas
order: 11
platforms: [linux, pi, windows, macos]
keywords: [subsonic cut, vinyl, rumble, high-pass]
phrases: [record player rumble, cut very low notes, speaker cone moves too much]
related: [mono-melyvagas, elso-szobameres, video-kesik]
checked: d8a8008b
---

**In short:** the subsonic cut removes sounds too low to hear, so your speakers do not work on them for nothing.

## What is it for?
Speakers work for nothing on very low, barely audible sounds, and this can spoil the other sounds too. The subsonic cut
removes them.

## When to use it
- With **vinyl records**, if the woofer moves by itself or there is a rumble.
- With **small speakers**, to spare them bass they cannot play anyway.

## Step by step
1. Open the [Sound](ui:view.sound) page.
2. In the [DSP Chain](ui:chain.title) list, turn on the [Subsonic cut](ui:ctl.monoSubsonic) row. You don't need the
   [Mono](ui:mod.mono) module for this: the two rows work independently.
3. Open the row. Set [Cut frequency](ui:mono.subFreq) to 15 Hz for music, or 25 Hz for vinyl.

When you turn it off, the program remembers the frequency and uses it again the next time you turn it on. After a room
measurement, it may also suggest a value for your speakers. It does not do so for a series that contains a point measured
with a phone.

## What will you hear?
Ideally nothing, or cleaner bass at most.

## Common mistakes
- **The bass became thin.** You set the subsonic cut too high. Go back to 15–25 Hz.
- **Sound lags behind the video.** You chose [Linear phase (FIR)](ui:mono.modeFir). For video, use [IIR](ui:mono.modeIir),
  which has no delay. The opened row shows the delay of the running mode.

## Limits
- The subsonic cut can be set between 10 and 60 Hz.
- It does not protect against every overload: music that is too loud can still damage a speaker.
