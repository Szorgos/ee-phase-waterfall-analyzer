---
id: profil-mentese
title: "Saving a setting and linking it to a device"
lang: en
group: kezdo
order: 11
platforms: [linux, pi, windows, macos]
keywords: [profile, save, Auto Profile, device, switching, sound chain, full chain, modules]
phrases: [save my settings, do not lose what I set, go back to my old settings, keep several settings, switch between film and music, switch the limiter with the profile, switch from a shortcut, switch with a hotkey, switch from a batch file]
related: [celgorbe-profil, kesz-profil-fejhallgatohoz, elso-inditas]
checked: 8288b38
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
4. Choose what it should contain: [Tone only](ui:chainp.toneOnly) or [Full chain](ui:chainp.tag).

## Profile list, mini EQ curves and inline rename
The profile picker has a search box at the top and a type filter below it: [All](ui:preset.filterAll), EQ or
[Convolver](ui:mod.convolver). A tag at the start of each row shows whether the profile holds an EQ, a filter file or both.

Profiles are in alphabetical order, with a heading for each letter. The Speakers and Headphones groups come first; they are
based on quick-switch roles and device assignments.

Each row displays a miniature EQ curve computed from the saved bands on a shared ±12 dB scale (without preamp offset).
A profile that is only a filter file has no curve. When a profile has both an EQ and a filter file, a [+ filter file](ui:preset.curveConvolverBadge) note appears next to the
curve because the filter file's response is not computed locally.

You can rename any profile directly in the list using the pencil icon on its row or pressing **F2** (Enter saves, Esc
cancels). Quick-switch buttons, device assignments and automatic switching rules follow the new name automatically.

## Tone only or full chain?
- **[Tone only](ui:chainp.toneOnly):** the EQ, the preamp, the filter and the target curve. When you switch, the other modules
  stay as they were.
- **[Full chain](ui:chainp.tag):** the state of the other modules too, such as Autogain, the Limiter, Loudness or Crossfeed.
  Useful if you use different modules for films and for music.

If you switch back and forth, **save both profiles with the full chain**. Otherwise, with a profile that has no chain, the
modules of the previous profile keep playing; the program tells you, and one button adds the chain. For an existing profile,
the three dots hold [Save the sound chain to this profile](ui:chainp.add) and
[Remove the sound chain from the profile](ui:chainp.remove).

After a full-chain profile is loaded, the sound takes about one second to reach its final level, so a louder setting does not
catch you by surprise. The volume, the output, the sample rate and the sound quality level always stay shared.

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

## Switching from a shortcut or a hotkey (Windows, Linux)
Aqulify must be running; the command does not start it.

**Windows, shortcut:**
1. Open the folder where Aqulify is installed (normally C:\Program Files\Aqulify). Right-click the Aqulify.exe file and create
   a shortcut to it on the desktop.
2. Right-click the shortcut and choose Properties.
3. At the end of the Target field, after the quotation mark, type a space and then: --profile "Film". Put the name of your own
   profile in place of Film.
4. For a hotkey, click the Shortcut key field and press the combination you want, for example Ctrl + Alt + F.

If it works, nothing pops up, only the sound changes. If it fails, a short message tells you why.

**Windows, batch file:** make chcp 65001 the first line and save the file with UTF-8 encoding, otherwise a name with accents will
not match. The second line: "C:\Program Files\Aqulify\Aqulify.exe" --profile "Film". The result is printed, and ERRORLEVEL shows
it too.

**Linux:** aqulify-engine --profile "Film". You can also add this to the hotkey settings of your system.

The exit code: 0 done, 1 Aqulify is not running, 2 no such profile, 3 a measurement is running, 4 the filter file is missing,
5 the running Aqulify is older, 6 no answer, 7 several profile names differ only in upper and lower case.

## What will you hear?
When it switches, the tone changes in a moment, because the other profile is now playing.

## Common mistakes
- **You overwrote a good setting.** With your own profile the program saves changes by itself, and with a full-chain profile it
  saves the modules too. Before you experiment, make a
  copy with [Save as new profile](ui:preset.saveAs). Downloaded or imported profiles don't need this: if you move a band, the
  program creates a new profile whose name ends in “– custom”.
- **It does not switch by itself.** Automatic switching must be turned on in the Auto Profile window.

## Limits
- A tone-only profile stores the equaliser settings and the overall level that goes with them, or, with the Convolver on, the
  filter file. The state of the other modules is stored only with the full chain.
- On macOS, profiles cannot be switched from a command.
- While you edit a zone, the sound chain cannot be saved, and loading a profile changes only the tone.
- Different outputs can load different profiles, but one device has one profile at a time.
