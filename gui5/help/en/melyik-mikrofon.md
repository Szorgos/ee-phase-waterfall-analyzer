---
id: melyik-mikrofon
title: "Which measurement microphone should you choose?"
lang: en
group: meres
order: 10
platforms: [linux, pi, windows, macos]
keywords: [measurement microphone, UMIK-1, UMIK-2, iMM-6, iMM-6C, UMM-6, serial number, buying]
phrases: [which microphone should I buy, measurement microphone recommendation, what microphone is good for measuring, I have no measurement microphone, USB microphone for room measurement]
related: [mikrofon-kalibracio, elso-szobameres, telefon-mikrofon]
checked: 7cfeec7
---

**In short:** buy a measurement microphone whose maker provides a calibration file for your own unit, based on its serial
number.

## Why does the serial number matter?
Even two microphones of the same type differ. The **calibration file** describes the errors of the microphone, and the program
subtracts them from the measurement. A file made for the type in general does not know how your unit differs.

## Some examples
| Type | Connection | Who is it for? |
| --- | --- | --- |
| miniDSP UMIK-1 | USB | For a computer. It measures at 48 kHz and has both a 0° and a 90° file. |
| miniDSP UMIK-2 | USB | For a computer, if you also need sample rates above 48 kHz. It has a 0° and a 90° file too. |
| Dayton Audio UMM-6 | USB (cable included) | For a computer. |
| Dayton Audio iMM-6C | USB-C | For a computer with a USB-C port. Small and easy to carry. |
| Dayton Audio iMM-6 | 3.5 mm four-pole jack | For a computer with a combined headphone and microphone (headset) socket. |

Each of them has a calibration file on the maker's website, based on the serial number. For the iMM-6C, select the iMM-6 type
on the maker's download page.

These are only examples. Another measurement microphone is fine too, if its maker calibrates each unit.

## Which way should the microphone point?
- **90° file:** point the microphone up, toward the ceiling. If you have a file like this, use it.
- **0° file:** point the microphone at the speakers.
- **Not sure which one you have?** Dayton Audio's product pages and guides do not say which direction the file is for. Ask the
  maker before you correct the treble based on the measurement.

The direction matters mostly in the treble. The file and the position of the microphone must always match.

## For a computer or a phone?
For a correction, connect the microphone to the computer. Measuring with a phone is experimental: you can only look at the
result, and no correction is made from it. Some phones cut the low notes even from a USB microphone.

## Steps once you have the microphone
1. Write down its serial number, and download its file from the maker's website.
2. Connect it to the computer, and on the [Tools](ui:nav.tools) page press [Open measurement](ui:meas.cardOpen).
3. Start a new measurement. In the first step, choose the microphone and load the file.

## Common mistakes
- **You buy an ordinary speech microphone.** It colours the sound on purpose, and there is no calibration file for it.
- **You load the file of another unit.** Check that the serial number matches.
- **You plug the jack microphone into a headphone output.** If the socket does not handle a microphone, the program gets no
  sound.
- **You choose a Bluetooth microphone.** It cannot be used for measuring.
