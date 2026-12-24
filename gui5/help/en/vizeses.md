---
id: vizeses
title: "3D waterfall: a picture of the music"
lang: en
group: hangzas
order: 19
platforms: [linux, pi, windows, macos]
keywords: [waterfall, spectrum, 3D, visual, graphics card]
phrases: [three dimensional view, moving picture of the music, colourful mountains]
related: [grafikon-kezelese, analog-nezet, torz-vagy-recseg, meres-vizeses]
checked: 15b7bf5
---

**In short:** it shows live which low and high sounds are playing, and what happened in the last few seconds.

## What does it show?
Sounds run from low on the left to high on the right. The taller a peak, the louder the music is there. The rows of the picture
show one moment of the music after another. With the Flow button above the picture you choose whether the newest appears at the
front or at the back.

## When to use it
- To see what is playing: where the bass is, where the voice is, how high the treble reaches.
- If you simply want a beautiful moving picture with your music.

It does not change the sound.

## Steps
1. Open the [Sound](ui:view.sound) page and choose the [3D waterfall](ui:ui5.stageWaterfall) view at the top.
2. Play some music.
3. Choose a quality level. [1 · 2D](ui:wf.lv1) is a simple, flat picture; [4 · 3D finest](ui:wf.lv4) is the most detailed.
4. Change how it looks with the [Settings](ui:nav.settings) button above the picture:
   - [Time:](ui:strip.time) – how far back it shows;
   - [Fade:](ui:strip.fade) – how much the picture fades;
   - viewpoint – at an angle from the front, from the side or from above.

To turn it off, use the [Visualization: ON](ui:wf.on) button.

## What to look for
- **Tall peaks on the left that die away slowly:** strong bass, or bass that hums for a long time.
- **The picture ends suddenly at one point:** the recording is cut off there. This is common with compressed music and radio.
- **A constant thin line, even in silence:** a hum, often at 50 Hz, from the mains.

## What will you hear?
Nothing. It is only a picture.

## Common mistakes
- **The picture stands still.** No music is playing, or the engine is not running. Check the status in the top right corner.
- **It stutters, or the computer gets hot.** Choose [2 · 3D power saving](ui:wf.lv2) or [1 · 2D](ui:wf.lv1).
- **Only 2D can be chosen.** Your computer or its graphics driver cannot show the 3D view. This does not affect the sound.

## Limits
- It does not show the sound of your room, only what leaves the program. For that you need a room measurement.
- It is good for orientation, not for precise measurement.
