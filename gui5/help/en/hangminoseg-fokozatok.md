---
id: hangminoseg-fokozatok
title: "Sound quality tiers"
lang: en
group: hangzas
order: 17
platforms: [linux, pi, windows, macos]
keywords: [quality, tier, latency, processor load, video, live cap]
phrases: [best quality, which quality level should I choose, better sound or less delay]
related: [video-kesik, terhelesjelzo, parametrikus-eq]
checked: cad1727
---

**In short:** one button decides what matters more: low delay, or more precise calculation.

## What is it for?
The EQ, the limiter and a few other modules can calculate with different precision. The tier sets them together. It does
not change levels, curves or which modules are on (except Best, see below).

## When to use it
- [Low load](ui:sq.tierLow): for video, calls and weak computers.
- [Balanced](ui:sq.tierBalanced): for everyday use, with longer filters.
- [Best](ui:sq.tierBest): for listening to music, if your computer can cope.

## Steps
1. On the [Tools](ui:nav.tools) tab, press [Open](ui:sq.openBtn) on the [Sound Quality](ui:sq.title) card.
2. In the [Tier](ui:sq.tierLabel) row, choose the one that suits you.
3. Look at the [Latency](ui:sq.latencySection) section.
4. If it does not suit you: [Revert to previous tier](ui:sq.undoBtn).

The [Live latency cap](ui:sq.cap.title) is set here too. It limits the delay for other programs' sound. In
[Automatic](ui:sq.cap.mode.auto) mode it is short for known video players and long for music. It does not recognise the
browser: if you watch video there, choose [Always short](ui:sq.cap.mode.short).

## What will you hear?
On most computers and with most music the difference is small. The higher tier's delay shows with video: lips and sound can
drift apart.

## Common mistakes
- **Best tier with video.** Choose a lower tier, or Always short.
- **The [Custom](ui:sq.badgeCustom) label.** It means you also changed a module by hand. Choosing a tier overrides it.

## Limits
- Best switches on the Channels module only if no level, polarity or delay is set there. It then adds noise-shaped dither
  to the output (very quiet noise that evens out rounding errors).
- For upsampling, the tier only sets the filter quality, not the target rate.
- The live latency cap is not available on Windows.
