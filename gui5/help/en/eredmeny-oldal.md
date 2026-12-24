---
id: eredmeny-oldal
title: "The Result page: what will the correction do?"
lang: en
group: meres
order: 1.5
platforms: [linux, pi, windows, macos]
keywords: [result, average deviation, calculated, before, after, volume]
phrases: [what does average deviation mean, how much does the correction help, what is a calculated curve, why is it quieter after correction]
related: [korrekcio-beallitasai, ellenorzo-meres, gorbek-olvasasa, elso-szobameres]
checked: 2b20168
---

**In short:** here you see side by side what you measured and what to expect from the suggested filters. The second one is
calculated, not measured.

## What is it for?
After a measurement, this page helps you decide whether you want the correction. The program brings you here when you open
the measurement from the [Tools](ui:nav.tools) page.

## What do you see?
- [Measurement steps](ui:res.steps) in the side panel: how far you are with the measurement. Clicking a step opens that part of the
  measurement window.
- [Average deviation from the target](ui:res.dev): two numbers in dB, before and after. See below what they mean.
- [Cost of the correction:](ui:res.cost) how much quieter the music gets, so that the boosts do not distort. You can
  change it with the [Headroom Margin](ui:rw.headroom) slider.
- [Before](ui:res.before): what the microphone measured.
- [After (calculated)](ui:res.after): the same curve, calculated with the suggested filters that are switched on.
- **Suggestion cards:** [Simple](ui:res.card.simple) puts filters into the EQ, [Detailed](ui:res.card.detailed) loads a filter file into the
  Convolver. If your engine only knows one of them, you see one card. The one the program recommends may carry the
  [Recommended](ui:res.card.recommended) mark.

## What does the average deviation mean?
It tells how many dB the curve is away from the target curve on average. Deviations up and down count the same. Low and
high octaves also have the same weight. The calculation goes up to 16 kHz; the line below the number shows where it starts.

The smaller it is, the closer the sound is to the target. **Zero is not the goal:** the program leaves deep dips unfilled on
purpose, and it changes the high notes only slightly.

## What is measured and what is calculated?
The Before curve and its number come from the measurement. The After curve and its number are **calculated**: the program
adds the effect of the filters to the measured curve. Reality can differ. A
[Verification measurement…](ui:verify.openBtn) shows what really happened.

## Steps
1. Look at the two numbers and the two curves. If you measured both speakers, you can look at each side separately.
2. If you see two cards, choose one with [Choose this](ui:res.card.pick). If you don't know which you need, stay with the recommended one.
3. Press [Details and apply](ui:res.simple.details). The side panel opens, and the apply button is there.
   [Apply Correction](ui:room.applyBtn) is also available from the [Listen](ui:res.listen.title) card.
4. Under [Listen](ui:res.listen.title) listen to the difference.

## Common mistakes
- **You look only at the number.** Very different curves can give the same number. Wide humps matter the most.
- **The louder one seems better.** If the two have different volume, the program tells you. Make them equally loud.
- **You cannot switch between the two sounds.** If the switch does not work, apply the correction first.

## Limits
- No correction is made from a phone measurement.
- The number comes from the measurements at one listening spot. It is not true for other parts of the room.
