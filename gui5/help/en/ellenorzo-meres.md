---
id: ellenorzo-meres
title: "Check measurement: did the correction help?"
lang: en
group: meres
order: 4
platforms: [linux, pi, windows, macos]
keywords: [verification, refinement, round, room correction]
phrases: [did the correction help, measure again, check the result after correction]
related: [elso-szobameres, gorbek-olvasasa, bal-jobb-bekotes]
checked: 8362dfa
---

**In short:** you measure again with the correction on, and see in numbers whether the sound got closer to the target.

## What is it for?
The correction is a calculation, but the room is real. This measurement shows what came of it. If a difference remains, the
program may offer a refinement.

## When to use it
After applying the room correction, before you put the microphone away.

## Steps
1. Measure, then apply the room correction. Without this there is nothing to compare with.
2. In the measurement view, press [Verification measurement…](ui:verify.openBtn).
3. Put the microphone back in **the same place** as in the first measurement. The program tells you which position is next.
4. Press [Start verification measurement](ui:verify.startSweep) and keep quiet.
5. Repeat this at the other positions, then press [View result](ui:verify.viewResult).
6. Under [Verification](ui:verify.sectionTitle), see whether the deviation from the target got smaller.
7. If the program suggests a refinement, you can apply it and measure one more round.

## What will you hear?
Nothing from the measurement itself. The refinement is a small change: the first correction did most of the work.

## Common mistakes
- **You put the microphone somewhere else.** Then you measure the difference between the places, not the correction.
- **You use a different microphone from the first time.** The program warns you, because the comparison will not be accurate.
- **You changed the EQ in between.** Measure every position again with the current setting.
- **You are chasing zero.** When the deviation is smaller than the difference between positions, the program stops too.

## Limits
- If the check measurement was made with a phone, no refinement is made and the correction does not change.
- Only the correction plays during this measurement. Modules that change the tone, such as Loudness, are off.
- Refinement cannot fill deep valleys either. Moving the speaker or your seat helps with those.
- For a measurement loaded from a file, the refinement cannot be applied.
