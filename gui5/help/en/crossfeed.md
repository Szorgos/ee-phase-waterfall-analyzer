---
id: crossfeed
title: "Crossfeed: a more natural space on headphones"
lang: en
group: hangzas
order: 8
platforms: [linux, pi, windows, macos]
keywords: [crossfeed, headphones, stereo, fatigue, space]
phrases: [headphones are tiring, tired ears, sound is inside my head, too wide stereo on headphones, speaker feeling on headphones]
related: [kesz-profil-fejhallgatohoz, stereo-tools, eredeti-feldolgozott]
checked: 15b7bf5
---

**In short:** on headphones, it sends a little of the left side's sound to your right ear and the other way round, as happens
with speakers.

## What is it for?
With speakers, both your ears hear both speakers. With headphones they don't: the left sound only reaches the left ear, and the
right only the right. Music can then seem to play inside your head, and it may become tiring. Crossfeed eases this.

## When to use it
- With headphones and earphones.
- Especially with old stereo recordings where an instrument plays entirely on one side.

**Turn it off for speakers.** There, this mixing happens by itself in the room, and the module would only blur the space.

## Steps
1. Open the [Sound](ui:view.sound) page and choose the [Crossfeed](ui:mod.crossfeed) module.
2. Turn it on.
3. Choose one of the three presets. The dB value on the buttons shows the strength: 3.5 dB is the weakest
   ([Near-field studio (600 Hz / 3.5 dB)](ui:cf.studio)), 4.5 dB is medium, and 9.5 dB is the strongest.
4. Listen to a track or two before you decide. If you had set your own values before, pressing the active button again
   brings them back.

If you want your own values, [Crossfeed level (Feed Level)](ui:ctl.cfFeed) sets how much sound crosses to the other side.
[Crossover frequency (Cutoff)](ui:ctl.cfFcut) sets how high the sounds that cross over can be.

## What will you hear?
Instruments at the edges move inwards and the sound holds together better. The effect is subtle: at first you may only notice
that listening is less tiring.

## Common mistakes
- **The space feels narrower.** That is the point, but it can be too much. Choose the weaker preset.
- **You hear no difference.** Try an old recording where the voice or the guitar plays on one side only.
- **It stayed on with speakers.** Profiles do not store the Crossfeed setting, so you have to turn it on and off
  by hand.

## Limits
- It does not turn headphones into real speakers; the music may still not seem to come from in front of you.
- In a one-channel (mono) recording there is nothing to mix, because both sides are the same.
