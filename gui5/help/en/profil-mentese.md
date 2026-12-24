---
id: profil-mentese
title: "Saving a setting and linking it to a device"
lang: en
group: kezdo
order: 11
platforms: [linux, pi, windows, macos]
keywords: [profile, save, Auto Profile, device, switching]
phrases: [save my settings, do not lose what I set, go back to my old settings, keep several settings]
related: [celgorbe-profil, kesz-profil-fejhallgatohoz, elso-inditas]
checked: 8362dfa
---

**In short:** save your sound setting under a name and link it to the headphones or speakers it belongs to.

## What is it for?
What sounds good on headphones may not suit your speakers. If you have a profile for each, the program can switch between them
by itself when the sound moves to the other device.

## When to use it
If you listen on several devices, or want to experiment without losing a setting that works.

## Saving
1. Open the [Sound](ui:view.sound) tab and set up the sound.
2. Press the three dots next to the profile name ([More profile actions](ui:preset.moreTitle)).
3. Choose [Save as new profile](ui:preset.saveAs) and give it a name, for example “Living room speakers”.

**If the Convolver is playing:** [Save as new profile](ui:preset.saveAs) then saves the filter file into the profile, not the
EQ bands. The output delay and phase smoothing are saved too. Sometimes the profile is not created, and the program tells
you:
- **The interface no longer has the data of the filter.** Browse for the filter file again in the Convolver panel with
  [Browse WAV / IRS...](ui:cv.browse), then save again.
- **The engine did not confirm that the filter was stored.** Try again. If it keeps happening, check the free disk space.

## Linking to a device
1. Start some music on the device the profile belongs to.
2. Choose the profile from the list.
3. Under the three dots choose [For this device](ui:preset.deviceAssignPlain). The name of the device is shown there too.

From now on the program loads this profile when the sound switches to this device. The window does not have to be open.

You can also set a more general rule, such as “for every Bluetooth device”. You will find it on the
[Tools](ui:nav.tools) tab, under [Auto Profile](ui:profile.autoSwitch), with the
[Configure rules](ui:tools.btnAutoProfile) button. If a device has its own profile, that one wins.

## What will you hear?
When it switches, the tone changes in a moment, because the other profile is now playing.

## Common mistakes
- **You overwrote a good setting.** With your own profile the program saves changes by itself. Before you experiment, make a
  copy with [Save as new profile](ui:preset.saveAs). Downloaded or imported profiles don't need this: if you move a band, the
  program creates a new profile whose name ends in “– custom”.
- **It does not switch by itself.** Automatic switching must be turned on in the Auto Profile window.

## Limits
- A profile stores the equaliser settings and the overall level that goes with them, or, with the Convolver on, the filter
  file. It does not store the state of other modules, such as Crossfeed or the Limiter.
- Different outputs can load different profiles, but one device has one profile at a time.
