---
id: kompresszor
title: "Compressor: less difference between quiet and loud parts"
lang: en
group: hangzas
order: 12
platforms: [linux, pi, windows, macos]
keywords: [compressor, dynamics, quiet dialogue, loud explosion, evening film, background music, noisy place]
phrases: [I cannot understand the dialogue in the film, the explosions are too loud, I want to watch a film quietly at night, I cannot hear the quiet parts]
related: [autogain, limiter, eredeti-feldolgozott]
checked: be48442d
---
**In short:** it brings quiet parts up and loud parts down. It is made for evening films and background music. For listening to
music, better leave it off, because dynamics are part of the music.

## What is it for?
You watch a film quietly at night: the dialogue is barely audible, but the explosion is too loud. The module follows the average
of the recording itself, so it behaves similarly with a quiet film and with a loud recording.

## After a long quiet scene
If a quiet part lasts a long time, the module gradually adapts to it. When the earlier loudness comes back, the sound
recovers in about a second and a half. Short pauses in dialogue do not throw it off. The same is true of the
[Night mode](ui:video.night) switch during films.

## Steps
1. Open the [Sound](ui:view.sound) page and choose the [Compressor](ui:mod.compressor) module.
2. Choose a mode: [Evening film](ui:comp.p.night), [Background music](ui:comp.p.background) or [Noisy place](ui:comp.p.noisy).
   This also turns the module on.
3. Set the [How even should it be?](ui:comp.amount) slider, or type the number next to it. Double-click it
   to go back to the value of the chosen mode.
4. If a warning appears below the picture, turn on the [Limiter](ui:mod.limiter) module.

## The picture
Loudness over the last 20 seconds. The faint line is the original, the thick one is evened out. Striped areas are raised, dotted
areas are lowered. The dashed line is the average of the recording.

## Other settings
- [Bands](ui:comp.bands) – as one, or split into 3–4 bands. With more bands, bass does not pull the speech up and down.
- [Speed](ui:comp.attack) and [Recovery](ui:comp.release) – how fast it lowers the sound, and how fast it returns.
- [Maximum boost](ui:comp.maxUp) – quiet parts are never raised by more than this.
- [Noise limit](ui:comp.floor) – this far below the average it no longer raises the sound, so noise is not amplified.
- [At equal loudness](ui:harm.match) – only affects the comparison: the Original plays at the same average loudness.

## Common problems
- **The sound breathes or pumps.** Lower the amount, or set a longer recovery.
- **At the beginning it is still finding the level.** With a new recording it measures the average during the first few seconds.
- **The noise of the recording gets louder.** Raise the noise limit.

## Limits
- With the wrong settings it makes music lifeless.
- While it is on, playback is not bit-perfect.
- It does not run above 384 kHz.
