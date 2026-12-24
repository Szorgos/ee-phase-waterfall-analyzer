---
id: torz-vagy-recseg
title: "The sound crackles, stutters or is distorted"
lang: en
group: kezdo
order: 9
platforms: [linux, pi, windows, macos]
keywords: [crackling, popping, dropouts, distortion, buffer, limiter]
phrases: [crackling sound, music stutters, choppy, popping, distorted sound, glitches, playback stops for a moment]
related: [video-kesik, nem-szol-semmi, kesz-profil-fejhallgatohoz]
checked: 15b7bf5
---

**In short:** if it stutters, the computer is too busy; if it is distorted, the signal is too loud. The two need different
fixes.

## Which one is yours?
- **It stutters, pops or drops out:** the computer does not finish the next piece of sound in time.
- **It is distorted or harsh, mostly in loud parts:** the signal is larger than the output can take. This is called
  **clipping**.

## If it stutters
1. If the program offers an easier setting at the top, press [Apply](ui:la2.apply). If you don't like the result, you can
   undo it.
2. Close programs that load the computer, such as a game or a video editor.
3. On the [Tools](ui:nav.tools) tab open the [Sound Quality](ui:sq.title) window and choose the
   [Low load](ui:sq.tierLow) tier.
4. **On Linux and macOS:** on the [Settings](ui:nav.settings) → [Audio output](ui:dev.tabOutput) tab raise the
   [Buffer size](ui:ao.buffer). The **buffer** is sound prepared in advance: a larger one means fewer dropouts but more delay.
   On Windows the system decides this.
5. If the music comes from an external drive or the network, try a file stored on the computer. If that is fine, reading the
   file is too slow.
   For gaps between tracks, on the [Settings](ui:nav.settings) → [Player](ui:dev.tabPlayer) tab
   [Copy the next track in advance](ui:ao.preload) (under [More settings](ui:set.more)) can help. It does not help a track that is already playing.

## If it is distorted
1. Open the [Sound](ui:view.sound) tab and select the [Equalizer](ui:mod.eq) module.
2. Press the **Auto preamp** button. The **Preamp** is the overall level before the equaliser: if you boost something, it has
   to go down.
3. Turn on the [Limiter](ui:mod.limiter) module. It catches peaks that are too large.
4. Switch between [Processed](ui:ab.processed) and [Original](ui:ab.original). If the original is distorted too, the
   recording or the speaker is at fault.
5. Turn down the volume on the amplifier. Speakers can distort as well.

## What will you hear?
Once you have found the right cause, the problem disappears at once or within a few seconds.

## Common mistakes
- **Several boosts in a row.** The equaliser, bass enhancement and loudness compensation add a lot together. Turn them off
  one by one.
- **Bluetooth.** The radio connection can drop out too. Try a cable.
- **Loud noise with a DSD file.** Turn the volume down at once. On the [Settings](ui:nav.settings) →
  [Player](ui:dev.tabPlayer) tab turn off [DSD natively (native DSD or DoP)](ui:ao.dsdDop) (under [More settings](ui:set.more)): your device probably does not
  support this mode. **DSD** is a special high-resolution music format.

## Limits
- If the recording itself is distorted, it cannot be repaired afterwards.
