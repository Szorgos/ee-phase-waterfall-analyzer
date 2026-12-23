---
id: stereo-tools
title: "Stereo Tools: adjusting the stereo image"
lang: en
group: hangzas
order: 9
platforms: [linux, pi, windows, macos]
keywords: [stereo, width, balance, mono, mid, side]
phrases: [wider sound, balance, remove the singer, surround effect]
related: [crossfeed, csatornak-dither, mono-melyvagas]
checked: 15b7bf5
---

**In short:** you can make the space wider or narrower, and set the balance between the two sides.

## What is it for?
Stereo sound has a **middle** (what is the same on both sides, usually the voice) and a **side** (where the two sides differ, such
as the sound of the hall). This module can adjust the two separately.

## When to use it
- If the music is too narrow or too wide.
- If the voice gets lost behind the instruments.
- If one side is louder than the other.

Most people don't need this. It has almost twenty settings, but one or two are usually enough.

## Steps
1. Open the [Sound](ui:view.sound) page, choose the [Stereo Tools](ui:mod.stereo) module and turn it on.
2. For the space, move the [Stereo base](ui:ctl.stStereoBase) slider. 0 is the original, left is narrower, right is wider.
   0.1–0.2 can be a good start.
3. To bring out the voice, raise [Mid level](ui:ctl.stMlev); 1–2 dB can be a good start.
4. If one side is louder, [Output balance](ui:ctl.stBalanceOut) helps.
5. Switch between [Processed](ui:ab.processed) and [Original](ui:ab.original).

## Other settings
- [Side level](ui:ctl.stSlev) – how loud the hall and the instruments at the edges are.
- [Phase L](ui:ctl.stPhasel) and its pair – flips the signal of one side. You need it if a speaker is wired the wrong way
  round. Fixing the cable is better.
- [Softclip](ui:ctl.stSoftclip) – rounds off peaks that are too large. It colours the sound on purpose; it is not protection.
- [Mode](ui:ctl.stMode) – for special recordings. Leave it on the first value.
- **Dry** and **Wet** – the balance of the original and the changed sound.

## What will you hear?
Widening moves the instruments further apart, narrowing brings them closer. The tone hardly changes.

## Common mistakes
- **The middle of the sound is empty or strange.** You made it too wide. Go back towards 0.
- **The bass has disappeared.** One side's phase is probably flipped. Turn both off.
- **You changed something and don't know what.** Turn the module off: you hear the original at once.

## Limits
- It cannot turn a mono recording into stereo.
- If one side is louder because you sit closer to it, the [Channels](ui:os.tab) module is the better solution.
