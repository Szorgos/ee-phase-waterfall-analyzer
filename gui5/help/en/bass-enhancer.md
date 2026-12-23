---
id: bass-enhancer
title: "Bass Enhancer: more bass from small speakers"
lang: en
group: hangzas
order: 10
platforms: [linux, pi, windows, macos]
keywords: [bass, low, laptop, small speaker, harmonics]
phrases: [not enough bass, more bass, small speakers have no low end, thin sound on laptop]
related: [loudness, parametrikus-eq, limiter]
checked: 15b7bf5
---

**In short:** it adds sounds that make your ears hear deeper bass than the speaker can play.

## What is it for?
A small speaker cannot play the lowest sounds. If you force it with the EQ, it only rattles. Bass Enhancer does something else:
it adds quiet **harmonics** above the bass. These are higher “relatives” of the low sound that a small speaker can play. Your
brain uses them to fill in the missing bass.

## When to use it
- For laptops, small desktop speakers and monitor speakers.
- For headphones that lack bass.

You don't need it for large speakers or a subwoofer.

## Steps
1. Open the [Sound](ui:view.sound) page, choose the [Bass Enhancer](ui:mod.bass) module and turn it on.
2. Play a track where you can hear the bass well.
3. Slowly raise [Amount](ui:ctl.bassAmount). 3–6 dB can be a good start.
4. [Scope](ui:ctl.bassScope) sets how high a sound can be and still count as bass. The default is 100 Hz;
   for small speakers you can raise it a little.
5. Switch between [Processed](ui:ab.processed) and [Original](ui:ab.original).

## Other settings
- [Harmonics](ui:ctl.bassHarmonics) – how many harmonics to make. More sounds rougher.
- [Blend](ui:ctl.bassBlend) – the character of the harmonics. Leave it at 0 if you hear no difference.
- [Floor](ui:ctl.bassFloorActive) – leaves out sounds lower than this. Worth turning on for small speakers.
- [Harmonics only (Listen)](ui:ctl.bassListen) – you hear only what the module adds. Useful while adjusting; turn it off
  afterwards.

## What will you hear?
Fuller bass that is easier to follow. It does not bring the deepest rumble, because the speaker cannot play it.

## Common mistakes
- **You turned it on and nothing changed.** The amount is still at 0 dB.
- **A droning, rough sound.** It is too much. Lower the amount.
- **You only hear a strange, thin sound.** [Harmonics only (Listen)](ui:ctl.bassListen) was left on.
- **Loud parts distort.** The boost adds to that of the EQ. Turn on the [Limiter](ui:mod.limiter) module and lower the
  amount.

## Limits
- It colours the sound on purpose: it adds something to the music that is not on the recording.
- It does not help with a booming room and may make it worse. For that you need a room measurement.
