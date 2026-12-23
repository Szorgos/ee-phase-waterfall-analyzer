---
id: profil-import-export
title: "Importing and exporting profiles"
lang: en
group: eszkozok
order: 1
platforms: [linux, pi, windows, macos]
keywords: [import, export, profile, impulse response, folder]
phrases: [move settings to another computer, load settings from a file, share my settings, eq from someone else]
related: [kesz-profil-fejhallgatohoz, profil-mentese, convolver, preamp-tulvezerles]
checked: 15b7bf5
---

**In short:** you can load a sound setting you got elsewhere from a file or pasted text, and save your own to a file.

## What is it for?
Forums and review sites have many ready-made settings as text. You don't have to copy them by hand: the program reads them
and makes profiles from them.

## When to use it
If your headphones are not in the built-in search, if someone gave you a setting, or if you want to take your own to another
computer.

## Importing
1. On the [Tools](ui:nav.tools) page press [Search & import](ui:tools.btnAutoEq), and choose the manual import tab.
2. Load the file with [Browse file / folder...](ui:imp.browse), or paste the text into the box.
3. See what the program recognised: how many bands, and whether it skipped any lines.
4. Press [Create & Apply Profile](ui:imp.create).

If you have many files, [Add folder](ui:imp.addFolder) looks through a whole folder, and you can choose which ones become
profiles.

## Exporting
1. Open the [Sound](ui:view.sound) page and choose the profile.
2. Press the three dots next to its name ([More profile actions](ui:preset.moreTitle)).
3. Choose the item that starts with **Export**. You get a text file that other programs can read too.

## What will you hear?
The profile plays right away. It is often quieter than before, because the program leaves room for the boosted sounds.

## Common mistakes
- **You loaded a measurement curve instead of a setting.** A measured curve is not a list of filters. Use
  [Load your own measurement](ui:hpc.ownBtn) for that.
- **Some lines were skipped.** The program only takes the filters it knows. It shows how many it skipped and why.
- **You imported an impulse response and the EQ went off.** This is correct: such a profile turns on the Convolver instead.

## Limits
- The export contains only the EQ and the base volume, not the other modules.
- All profiles together can take up 12 MB. That is about 15,000 profiles.
