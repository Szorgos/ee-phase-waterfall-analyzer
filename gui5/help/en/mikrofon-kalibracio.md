---
id: mikrofon-kalibracio
title: "Microphone calibration"
lang: en
group: meres
order: 2
platforms: [linux, pi, windows, macos]
keywords: [microphone, calibration, 90 degrees, cal, serial number]
phrases: [file that came with my microphone, where to load the microphone file, missing calibration]
related: [melyik-mikrofon, elso-szobameres, telefon-mikrofon, gorbek-olvasasa]
checked: 8362dfa
---

**In short:** the calibration file describes the errors of your microphone, and the program subtracts them from the
measurement.

## What is it for?
No microphone is perfectly accurate. If yours hears treble 3 dB too quietly, then without calibration the program thinks your
speaker is weak in the treble. The file puts this right.

## When to use it
Always, if there is a file like this for your microphone. Makers of measurement microphones provide it by serial number,
usually on their website. If you do not have a microphone yet, see: Which measurement microphone should you choose?

## Steps
1. Get the file from the maker. If there are several, choose the **90°** one: the microphone points up during the
   measurement.
2. On the [Tools](ui:nav.tools) page press [Open measurement](ui:meas.cardOpen), and start a new measurement.
3. In the first step, choose the microphone.
4. Under [Calibration for this microphone](ui:mcal.title), press [Upload a file…](ui:mcal.upload). The accepted endings are
   .cal, .txt, .frd and .csv.
5. If the program shows a serial number, compare it with the one on the microphone.

You only need to load the file once. Next time the program uses it for this microphone by itself, even when you control it
from a phone.

For the phone's own microphone you can also bind a calibration in the phone app. Measuring with a phone is experimental, however, and no correction
is made from it; see: Your phone as a microphone.

## What will you hear?
Nothing directly. The correction becomes more accurate, mostly in the treble and in the deepest bass.

## Common mistakes
- **A 0° file for a microphone that points up.** It gives a wrong result in the treble.
- **The file of another unit.** Even two microphones of the same type differ, which is why the serial number matters.
- **You changed microphones.** Each microphone needs its own file. You can also pick an earlier one from the
  [Calibration from the store](ui:mcal.pick) list.
- **Changing the calibration halfway through a measurement.** The average of old and new points will not be reliable. Start a
  new series.

## Limits
- One file can be up to 256 KB, and the store holds 64 of them.
- You can measure without a file too. In that case press [Sound-keeping target (recommended)](ui:rw.preserveRecBtn) in
  the result, because it does not set the tone.
