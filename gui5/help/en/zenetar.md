---
id: zenetar
title: "The library: albums, folders, queue"
lang: en
group: zene
order: 1
platforms: [linux, pi, windows, macos]
keywords: [library, album, folder, queue, NAS, rescan]
phrases: [new album not shown, songs are missing, search my albums, albums in wrong order, album is split]
related: [zenelejatszas, listak-okos-listak, most-szol-jelut]
checked: 15b7bf5
---

**In short:** here you find your own music by album and folder, and put together what plays next.

## What is it for?
The program goes through the folders you gave it and sorts the files by the details stored in them (artist, album, title). It
does not move or change your files.

## When to use it
If you have music as files on the computer, on an external drive or on network storage.

## The tabs
- [Albums](ui:lib.albums) – with covers. This is the easiest way to browse.
- [Folders](ui:lib.folders) – the way they are on the drive. Good when the files have few details.
- [Playlists](ui:lib.lists) – your own playlists.
- [Queue](ui:lib.queue) – the tracks that play next.
- [Radio](ui:lib.radio) – internet stations.

## Steps
1. Open the [Library](ui:view.library) page.
2. Click an album. Its tracks appear next to it. The [Play](ui:lib.play) button starts it and replaces the current queue.
3. If you don't want to interrupt the music, press [Add to queue](ui:lib.playLast). Below it there is also
   [Play next](ui:lib.playNext): that plays it after the current track.
4. On the [Queue](ui:lib.queue) tab you can reorder or clear the queue.
5. If you like the selection, press [Save as playlist](ui:lib.saveAsList).

You can add a new folder in the [Music folders](ui:lib.roots) window.

## What will you hear?
Your music, in order. Within an album, tracks follow each other without a gap if they have the same sample rate.

## Common mistakes
- **A new album doesn't show up.** In the [Music folders](ui:lib.roots) window, press [Rescan](ui:library.btnRescan).
- **One album shows up in several pieces.** The album or artist name differs between the files. A tag editor program can fix
  this.
- **Some tracks are missing.** The program skips damaged or unreadable files, and shows how many there were.

## Limits
- Network storage (NAS) must first be connected in the operating system.
- If you don't give a folder, the program looks in the system's Music folder.
- The library belongs to the computer that runs Aqulify. You see the same one from a phone.
