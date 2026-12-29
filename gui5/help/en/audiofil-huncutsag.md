---
id: audiofil-huncutsag
title: "Audiophile indulgence: what can wait, waits"
lang: en
group: beallitasok
order: 20
platforms: [linux, pi, windows, macos]
keywords: [RAM playback, memory locking, mlock, VirtualLock, real-time audio thread, audio thread priority, SCHED_FIFO, MMCSS, paused graphs, background work, NAS, audiophile]
phrases: [play music from memory, the graph is paused, the spectrum disappeared, less load while listening]
related: [grafikon-kezelese, kizarolagos-mod-asio, terhelesjelzo, zenelejatszas]
checked: 25014c61
---
**In short:** while music plays, the program puts aside some work that the sound does not need. It does not touch the audio samples.

## Where is it?
At the bottom of the [Player](ui:dev.tabPlayer) page in [Settings](ui:nav.settings), among the rarely needed options. It is
called [Audiophile indulgence](ui:quiet.name).

## What happens when you turn it on?
- **RAM playback:** the track is loaded into memory and plays from there. Once all of it is loaded, the disk or the NAS is not
  needed until the track ends.
- **Preloading from a NAS:** the next track in the queue is loaded in advance too, so the change does not wait for the network.
- **Memory locking** (mlock or disabled swapping on Linux, VirtualLock on Windows): we ask the system not to move the music from
  memory to disk. The system may limit this.
- **Paused graphs:** the graphs and level meters stop while music plays. The [Show it now](ui:quiet.showNow) button brings the
  graph back.

## What works this way even when it is off
- **Background work:** the automatic library scan and the update check wait until the music ends, but no longer than 2 hours.
  Anything you start yourself runs at once, even while music plays.
- **Audio thread priority:** we ask for SCHED_FIFO on Linux with direct ALSA output, and for MMCSS on Windows with WASAPI
  output. On Linux with shared output, the audio thread has normal priority. What the system reports back is shown below the
  switch.
- **Separate audio engine:** on Linux and Windows the sound is made in its own process, so closing the window does not stop it.
  On macOS the engine and the window are one application.

## What does the line below the switch say?
The actual state, not the position of the switch. If the system lets us lock only part of the memory, or the audio thread only
got normal priority, it says so. The mode has no effect on radio, on sound from other programs or during a room measurement.

## What is not included?
- CPU core isolation (taking a processor core away from other programs).
- Governor and boost changes (changing the processor clock).
- Blocking C-states and DMA latency (stopping the processor from resting).
- A PREEMPT_RT kernel (a different system kernel).
- Stopping services and switching off the network.

The reason: we do not interfere with your system. Phone control, network playback and your other programs keep working.

## If the track does not fit
With a very large file or little free memory, the track plays from its original location. The rest still works.

## Then what is it for?
Because it feels good to know that whatever can wait, waits until the music ends. An indulgence. We do not claim that it
sounds better.
