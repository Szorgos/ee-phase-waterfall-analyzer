---
id: elso-szobameres
title: "Your first room measurement"
lang: en
group: kezdo
order: 3
platforms: [linux, pi, windows, macos]
keywords: [room, microphone, calibration, bass, speakers, correction]
phrases: [my room booms, boomy bass in the room, tune speakers to my room, how to measure]
related: [melyik-mikrofon, korrekcio-beallitasai, telefon-mikrofon, brumm-zaj, profil-mentese]
checked: 8362dfa
---

**In short:** the program plays a test sound, records it with a microphone and shows what your room does to the sound.

## What is it for?
A room makes some low notes louder and others weaker. That is why the bass can boom in one spot and vanish in another. The
measurement shows this as a curve, and the program suggests a correction.

## When to use it
For speakers, if you usually sit in the same place. Measure again after rearranging the room or moving a speaker. It is
not meant for headphones.

## What do you need?
- A measurement microphone, ideally with its own **calibration file**. This file describes the microphone's own errors.
- A microphone stand, silence and about a quarter of an hour.

A Bluetooth microphone cannot be used. A laptop's built-in microphone gives only a rough picture.

## Steps
1. Turn off the system's sound enhancements for the microphone (noise suppression, automatic gain).
2. Put the microphone at your listening spot, at ear height, pointing up. This needs the 90° calibration file.
3. On the [Tools](ui:nav.tools) tab press [Open measurement](ui:meas.cardOpen), then
   [Start the first measurement…](ui:meas.emptyStart).
4. **Step one:** choose the microphone and load the calibration file. Then press [Next](ui:rw.navNext).
5. **Step two:** press [Start test tone](ui:rw.levelStart). Begin quietly and raise the volume until the program shows
   [good level](ui:rw.levelOk).
6. **Step three:** press [Start measurement](ui:rw.startSweep) and stay quiet. You first hear some quiet noise and a soft
   chirp, then the sound that runs from low to high, and finally another soft chirp.
7. Measure at 2–4 more points, moving the microphone slightly around the listening spot.
8. Look at the suggestion in the result, then press [Apply Correction](ui:room.applyBtn). If you measured without a
   calibration file, first press [Sound-keeping target (recommended)](ui:rw.preserveRecBtn): it corrects the strong
   peaks and the difference between the two speakers, and does not set the tone.
9. Play music you know well and switch on the [Result](ui:meas.page.result) page, below the charts, with the [Original](ui:res.listen.original) and [Corrected](ui:res.listen.corrected) buttons. If you don't like it:
   [Undo](ui:room.undoBtn).

If the test sound is too loud, the [Emergency stop](ui:rw.emergencyStop) button stops it.

**If you have measured before:** the measurement is kept, even after closing the program. With
[New measurement…](ui:meas.new) the program asks [Where should the new measurement go?](ui:meas.appendLegend) You can add
it to the existing ones or start a [New measurement series](ui:meas.appendNo). The choice also says how many points will be
deleted. The old points are deleted only when the new measurement completes successfully. The program warns about
measurements older than 30 days.

Measuring with a phone is **experimental**: you can only look at the result, no correction is made from it, and the phone
app for it has not been released yet. See the article Your phone as a microphone.

## What will you hear?
Typically the bass booms less and sounds more even. The difference varies from room to room. At first there may seem to be
too little bass, because you are used to the boost.

## Common mistakes
- **Measuring only one point.** The result is then true only for that spot. 3–5 points are better.
- **The wrong calibration file.** With the microphone pointing up, the 0° file gives a wrong result.
- **Your own EQ settings are gone.** The correction replaces the current equaliser setting. Save it to a profile first.

## Limits
- The program mainly cuts peaks below 500 Hz, that is, in the bass. It boosts by 3 dB at most, and adjusts only gently
  above 500 Hz. (dB measures a difference in loudness; 3 dB is easy to hear.)
- If a low note almost disappears in your room, boosting it does not bring it back. Moving the speaker or the listening
  spot helps there.
- From the two chirps the program notices if playback stalled, and corrects a small difference between the clocks of the
  microphone and the sound card. It does not notice a stall of a few milliseconds. If a chirp cannot be heard (for example
  only a subwoofer is playing), the measurement goes on without this check.
- It does not remove echo; that takes carpets, curtains, furniture or sound absorbers.
- Room measurement is experimental: check the suggestion with your own ears too.
