---
id: tobb-kimenet-keresztvalto
title: "Multiple outputs and crossover"
lang: en
group: hangzas
order: 15
platforms: [linux, pi, macos]
keywords: [several sound cards, zone, crossover, subwoofer, tweeter, delay]
phrases: [two sound cards at once, subwoofer on a separate output, play in several rooms, active speakers]
related: [hangutankenti-eq, mono-melyvagas, kizarolagos-mod-asio]
checked: 8362dfa
---

**In short:** you can send sound to 2–4 sound cards at once. Either each plays with its own settings, or each gets a part
of the sound.

## What is it for?
- **Independent zones:** each output has its own complete sound settings. For example, headphones with their own profile
  and speakers with room correction.
- **Active crossover:** the program splits the sound into low and high (or more bands) and sends each band to a different
  output. For example, a subwoofer and small speakers.

## When to use it
If you have several sound cards or DACs (a DAC turns the digital signal into analogue sound) and want to use them all at
once.

## What do you need?
Linux, Raspberry Pi or macOS, and at least two output devices. This feature is not available on Windows.

## Steps
1. On the [Sound](ui:view.sound) tab, open the [Outputs](ui:mo.tab) module in the module list.
2. Choose the [Mode](ui:mo.mode): [Independent zones](ui:mo.modeZones) or [Active crossover](ui:mo.modeXover).
3. Set the [Number of outputs](ui:mo.count). Output 1 is the device you chose under
   [Settings](ui:nav.settings) → [Device](ui:dev.tabDevice).
4. For the other outputs, pick a device in the [Sound card](ui:mo.device) list and switch it on.
5. **Crossover:** choose the [Slope](ui:mo.slope) and fill in [Crossover points (Hz)](ui:mo.xover).
6. You can adjust each output: [Gain](ui:mo.gain), [Delay](ui:mo.delay) and [Invert polarity](ui:mo.invert).
7. **Zones:** press [Edit](ui:mo.edit) to choose which output you are adjusting.

## What will you hear?
With zones, each output plays with its own settings. With the crossover, each speaker gets only the range meant for it.

## Common mistakes
- **An unprotected tweeter.** Full-range sound can reach it, for example when the program exits or the crossover is off.
  On macOS the built-in player also plays at full range, because the crossover does not affect it.
  Wire a protection capacitor in front of it (a part that blocks the low notes), and try it quietly first.
- **Not noticing that you are editing another output.** The [Editing output:](ui:mo.editing) label shows it.

## Limits
- On Linux, outputs 2–4 are not synchronised with the first one to the sample.
- If you unplug the sound card of outputs 2–4, that output goes silent. On Linux and macOS with the crossover on,
  unplugging the main card silences every output until the card is back (not yet tried with a real sound card on macOS).
- A saved crossover is restored at startup (if restoring is on); independent zones stay off until restored.
- On macOS this does not affect the built-in player right now; it does affect other programs' sound.
