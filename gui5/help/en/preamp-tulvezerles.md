---
id: preamp-tulvezerles
title: "Preamp and clipping"
lang: en
group: hangzas
order: 4
platforms: [linux, pi, windows, macos]
keywords: [preamp, level, distortion, quieter, clipping]
phrases: [music is too quiet, got quieter with the profile, volume dropped after eq, make it louder]
related: [parametrikus-eq, limiter, torz-vagy-recseg]
checked: 15b7bf5
---

**In short:** the Preamp is the EQ's overall level. If you boost something, everything must come down by that much to avoid
distortion.

## What is it for?
Digital sound has an upper limit. Anything above it is cut off, which makes a rough, crackling distortion. This is called
**clipping**. Most modern recordings are already close to the limit. If you then raise the bass by 5 dB with the EQ, the loud
parts would go over. The Preamp makes room for them in advance.

## When should you care?
- If the music got quieter after you loaded a profile or changed the EQ, and you want to know why.
- If the loud parts are distorted.

Otherwise you don't need to touch it: the program looks after it.

## Steps
1. Open the [Sound](ui:view.sound) page and choose the [Equalizer](ui:mod.eq) module.
2. Look at the [Preamp](ui:eq.preamp) value. Next to it you can see where it came from: the program set it, it came with the
   profile, or you typed it in.
3. To put it right, press the **Auto preamp** button. The button shows what the new value will be.
4. Make up for the lost loudness with your amplifier or the system volume.

## What does the program do by itself?
If the EQ curve would go over the limit, the program lowers the Preamp and also turns on the [Limiter](ui:mod.limiter) module.
The Limiter catches any unexpected peaks that remain. If you pull the curve back, the automatic Preamp goes back up too.

## What will you hear?
All the music gets quieter or louder; the tone does not change. If it was distorted before, the loud parts become clean.

## Common mistakes
- **Raising the Preamp because the music is quiet.** This removes the very protection you need, so the program sets it back. Turn
  up the volume instead.
- **The sound seems worse with the EQ.** It may only be quieter. The [Original](ui:ab.original) button lets you compare at equal
  loudness.
- **You turned off the EQ and it suddenly got louder.** The Preamp is part of the EQ and turns off with it. Turn the volume down
  first.

## Limits
- The automatic setting only looks at the EQ curve. If another module also boosts, such as [Bass Enhancer](ui:mod.bass), it is
  not counted. In that case the Limiter protects you.
- If the recording itself is distorted, the Preamp cannot help.
