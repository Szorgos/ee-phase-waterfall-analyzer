---
id: bal-jobb-bekotes
title: "Left–right wiring: a reversed cable?"
lang: en
group: meres
order: 7
platforms: [linux, pi, windows, macos]
keywords: [wiring, polarity, cable, weak bass, reversed]
phrases: [wires swapped, speaker connected backwards, red and black cable, out of phase speakers]
related: [elso-szobameres, ellenorzo-meres, basszus-osszhang]
checked: 15b7bf5
---

**In short:** from the measurement, the program tells you if one speaker is probably wired in reverse.

## What is it for?
If the red and black wires are swapped on one speaker, the two speakers work against each other. The bass is weak, and the
voice does not come from the middle.

## When to use it
You don't need to start it: after a two-channel measurement, the [Left–right wiring](ui:lrpol.title) section appears by
itself.

## What does the result mean?
- [No sign of reversed wiring](ui:lrpol.none.title) – nothing to do.
- [The bass partly cancels out](ui:lrpol.bass_only.title) – more likely caused by the room or the placement. Have a look at
  the cable anyway.
- [Mixed signal, but the bass adds up fine](ui:lrpol.broadband_only.title) – a reflection or two different speakers can also
  cause this.
- [One speaker is probably wired in reverse](ui:lrpol.both.title) – start with the cables.

## Steps
1. Turn off the amplifier.
2. On both speakers, check that the wire goes from the red terminal to the red one. Check the amplifier end too.
3. If you found a mistake, fix the wiring and measure again.
4. If you can't change the wiring now, press [Invert right channel](ui:lrpol.invertBtn). This reverses one side in software.
5. Use [Verification measurement…](ui:verify.openBtn) to see whether it helped.

## What will you hear?
If the cable really was reversed, the bass gets fuller and the voice moves to the middle.

## Common mistakes
- **You fixed the cable but left the software inversion on.** Now it is reversed again. Press
  [Undo inversion](ui:lrpol.undoBtn).
- **The inversion disappeared after the room correction.** Applying the correction resets it. Turn it on again.

## Limits
- This is a probability, not proof. The room can give a similar picture.
- For a measurement loaded from a file, you cannot invert the channel here.
