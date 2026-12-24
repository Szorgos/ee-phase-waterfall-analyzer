---
id: zenelejatszas
title: "Playing music from your own folders"
lang: en
group: kezdo
order: 4
platforms: [linux, pi, windows, macos]
keywords: [library, folder, album, NAS, FLAC, MP3, queue]
phrases: [where do I add my music, play my own music, add a folder, play mp3, music on external drive]
related: [internetradio, nem-szol-semmi, mashogy-szol]
checked: 15b7bf5
---

**In short:** tell the program where your music is, and it plays it, arranged by album.

## What is it for?
Aqulify has its own player. You need no other program, and your sound settings work here too.

## When to use it
If your music is stored as files on the computer, an external drive or network storage. If you listen in a browser or a
music app, you don't need this: the program handles their sound without any extra step.

## Steps
1. Open the [Library](ui:view.library) tab and press [Music folders](ui:lib.roots).
2. Press [Browse folder…](ui:library.btnBrowseFolder) and choose the folder. If you don't see this button, use
   [Browse…](ui:library.browseBtn).
3. Press [Save](ui:library.btnSave). The program goes through the folder; with a large collection this takes a while.
4. On the [Albums](ui:lib.albums) tab click an album, then [Play](ui:lib.play) next to it. If you prefer to look by
   folder, choose the [Folders](ui:lib.folders) tab.
5. Use the bar at the bottom of the window to pause, skip and set the volume.

To hear something else after an album, click the next one and press [Add to queue](ui:lib.playLast). The **queue** is the list of
tracks that come next.

## What will you hear?
Your own music, with the sound settings you have turned on.

## Common mistakes
- **The library is empty.** If you have not added a folder, the program looks in the system's Music folder. If your music is
  somewhere else, add that folder.
- **You copied a new album and it does not appear.** Press [Rescan](ui:library.btnRescan) in the
  [Music folders](ui:lib.roots) window.
- **On macOS the folder cannot be read.** Allow it here: System Settings → Privacy & Security → Files & Folders.
- **The network storage (NAS) does not appear.** Connect it in the system first: as a network drive on Windows, or mounted
  in the file system on Linux and Raspberry Pi.
- **The external drive goes to sleep or the network is slow, and the music stops between tracks.** On the
  [Settings](ui:nav.settings) → [Player](ui:dev.tabPlayer) tab turn on
  [Copy the next track in advance](ui:ao.preload) (under [More settings](ui:set.more)). The program copies the next track in the queue to the computer while the
  current one plays. The first track you start plays from its original place, and files over 400 MB are not copied.

## Limits
- Supported formats: FLAC, WAV, AIFF, ALAC, MP3, AAC, Ogg Vorbis, Opus, WavPack and DSD.
- It does not play copy-protected files bought from a store.
