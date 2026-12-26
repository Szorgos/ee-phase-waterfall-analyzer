---
id: auto-profil
title: "Auto Profile: switching by itself"
lang: en
group: eszkozok
order: 5
platforms: [linux, pi, windows, macos]
keywords: [automatic, profile, switching, Bluetooth, DAC, headphones]
phrases: [switch settings by itself, different settings for headphones and speakers, change automatically when I plug in]
related: [profil-mentese, hangeszkoz-puffer, kesz-profil-fejhallgatohoz]
checked: 8288b38
---

**In short:** when you change from headphones to speakers, the program loads the matching profile by itself.

## What is it for?
A setting made for headphones can sound bad on speakers. Auto Profile watches where the sound is playing and changes the
profile, so you don't have to think about it.

## When to use it
If you use at least two sound devices and have a profile for each.

## Steps
1. On the [Tools](ui:nav.tools) page, under [Auto Profile](ui:profile.autoSwitch), press
   [Configure rules](ui:tools.btnAutoProfile).
2. Turn on automatic switching.
3. Choose a profile for each kind of device: headphones, speakers, external USB DAC, Bluetooth.
4. Where you don't need a separate profile, leave [(Not assigned)](ui:profile.unassigned).

## For one particular device
1. Have the sound playing on that device.
2. On the [Sound](ui:view.sound) page, choose the profile and press the three dots next to it.
3. Choose [For this device](ui:preset.deviceAssignPlain).

A profile tied to one device is **stronger** than the one for its kind. So if all Bluetooth devices share a profile, your car
can still have its own.

## What will you hear?
When the device changes, the tone changes. The window does not have to be open for this.

## If something was not saved yet
If the sound before the switch was not in any of your profiles, for example a new room correction, the program keeps it as a
new profile. Then it asks what to do with it: [Keep it](ui:autokept.keep), [Switch back to it](ui:autokept.back) or
[Delete it](ui:autokept.drop). If the window was not open, you will find it among your profiles.

## Common mistakes
- **It doesn't switch.** Check that automatic switching is on, and that there is a profile in that row.
- **The wrong profile loads.** The device may have its own profile. You can remove it in the
  [Per-device profiles](ui:profile.devicesTitle) list.
- **You plugged headphones into the DAC and nothing changed.** The computer sees only the DAC, not what is plugged into it.

## Limits
- It changes the EQ or the Convolver. The state of the other modules changes only if the profile was saved as
  [Full chain](ui:chainp.tag).
- The program decides by the name of the device. If the name is unusual, tying a profile to the device is safer.
