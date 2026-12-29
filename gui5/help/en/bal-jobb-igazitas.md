---
id: bal-jobb-igazitas
title: "Left–right alignment with one button"
lang: en
group: meres
order: 8
platforms: [linux, pi, windows, macos]
keywords: [alignment, balance, delay, level, speaker, soundstage, center]
phrases: [one speaker is louder, singer is not in the middle, one speaker is closer, sound pulls to one side]
related: [elso-szobameres, bal-jobb-bekotes, csatornak-dither, profil-mentese]
checked: 7df5dd2
---

**In short:** if the measurement shows that one speaker plays later or quieter, the program evens them out with one button.

## What is it for?
It may help most when the two speakers are not at the same distance from you, or one of them is louder. Sitting where you
measured, sounds mixed to the center, such as the singer, may land closer to the middle.

## When to use it?
You do not have to start it. If the difference is large enough in a measurement of both sides, the question appears on the
[Result](ui:meas.page.result) page, below the charts.

## Steps
1. Measure the **first** point where you usually sit. The alignment uses only this point, not the others.
2. On the [Result](ui:meas.page.result) page, read which speaker differs and by how much.
3. Press [Even it out](ui:lral.yes), or [Not now](ui:lral.notNow) if you do not want it.
4. Use the [Verification measurement…](ui:verify.openBtn) button to see how much difference remains.
5. If you do not like it, [Undo](ui:room.undoBtn) brings back the earlier setting.

## What does it change?
- It delays the speaker that arrives earlier and lowers the louder one. It never boosts anything.
- It uses the [Channels and dither](ui:os.title) module, where you can also see the numbers.
- If you already had a setting there, the measured value replaces the difference between the two sides. What both sides share, such
  as a delay set for the subwoofer or a lower level, stays.
- It stays in place after you apply or undo the room correction.

## What will you hear?
For some people the change is obvious, for others barely noticeable. It depends on the room and the placement.

## Common mistakes
- **The microphone was not at your seat for the first point.** Even 5 centimeters sideways matters.
- **The microphone pointed at one speaker.** Turn it upwards.
- **It also applies to headphones.** Save it in the speakers’ profile as [Full chain](ui:chainp.tag), and use a separate profile
  for the headphones.
- **You set up the subwoofer and aligned afterwards.** Check the subwoofer alignment again.

## When does the program not recommend it?
- If one speaker is probably wired in reverse. Check the cables first.
- If the measurement was noisy.
- If the difference is too large to come from placement.

## Limits
- It is for one seat: elsewhere the difference may even be larger.
- If one speaker stands in a corner and the other in the open, reflections can still pull the image to one side.
- While it is on, the sound is not bit-perfect.
- Above 384 kHz the program does not process the sound, so the alignment has no effect there either.
- It does not appear for phone measurements, for measurements loaded from a file, or with an active crossover.
