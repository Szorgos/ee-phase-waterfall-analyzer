---
id: listak-okos-listak
title: "Playlists and smart playlists"
lang: en
group: zene
order: 2
platforms: [linux, pi, windows, macos]
keywords: [playlist, smart playlist, rule, favourites, random]
phrases: [collect my favourites, make a playlist, automatic playlist, songs I have not heard for long]
related: [zenetar, zenelejatszas]
checked: 15b7bf5
---

**In short:** you fill a normal playlist yourself; the program fills a smart playlist from your rules.

## What is it for?
A normal playlist is like a mix tape. A **smart playlist** is a rule instead: for example “jazz I haven't heard for half a
year”. When new music arrives in the library and fits the rule, it is added by itself.

## When to use it
Normal playlists for occasions, such as a dinner. Smart playlists for a large collection, when you want the program to
choose.

## A normal playlist
1. Open the [Library](ui:view.library) page, then the [Playlists](ui:lib.lists) tab.
2. At the bottom, press [New playlist](ui:lib.newList) and give it a name.
3. Right-click a folder, album, track or film, choose [Add to playlist](ui:lib.addTo), and pick the playlist there.
4. Click the playlist: it opens on the right. With [Add…](ui:lib.addItems) you can also pick from your folders here.

## Editing a playlist
- **Order:** grab the dots at the start of a row and drag it to its place. From the keyboard: Alt and the up or down arrow.
- **Removing:** with the Delete key, or with [Remove from playlist](ui:lib.removeFromList) in the row's menu. The file is kept.
- **Undo:** after removing, use [Undo](ui:ui5.undo) in the message, or press Ctrl+Z at any time.
- **Several items at once:** Ctrl or Shift + click, then drag or remove them together.

## A smart playlist
1. At the bottom, press [New smart playlist](ui:lib.newSmart) and give it a name.
2. Use [+ Condition](ui:lib.addCondition) to add a rule. You can choose artist, genre, year or play count, for example.
3. Decide how the conditions work: [all must match](ui:lib.matchAll), or [any may match](ui:lib.matchAny).
4. Set the order and the highest number of tracks. 0 means all of them.
5. Press [Save](ui:lib.save).

## A few ideas
- **My new music:** [Added](ui:lib.f_added) – [in the last … days](ui:lib.o_inLast), 30 days.
- **Forgotten tracks:** [Last played](ui:lib.f_lastPlayed) – [not in the last … days](ui:lib.o_notInLast), 180 days.
- **Surprise:** one genre, sorted by [Random](ui:lib.s_random).

## Common mistakes
- **You can't add a track to a smart playlist.** Only the rules fill it. You can change them with [Rules](ui:lib.editRules).
- **It says the file is not found.** The file was moved, or its drive is not connected. It is skipped during playback but
  stays in the playlist. If you no longer need it, [Remove missing](ui:lib.missingRemove) takes it out.
- **The smart playlist is empty.** The conditions are too strict, or the files lack that detail, such as the genre.
- **There are few tracks in it.** A new playlist has a limit of 50. Enter a larger number, or 0.

## Limits
- The rules look at the details stored in the files. If those are wrong, the playlist will be too.
- Playlists are made from tracks and films in the library, not from radio.
- Undo works until the program is restarted.
