---
id: grafikon-tartomany
title: "Setting the range of a measurement graph"
lang: en
group: meres
order: 1.9
platforms: [linux, pi, windows, macos]
keywords: [range, graph, scale, zoom, axis, measurement]
phrases: [I only want to see the bass, change the scale of the graph, show 10 Hz to 200 Hz, the measurement does not fit in the picture]
related: [gorbek-olvasasa, zaj-zenges, meres-vizeses, grafikon-kezelese]
checked: b7e9c07
---

**In short:** with the [Range](ui:chart.range) button you decide from where to where the graph shows frequency, level and time.

## What is it for?
If you only care about the bass, the full picture is too small for it. It is also good for comparing two measurements with
exactly the same scale.

## Steps
1. On the [Tools](ui:nav.tools) page press [Open measurement](ui:meas.cardOpen), and choose a graph.
2. Press the [Range](ui:chart.range) button above it.
3. Type in the [Lowest](ui:chart.range.min) and the [Highest](ui:chart.range.max) value. The picture follows at once.

Only the fields that make sense for that graph appear. Time, for example, is there only when the graph also shows time.

## Quick buttons
- [Bass (10–200 Hz)](ui:chart.range.bass): the range where rooms ring.
- [Full (20 Hz – 20 kHz)](ui:chart.range.full): the full audible range.
- [Fit to measurement](ui:chart.range.fit): the picture adapts to the visible curves.
- [Reset](ui:chart.range.reset): the original range comes back.

The Bass and the Full button are only on graphs that show the full range of sound.

## The mouse sets the same thing
On the flat graphs you can also zoom with the wheel. The program changes the same range, so the fields always show what you see. If the wheel does
not zoom, hold down the Ctrl key while turning it. When zoomed in, you can also drag the picture with the mouse. A double-click brings back the full view. On the three-dimensional waterfall the wheel zooms the
viewpoint and does not change the range.

## What does the program remember?
- What you set in the [Range](ui:chart.range) window stays, separately for each graph. Zooming with the wheel alone lasts until you close the
  program.
- The [Before](ui:res.before) and the [After (calculated)](ui:res.after) graph share one range, so that you can compare them.
- The range you set also applies to the picture, the table and the export.

## What will you hear?
Nothing. Only the picture changes, not the measurement or the correction.

## Common mistakes
- **The curve has disappeared.** You set a range where there is no data. Press the [Reset](ui:chart.range.reset) button.
- **The field shows an error.** The lowest value cannot be above the highest, and the two cannot be too close together. As long
  as the number is wrong, the graph does not change.
- **The curve looks flat.** The range of the level is very wide. On a narrower scale the same curve looks much more wavy.

## Limits
- On the phase graph, the vertical axis cannot be changed.
- Below 20 Hz you do get a picture, but the test sound does not reach that low, so that part is not reliable.
