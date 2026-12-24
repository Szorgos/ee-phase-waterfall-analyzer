---
id: autogain
title: "Autogain: even loudness"
lang: en
group: hangzas
order: 12
platforms: [linux, pi, windows, macos]
keywords: [volume, levelling, LUFS, film, adverts, ReplayGain]
phrases: [volume jumps up and down, ads are much louder, make everything equally loud, dialogue too quiet explosions too loud]
related: [loudness, limiter, preamp-tulvezerles]
checked: 15b7bf5
---

**In short:** it slowly turns quiet parts up and loud parts down, so you don't have to reach for the volume.

## What is it for?
One track is barely audible, the next one shouts. Autogain keeps checking how loud the sound seems and moves it towards a level
you set. It works slowly, so you don't hear it jump.

## When to use it
- For mixed playlists, radio and videos.
- For background music, when you don't want to think about the volume.

**Turn it off for classical music and whole albums.** There, the difference between quiet and loud is part of the music.

## Steps
1. Open the [Sound](ui:view.sound) page, choose the [Autogain](ui:mod.autogain) module and turn it on.
2. The default of [Target loudness](ui:agc.target) is −18; this can be a good start. The unit is **LUFS**: it shows how loud
   something seems to the ear. A number closer to zero is louder.
3. [Maximum correction](ui:agc.maxGain) sets the most the program may change the level. The default is 6 dB.
4. Play a quiet track and then a loud one. If the difference is still large, raise the maximum correction.

## What will you hear?
The loudness of the tracks moves closer together. The change takes a few seconds; it is not instant.

## Common mistakes
- **Noise gets louder in quiet parts.** The program turns quiet parts up too. Lower the maximum correction.
- **Everything got quieter.** Most modern music is louder than the target, so the program turns it down. Turn up the volume.
- **It is too slow for a sudden advert.** It isn't meant for that: it changes the level by about 1 dB per second.

## Limits
- It does not amplify complete silence.
- For your own music, [ReplayGain](ui:ao.replayGain) may be better; it is under [Settings](ui:nav.settings) →
  [Player](ui:dev.tabPlayer). It sets the level once per track or album and does not touch it during a track. Don't use the
  two together.
