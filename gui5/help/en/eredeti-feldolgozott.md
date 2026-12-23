---
id: eredeti-feldolgozott
title: "Comparing the original and the processed sound"
lang: en
group: hangzas
order: 18
platforms: [linux, pi, windows, macos]
keywords: [compare, A/B, original, processed, loudness, You hear]
phrases: [compare with and without, hear the difference, how did it sound originally, before and after]
related: [parametrikus-eq, preamp-tulvezerles, magic-touch]
checked: 15b7bf5
---

**In short:** one button switches between the corrected and the original sound, at the same loudness.

## What is it for?
Our ears quickly get used to something new, and almost always prefer whatever is louder. That makes it hard to judge from
memory whether a setting really helps. The comparison does two things: it switches at once, and it matches the loudness.

## When to use it
After every new setting: when you load a profile, change the EQ or turn on a new module.

## Steps
1. Play music you know well. A track with vocals that isn't too busy works best.
2. Open the [Sound](ui:view.sound) page.
3. For the EQ, the [Processed](ui:ab.processed) and [Original](ui:ab.original) buttons are in the top row.
4. Switch between them a few times at the same part of the music, for example every 10–15 seconds.
5. Listen for one thing at a time: first the bass, then the voice, then the treble.
6. When you finish, leave it on [Processed](ui:ab.processed).

Several modules have their own buttons like this: [Convolver](ui:mod.convolver), [Loudness](ui:mod.loudness),
[Bass Enhancer](ui:mod.bass), [Stereo Tools](ui:mod.stereo), [Mono](ui:mod.mono) and [Magic Touch](ui:mod.magic). These switch
only their own module.

## What will you hear?
Only what that module changes. If you hear no difference, that is an answer too: you may not need the setting.

## Compare, or turn it off?
If you turn the EQ off with its switch, the loudness jumps as well, because the lowered overall level (Preamp) turns off too.
The original is then louder and may seem better. For a fair comparison, use the two buttons, not the switch.

## Common mistakes
- **You can't click the buttons.** That module is turned off, so there is nothing to compare.
- **The EQ has no effect.** It may have been left on [Original](ui:ab.original).
- **Deciding too quickly.** Listen to a new profile for at least half an hour before you reject it.

## Limits
- “Original” here means: without that module. Other modules that are on keep working.
- [Crossfeed](ui:mod.crossfeed), [Autogain](ui:mod.autogain), [Limiter](ui:mod.limiter) and [Channels](ui:os.tab) have no such
  buttons; use their switches to try them.
