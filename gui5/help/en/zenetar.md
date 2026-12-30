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
- [Folders](ui:lib.folders) – the way they are on the drive. Good when the files have few details. Click a folder and it
  opens; on the right you see its name and where you are. [Back](ui:lib.back) takes you one level up.
- [Films](ui:lib.filmsTitle) – the films and series in your folders. You only see it if your computer can play films.
- [Playlists](ui:lib.lists) – your own playlists. Smart playlists are at the top, yours below them. The one you click opens
  on the right.
- [Queue](ui:lib.queue) – the tracks that play next. A strip above the list shows the whole queue.
- [Radio](ui:lib.radio) – internet stations, one tile for each.

## Steps
1. Open the [Library](ui:view.library) page.
2. Click an album. Its tracks appear next to it. The [Play](ui:lib.play) button starts it and replaces the current queue.
3. If you don't want to interrupt the music, press [Add to queue](ui:lib.playLast). Below it there is also
   [Play next](ui:lib.playNext): that plays it after the current track.
4. On the [Queue](ui:lib.queue) tab you can reorder or clear the queue. The reorder buttons appear when you point at a
   track with the mouse, or move to it with the keyboard.
5. If you like the selection, press [Save as playlist](ui:lib.saveAsList).

You can add a new folder in the [Music & film folders](ui:lib.roots) window.

## Network folder
1. Open the [Music & film folders](ui:lib.roots) window and press [Network folder…](ui:library.btnNetwork).
2. **On Windows:** enter the shared folder path, for example `\\SERVER\Folder`. Open it in File Explorer first so Windows
   remembers your sign-in.
3. **On Linux and macOS:** connect the network storage in the system first, then enter the mounted folder path
   (`/run/media/…`, `/mnt/…`, or `/Volumes/…`).
4. Press [Add](ui:library.btnAdd), then [Save](ui:library.btnSave).

## The menu and several items at once
- **Menu:** right-click a folder, album, track or film. The three-dot button and the menu key on the keyboard open the same
  menu.
- **Selecting:** Ctrl + click selects items one by one, Shift + click selects a whole range. A bar at the bottom then plays
  them, adds them to the queue or to a playlist. Esc leaves the selection.

## Films
- **[Shelves](ui:lib.viewShelves):** unfinished films first, then the series and the other films. Click a series to see its episodes
  and carry on where you left off.
- **[List](ui:lib.viewList):** every film and series on the left, the chosen one with a large picture on the right.
- **[By folder](ui:lib.viewFolders):** the way they are on the drive.
- **Where you are:** the program remembers the films you finish. If you have seen something elsewhere, choose
  [Mark as watched](ui:lib.markWatched) in its menu; [Mark as not watched](ui:lib.markUnwatched) removes the mark. It works
  for a whole series too.
- The program recognises series from the file names, for example: S01E02 or Part 2.

## What will you hear?
Your music, in order. Within an album, tracks follow each other without a gap if they have the same sample rate.

## Common mistakes
- **A new album doesn't show up.** In the [Music & film folders](ui:lib.roots) window, press [Rescan](ui:library.btnRescan).
- **One album shows up in several pieces.** The album or artist name differs between the files. A tag editor program can fix
  this.
- **The episodes of a series show up as separate films.** The file names have no number the program can recognise. Rename them
  in the same way, for example: Title S01E02.
- **Some tracks are missing.** The program skips damaged or unreadable files, and shows how many there were.

## Limits
- Network storage (NAS) must first be connected in the operating system.
- If you don't give a folder, the program looks in the system's Music folder.
- The library belongs to the computer that runs Aqulify. You see the same one from a phone.
