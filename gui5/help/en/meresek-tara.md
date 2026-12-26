---
id: meresek-tara
title: "Measurement store: old measurements and comparing them"
lang: en
group: meres
order: 7.8
platforms: [linux, pi, windows, macos]
keywords: [old measurement, saved measurement, comparison, compare, archive, reopen]
phrases: [where are my old measurements, compare two measurements, what did the panel improve, save a measurement]
related: [elso-szobameres, eredmeny-oldal, szobarajz, gorbek-olvasasa]
checked: 200b22f2
---

**In short:** every room measurement is kept automatically. You can open any of them again, and draw two on top of each other to see
what has changed.

## Where do I find it?
On the [Tools](ui:nav.tools) page press [Open measurement](ui:meas.cardOpen), then choose [Measurements](ui:meas.page.archive) at the
top.

## Comparing two measurements
1. Click a measurement in the list: this becomes A.
2. Click another one: this becomes B. The [Swap](ui:arch.swap) button exchanges the two.
3. The upper graph shows both curves, the lower one the [Difference](ui:arch.diff).

Three numbers sum up the change: where the difference is the biggest, how much closer the curve got to the target, and how the decay time
at 1 kHz changed. What cannot be calculated from the two measurements is not shown.

**For a good comparison** put the microphone in the same place, use the same volume, and change only one thing at a time. The program
aligns both curves at the midrange, so you see the change of tone, not of loudness.

## Opening an old measurement
The [Open](ui:arch.open) button loads the measurement together with its detailed recording. The analyses, the decay and the correction
then work with it. Your current measurement goes into the store as well.

## Name, save, delete
- New measurements are stored without a name, with their date. Give them one with [Rename…](ui:meas.rename).
- [Save to file](ui:arch.export) writes the curves into a text file.
- [From file…](ui:arch.fromFile) opens a complete measurement you saved to a file earlier (.json).
- The program never deletes a measurement by itself. What you delete cannot be recovered.

## Common mistakes
- **Two different microphones.** Then the difference may come from the microphones, not only from the room.
- **Several things changed at once.** You cannot tell which one caused what.
