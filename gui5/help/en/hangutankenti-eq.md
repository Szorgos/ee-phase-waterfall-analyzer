---
id: hangutankenti-eq
title: "Per-way EQ"
lang: en
group: hangzas
order: 16
platforms: [linux, pi, macos]
keywords: [crossover, way, EQ, subwoofer, band, speaker]
phrases: [separate tone for the subwoofer, separate settings for each driver, tweeter own eq]
related: [tobb-kimenet-keresztvalto, parametrikus-eq, preamp-tulvezerles]
checked: cad1727
---

**In short:** with an active crossover, each speaker can have its own small equaliser (EQ).

## What is it for?
The shared EQ affects every speaker. The per-way EQ affects only the one you set it for. A "way" is one band of the
crossover: low, mid or high. For example, you can tame a booming subwoofer here.

## When to use it
When the [Active crossover](ui:mo.modeXover) already works and just one speaker sounds odd.

## What do you need?
Linux, Raspberry Pi or macOS with several outputs. See Multiple outputs and crossover.

## Steps
1. In the [Outputs](ui:mo.tab) module, set [Mode](ui:mo.mode) to [Active crossover](ui:mo.modeXover).
2. At the output you want, press [EQ](ui:way.editBtn).
3. Press [+ Add band](ui:way.addBand).
4. Choose a type: [Bell](ui:way.typeBell) for a narrower range, [Low shelf](ui:way.typeLowShelf) for the bass,
   [High shelf](ui:way.typeHighShelf) for the treble.
5. Set the frequency (pitch), the gain (loudness, dB) and Q (how wide the change is).
6. Compare with the [Enabled (A/B)](ui:way.enable) switch.
7. To start over: [Reset](ui:way.reset).

## What will you hear?
Only that speaker's tone changes. The graph shows the [Current way](ui:way.legendWay) and the
[Combined sum](ui:way.legendSum) curves.

## Common mistakes
- **Setting everything here instead of in the shared EQ.** What concerns the whole sound belongs in the shared EQ.
- **Boosting a lot.** With the limiter off (the limiter holds back peaks that are too loud) the output can distort. Cut
  instead.

## Limits
- At most 10 bands per way, with boost up to +6 dB.
- Frequency 20–20000 Hz, gain −18 to +6 dB, Q 0.3–10.
- Changes take effect at once; there is no separate Apply button.
- In independent zones mode this EQ is hidden, but the setting is kept.
