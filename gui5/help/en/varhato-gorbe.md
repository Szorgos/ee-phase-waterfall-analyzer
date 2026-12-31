---
id: varhato-gorbe
title: "Expected curve: what does the correction promise?"
lang: en
group: hangzas
order: 5.5
platforms: [linux, pi, windows, macos]
keywords: [expected curve, filter file, convolver, target band, calculated]
phrases: [what does expected mean on the graph, what will the filter file do in my room, the filter effect is missing from the graph]
related: [celgorbe-profil, convolver, eredmeny-oldal, grafikon-kezelese]
checked: be48442d
---

**In short:** from your measurement and the correction, the graph calculates what you would hear in the room. This is a
calculation, not a new measurement.

## What is it for?
The EQ curve alone only shows what the program changes. The **expected curve** tells more: it adds the correction to the
measured room, so you can see whether you get closer to the target.

## What do you need?
- For speakers: a room measurement, and a target curve made for rooms. With a headphone target the room measurement is not used.
- For headphones: a profile loaded from the AutoEq list. If a raw measurement exists, it comes with the profile.
- A correction: EQ bands, or a filter file in the [Convolver](ui:mod.convolver) module.

## Steps
1. Open the [Sound](ui:view.sound) page, and choose the [Equalizer](ui:mod.eq) module.
2. In the row above the graph, choose a target curve at [Target](ui:eqTarget.btn).
3. In the same row you can switch what is shown: [Measured](ui:eqTarget.measured), [Target](ui:eqTarget.btn),
   [Expected result](ui:eqTarget.expected), [EQ curve](ui:eqTarget.eqCurve). For headphones the EQ curve and its handles are
   hidden at first.

## With headphones: measured, target and error
These can then be switched above the graph:

- [Measured (raw)](ui:eqTarget.measuredRaw): the headphone measurement without correction.
- [Target](ui:eqTarget.btn): the chosen target curve.
- [Error](ui:eqTarget.diff): how far the measured curve is from the target, drawn as a [Line](ui:eqTarget.diffLine) or an
  [Area](ui:eqTarget.diffBand).
- [EQ curve](ui:eqTarget.eqCurveShort) and [After EQ](ui:eqTarget.after): the shape of the correction and the expected result.
- [Smoothed](ui:eqTarget.smoothed): evens out the small wiggles of the measured curve.

The numbers appear under the mouse pointer, and the source names who measured. With a filter file the result is called
[Expected result](ui:eqTarget.expected).

For a ready-made headphone EQ the target it was made for is shown by default. A line under the graph tells you if that is
not known, if you chose another one, or if the EQ was made for other ear pads or another version;
[Make an EQ for this target](ui:eqFor.make) calculates one of your own for the chosen target.

## What does the label mean?
- [Expected: measured + EQ](ui:eqTarget.expectedBadge) – the measurement and your current EQ bands together.
- [Expected: measured + filter (calculated, not re-measured)](ui:eqTarget.expectedConv) – the measurement and the loaded
  filter file together.
- [Measured curve without the filter: the interface has no data for this filter. Load the filter file again to see the expected curve.](ui:eqTarget.expectedConvNoData)
  – the filter still works; it is only missing from the drawing.

## If you cannot see the effect of the filter
The program can only draw a filter that you loaded in this window since you last opened it. There is no curve for a filter
that came back from a profile. Load the file again in the Convolver panel with [Browse WAV / IRS...](ui:cv.browse), and the
curve appears.

## What will you hear?
Nothing. This is only a picture; the correction is what changes the sound.

## Common mistakes
- **You take the headphone curve for your own pair.** Another pair was measured; yours may differ.
- **You take it for a measurement.** Reality can differ. For a sure answer, use
  [Verification measurement…](ui:verify.openBtn) in the measurement view.
- **You compare with an old measurement.** If you have rearranged the room since then, the expected curve is not true either.

## Limits
- With a four-channel filter file the program draws only the left–left and right–right paths, not the crossed ones.
- The curve is on the graph of the Equalizer. If you choose the Convolver module, you see the waveform of the filter there.
