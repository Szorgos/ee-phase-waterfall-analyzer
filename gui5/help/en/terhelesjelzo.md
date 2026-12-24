---
id: terhelesjelzo
title: "Load indicator: when the computer can't keep up"
lang: en
group: beallitasok
order: 5
platforms: [linux, pi, windows, macos]
keywords: [load, processor, stutter, headroom, relief]
phrases: [computer is slow, processor overloaded, computer gets hot, fan is loud, warning about high load]
related: [torz-vagy-recseg, felmintavetelezes, hangeszkoz-puffer]
checked: 15b7bf5
---

**In short:** it shows how much power the computer has left for sound, and when it stutters, suggests what to cut back.

## What is it for?
The computer calculates the sound all the time. If it isn't ready in time, the music breaks up. The **headroom** shows how
much room is left until then.

## When to use it
If the sound stutters, or if you turned on many modules on a weaker computer, such as a Raspberry Pi.

## Steps
1. Start some music. The program measures only during playback.
2. Open the [Settings](ui:nav.settings) → [Sample rate](ui:dev.tabRate) tab and find the [Load](ui:la2.cardTitle) card.
3. Look at the status: [OK](ui:la2.statusOk), [Low headroom](ui:la2.statusWatch) or [Overloaded](ui:la2.statusOverload).
4. If a suggestion appears during stuttering, you can accept it with [Apply](ui:la2.apply).
5. If you would rather cut back something else, press [Other options…](ui:la2.moreBtn). Each row shows whether you can hear
   the change.
6. With [Restore](ui:la2.restore) you can go back to the old setting at any time.

## What will you hear?
Music without breaks instead of stuttering. Some of the options do not change the sound at all.

## Common mistakes
- **It stutters, but the indicator says it is fine.** The drive or the network may be slow, or another program may be loading
  the computer.
- **You reject every suggestion at once.** Start with the ones that say [Does not change the sound](ui:la2.impact.none).
- **The warning bothers you.** You can turn it off with the [Warn when audio stutters](ui:la.setting) switch.

## Limits
- The program changes nothing without your approval. There is one exception: with severe, lasting stutter it pauses the
  upsampling of system audio, and tells you so.
- The headroom is an estimate. If you start a large program meanwhile, it can run out quickly.
