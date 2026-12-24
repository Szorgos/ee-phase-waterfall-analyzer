---
id: convolver
title: "Convolver: correction from a sound file"
lang: en
group: hangzas
order: 5
platforms: [linux, pi, windows, macos]
keywords: [convolver, impulse response, IR, WAV, IRS, room correction]
phrases: [load a correction file, room correction made in another program, irs file, reverb file]
related: [varhato-gorbe, elso-szobameres, parametrikus-eq, preamp-tulvezerles]
checked: 8362dfa
---

**In short:** the Convolver applies a ready-made sound change, stored in a file, to your music.

## What is it for?
The effect of a room, a pair of headphones or a filter can be described in a short sound file. This is called an
**impulse response**, or **IR**. It is like a fingerprint. The Convolver applies this file to every sound that passes through it.

## When to use it
- If a room measurement program gave you a finished **correction filter** as a WAV or IRS file.
- If someone has made such a file for your headphones.

If you use Aqulify's own room measurement, you don't need this: it writes the correction into the EQ.

## Steps
1. Open the [Sound](ui:view.sound) page and choose the [Convolver](ui:mod.convolver) module.
2. Turn the volume down. An unknown file can be surprisingly loud.
3. Press [Browse WAV / IRS...](ui:cv.browse) and choose the file. The picture shows what is in it.
4. The module turns on by itself when the file loads. You can turn it off with its switch at any time.
5. Turn the volume back up and switch between [Processed](ui:ab.processed) and [Original](ui:ab.original).

If you only want to try it out, [Sample room (48k)](ui:cv.sampleRoom) and [Sample headphone](ui:cv.sampleHp) each load an
example file. They were not made for your room or your headphones.

To keep the filter, save it into a profile with [Save as new profile](ui:preset.saveAs); see the article Saving a setting
and linking it to a device.

## What do the settings mean?
- [IR width](ui:ctl.irWidth) – how different the left and right sides should be. 100% is the original.
- **Autogain** – evens out the loudness of the file so it is not too loud or too quiet. Leave it on.
- **Dry** and **Wet** – the balance of the original and the changed sound. For correction, only Wet should play; this is the
  default.

## What will you hear?
Whatever is in the file: a more even sound with a correction, an echo with the sound of a hall.

## Common mistakes
- **The music has an echo.** You loaded a raw recording of the room, not a correction. Export the correction filter from the
  measurement program.
- **You are correcting twice.** If the file already contains the correction, don't have the same one in the EQ as well.
- **The program says a file is missing.** You imported a profile that refers to another file. Load that file
  as well, with the [Browse WAV / IRS...](ui:cv.browse) button.

## Limits
- On Windows, from 5.3.0 the Convolver's calculations get priority, so that they do not make the sound stall on a busy
  computer.
- It accepts files with one, two or four channels.
- At 48 kHz, a file can be up to about 5.5 seconds long. This is plenty for correction.
- If the file itself contains a delay, the sound is delayed by the same amount. This can be a problem with video.
