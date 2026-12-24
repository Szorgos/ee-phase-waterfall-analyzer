---
id: sor-es-lejatszo
title: "Queue and player"
lang: en
group: zene
order: 3
platforms: [linux, pi, windows, macos]
keywords: [play queue, shuffle, repeat, playlist, gapless, ReplayGain]
phrases: [shuffle, repeat, next track, gap between tracks, what comes next]
related: [zenelejatszas, zenetar, listak-okos-listak]
checked: cad1727
---

**In short:** the play queue shows what is playing now and what comes next.

## What is it for?
You can line up tracks, change their order, shuffle and repeat. The queue lives in the program, so your phone shows the
same as your computer.

## When to use it
When you are not listening to one album from start to finish, but want to decide what comes next.

## Steps
1. On the [Library](ui:view.library) tab, pick [Play next](ui:lib.playNext) or [Add to queue](ui:lib.playLast) on a track
   or album.
2. Open the queue with the [Play queue](ui:np.queue) button on the player bar.
3. Click a track to jump to it.
4. Reorder with [Move up](ui:lib.moveUp) and [Move down](ui:lib.moveDown), and remove with [Remove](ui:lib.remove). In the
   Library's [Queue](ui:lib.queue) section these appear when you point at a track with the mouse, or move to it with the
   keyboard.
5. With [Shuffle](ui:np.shuffle) and the repeat button you choose: off, the whole queue, or this track.
6. To keep it: in the Library's [Queue](ui:lib.queue) section, [Save as playlist](ui:lib.saveAsList).

In the Library's [Queue](ui:lib.queue) section a strip above the list shows the whole queue. Each track is one piece, and a
longer track is wider. What has already played is filled in; the track playing now is highlighted. If a track's length is
not known, its piece is striped. With a long queue the pieces touch, and below the strip you see which track is playing
out of how many.

## What will you hear?
If the tracks have the same sample rate (the number of sound samples per second), there is no gap between them. If they
differ, there may be a short gap.

## Common mistakes
- **[Previous](ui:np.prev) jumps to the start.** This happens if the track has played for more than 3 seconds, or it is
  first in the queue.
- **Silent after a restart.** The queue is kept but does not start by itself. Press play.
- **Clearing.** [Clear](ui:lib.clear) empties the whole queue.

## Limits
- The queue holds at most 10,000 items.
- Volume is set on the player bar or with the mouse wheel.
- [ReplayGain](ui:ao.replayGain) (evens out loudness between tracks) is under [Settings](ui:nav.settings) → [Player](ui:dev.tabPlayer). Set to
  [Off (bit-perfect)](ui:ao.rgOff) it does not change the volume.
