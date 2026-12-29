---
id: korrekcio-beallitasai
title: "Correction settings"
lang: en
group: meres
order: 3
platforms: [linux, pi, windows, macos]
keywords: [correction, target curve, bass, treble, headroom, A/B]
phrases: [too much or too little correction, settings of room correction, how much bass to keep]
related: [eredmeny-oldal, elso-szobameres, ellenorzo-meres, profil-mentese, preamp-tulvezerles]
checked: 8362dfa
---

**In short:** after measuring, this is where you decide what the correction should be before applying it.

## What is it for?
The measurement shows what the room does. With the settings you say how you want it to sound, and the program calculates
correcting filters (EQ, or equaliser bands) for it. This is the [Room correction (EQ)](ui:meas.eqTitle) section in the side panel.

## When to use it
After a measurement, if the suggestion sounds too thick, too thin or you do not like it.

## Steps
1. If you measured both channels, set [Correction mode:](ui:rw.modeLabel) to
   [Per-channel (recommended)](ui:rw.modeSplit) or [Shared correction](ui:rw.modeCommon).
2. Shape the target curve (the sound you want) with the [Bass](ui:rw.bass) and [Treble](ui:rw.treble) sliders.
3. [Headroom Margin](ui:rw.headroom) is the room the program leaves for boosting.
4. In the [Suggested filters](ui:rw.filtersTitle) list you can switch bands on and off one by one.
5. Press [Apply Correction](ui:room.applyBtn); it is also available from the [Listen](ui:res.listen.title) card.
6. Compare on the [Result](ui:meas.page.result) page with the [Original](ui:res.listen.original) and [Corrected](ui:res.listen.corrected) buttons. If you don't like it: [Undo](ui:room.undoBtn).
7. If it is good: [Save as Profile](ui:room.saveProfileBtn).

Under [Advanced details ▼](ui:rw.advancedToggle) you can also choose another target curve, smoothing and knee frequency
(the border between bass and treble).

## What will you hear?
Less booming and more even bass. Under [Listen](ui:res.listen.title) you can hear the difference.

## Common mistakes
- **Your own EQ bands disappear.** Applying replaces them, so save them to a profile first.
- **The switches do nothing right away.** They take effect only with Apply Correction.
- **One speaker is louder.** The program tells you but does not correct it; use the volume balance.

## Limits
- No correction is made from a series measured with a phone microphone.
- The program mainly cuts peaks below 500 Hz. It boosts by 3 dB at most in total.
- With the [Keep the sound (room problems only) – works with basic mics too](ui:rw.targetPreserve) target, bass, treble and knee cannot be changed.
- If the correction needs a preamp cut (lowering the whole sound), the program also switches on the limiter to prevent
  distortion.
- The [Subsonic cut](ui:subrec.title) suggestion never switches on by itself.
