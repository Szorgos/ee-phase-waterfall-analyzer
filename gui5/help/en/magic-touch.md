---
id: magic-touch
title: "Magic Touch: automatic sound improvement"
lang: en
group: hangzas
order: 7
platforms: [linux, pi, windows, macos]
keywords: [magic touch, automatic, old recording, speech, noise, hum]
phrases: [one button improvement, make it sound nicer, fix old recordings, old recording hisses, I just want it to sound good]
related: [eredeti-feldolgozott, parametrikus-eq, autogain]
checked: 15b7bf5
---

**In short:** it listens to the music and gently corrects, by itself, what is missing or disturbing.

## What is it for?
Not every recording turned out well. One is boxy, another is dull, and an old one hisses or hums. Magic Touch analyses the
sound all the time and corrects each track differently. It does not make things louder: what comes out is as loud as what went
in.

## When to use it
- For music of mixed quality, such as old recordings and radio.
- For speech and podcasts that are hard to understand.

If you listen to good recordings and want to hear exactly what is on them, leave it off.

## Steps
1. Open the [Sound](ui:view.sound) page, choose the [Magic Touch](ui:mod.magic) module and turn it on.
2. Play some music and wait a few seconds. The analysis needs that long.
3. Use the [Magic Touch (intensity)](ui:ctl.magicAmount) slider to set how much it should do. The default is 50%.
4. Choose a [Character](ui:ctl.magicCharacter): [Natural](ui:mt.charNatural), [Warm](ui:mt.charWarm),
   [Bright](ui:mt.charBright) or [Spacious](ui:mt.charSpacious).
5. Switch between [Processed](ui:ab.processed) and [Original](ui:ab.original).

[Content](ui:ctl.magicContent) can stay on [Automatic](ui:mt.contentAuto). If the program gets it wrong, choose music, speech
or old recording yourself.

## What will you hear?
A subtle change that differs from track to track. With a good recording, perhaps nothing. With a poor one, a clearer middle,
livelier treble and less noise.

If you are curious about what it is doing, open [Details / diagnostics](ui:mt.diagTitle).

## Common mistakes
- **You turned it on and hear no difference.** The recording is probably good. Try an old or low-quality track.
- **It is too much.** Above 100% you are in the [Bold](ui:mt.bold) range, where even good recordings change audibly. Go back
  towards the default, 50%.
- **Two things are correcting at once.** If you also boost the treble a lot in the EQ, the two together can sound sharp.

## Limits
- It cannot really bring back what is missing from a recording; it only makes the sound more pleasant.
- Noise reduction can add a small delay. You can see its value in the details.
