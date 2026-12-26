---
id: melynyomo-illesztese
title: "Subwoofer alignment (2.1)"
lang: en
group: meres
order: 7.8
platforms: [linux, pi, windows, macos]
keywords: [sub, subwoofer, crossover, phase, boom, cutoff, 2.1, slope, alignment]
phrases: [how to set up my subwoofer, boomy bass, where to set crossover, 0 or 180 degree phase, match sub to speakers]
related: [elso-szobameres, eredmeny-oldal, szobarajz, gorbek-olvasasa]
checked: f5511150
---

**In short:** in five steps you measure your speakers and your subwoofer separately, then the program tells you where to
turn the knobs on your subwoofer (crossover, volume, and slope if available), and compares 0° and 180° phase with two
short measurements. **This feature is experimental; the program does not change anything in your audio chain or on the
subwoofer.**

## What is it for?
When a subwoofer and main speakers play together, the overlap can easily cause boomy peaks or cancellations. The
[Subwoofer](ui:meas.page.subalign) tab helps find the smoothest transition while keeping the subwoofer from becoming
localisable.

## Steps
1. **[1. Preparation](ui:subalign.step.1):** answer whether the speakers are fed from the subwoofer's high-pass output,
   whether the subwoofer has a slope switch, and set how high the subwoofer may play (default: 70 Hz). Place the
   measurement microphone at the listening position and run [Start level check](ui:subalign.s1.levelStart).
2. **[2. Speakers](ui:subalign.step.2):** switch off or turn down the subwoofer and measure only the speakers. The
   program estimates the speaker low cutoff.
3. **[3. Subwoofer](ui:subalign.step.3):** mute the speakers, turn the subwoofer back on, and measure. The program
   checks that only the subwoofer played; if the speakers were still playing or the sub was already playing in step 2,
   it tells you exactly what went wrong and lets you retry.
4. **[4. Suggestion](ui:subalign.step.4):** the chart shows the expected green band, target curve, speaker low cutoff
   and suggested crossover. Moving the upper-limit slider recalculates immediately. Set the physical knobs on your
   subwoofer accordingly.
5. **[5. Verification](ui:subalign.step.5):** turn the speakers back on and run two together measurements at 0° and
   180° phase. The program tells you which setting works better. Afterwards, press
   [Continue to room correction](ui:subalign.goToRoom) to run full room correction.

## Good to know
- **Your speakers are not protected** unless they are connected through the subwoofer's high-pass output: they still
  receive all low frequencies. If your subwoofer has a filtered output, using it is recommended.
- **Phase is never guessed from calculation**, because separate measurements do not share a phase reference. Only the
  two together measurements decide between 0° and 180°.
- **Phone microphone:** a phone mic can roll off deep bass, so a real measurement microphone is recommended.
- **Leaving mid-measurement:** switching away or closing aborts an active sweep cleanly while keeping completed steps
  within the session.
