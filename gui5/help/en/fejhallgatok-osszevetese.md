---
id: fejhallgatok-osszevetese
title: "Comparing headphones"
lang: en
group: eszkozok
order: 2
platforms: [linux, pi, windows, macos]
keywords: [comparison, headphones, in-ear, measurement, buying]
phrases: [which headphones should I buy, compare two headphones, difference between two earphones]
related: [kesz-profil-fejhallgatohoz, celgorbe-illesztes]
checked: 15b7bf5
---

**In short:** it draws the measured curves of up to three headphones on top of each other, so you can see how they differ.

## What is it for?
It is hard to imagine from a description what “warm” or “sharp” sound means. The curves show which one gives more bass, and
which one has treble that stands out.

## When to use it
Before buying, or if you want to understand why your two headphones sound different.

## Steps
1. On the [Tools](ui:nav.tools) page, on the [Headphone comparison](ui:hpc.cardTitle) card, press
   [Open comparison](ui:hpc.cardOpen).
2. In the [Model catalog](ui:hpc.catalogTitle) section, search for the first model and click it.
3. Add the second one, and a third if you like.
4. Look at the curves. Bass is on the left, treble on the right. The band shows the target, a balanced sound.
5. With [Compute correction](ui:hpc.computeFit) you can see how far an EQ could improve each model.

The [Active EQ](ui:hpc.activeEqBtn) button draws your current EQ setting onto the curve. It only appears for the
headphones you made a profile for with [Fit to my target](ui:hpc.fitBtn).

## What will you hear?
Nothing, this is only a drawing. Your current sound does not change.

## Common mistakes
- **You compare curves from different measurement rigs.** A rig is an artificial ear. With another ear, even the same
  headphones give a different curve. Under each model the list shows who measured it, and often the rig too. Pick
  matching ones; you can also type the measurer's name in the search box.
- **You draw conclusions from small teeth.** Above 8 kHz the curve changes a lot just from how the headphones sit.
- **You compare over-ear headphones with in-ears.** They have different targets, so the two curves can't be compared
  directly.

## Limits
- The curve shows the tone. It does not show comfort, sense of space or loudness.
- The measurements were made by other people, on one unit each. The program downloads them, so you need the internet.
- You can load your own measurement with [Own file…](ui:hpc.uploadOwn), from a .txt or .csv file.
