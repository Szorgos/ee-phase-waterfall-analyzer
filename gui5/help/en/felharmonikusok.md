---
id: felharmonikusok
title: "Harmonics: a more colourful sound with overtones"
lang: en
group: hangzas
order: 11
platforms: [linux, pi, windows, macos]
keywords: [harmonics, overtones, warmth, tube model, tape, even, odd]
phrases: [I want a warmer sound, what are even harmonics, tube amplifier model, the sound is too sterile]
related: [bass-enhancer, eredeti-feldolgozott, limiter]
checked: 8fa287e5
---
**In short:** it adds quiet overtones to the music, set separately for each band. This is a matter of taste, not a repair.

## What is it for?
Every sound has overtones: two, three, four and five times the frequency of the note. They give the sound its colour. The
module adds a little of these. **Even** overtones blend in, **odd** ones stand out more.

## Steps
1. Open the [Sound](ui:view.sound) page and choose the [Harmonics](ui:mod.harmonics) module.
2. Pick a mood. This also turns the module on.
3. Set the [How much?](ui:harm.amount) slider, or type the number next to it. Double-click it to go back to 100%.
4. Switch between [Processed](ui:ab.processed) and [Original](ui:ab.original).

## Other settings
- **Bands:** lows, mids and highs are set separately. You can drag the limits on the picture.
  Double-clicking a band's slider puts it back to the value of the chosen mood.
- [Only this band acts](ui:harm.solo) – the music stays complete; only the effect of the other bands goes silent.
- [At equal loudness](ui:harm.match) – leave it on, otherwise the louder one seems better.
- [Grows with loudness](ui:harm.dynLoud) – quiet parts stay clean, loud ones get more colour.

## Tube model
A calculated model of two tube circuits, not the sound of a particular amplifier. [Single-ended](ui:harm.single) gives
mostly the 2nd harmonic, [Push-pull](ui:harm.pp) mostly the 3rd. We calculate an output stage without feedback. Most real
push-pull amplifiers use feedback, so their distortion is lower. During long loud passages the push-pull stage compresses
slightly, as the self-adjusting operating point of tubes does. At realistic settings the effect is subtle, often barely
audible.

The columns are the values of the model at the current signal level, not distortion measured on the music.

[Speaker interaction](ui:harm.load) shows what the output resistance of a tube amplifier would do with an average two-way
speaker. Leave it off with a real tube amplifier, room correction or headphones.

## Common mistakes
- **Muddy, rough sound.** Too much. With many instruments, less is enough.
- **It distorts in loud parts.** Turn on the [Limiter](ui:mod.limiter) module.
- **I barely hear a difference.** With a gentle mood or a realistic tube setting, that is fine.

## Limits
- This is deliberate colouring: it adds something that is not on the recording.
- The picture of the moods is calculated and shows the added part enlarged.
- The tube model does not include an output transformer, power supply or driver stage.
- It does not run above 384 kHz.
