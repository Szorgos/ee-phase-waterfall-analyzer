---
id: lecsenges-ajanlas
title: "How much decay is good?"
lang: en
group: meres
order: 1.8
platforms: [linux, pi, windows, macos]
keywords: [decay, reverberation, echo, recommended, dry, studio]
phrases: [my room echoes, the room is too dead, how much reverberation is right for music, are my room acoustics good, do I need a carpet or curtains]
related: [zaj-zenges, meres-vizeses, gorbek-olvasasa, szobarajz]
checked: b7e9c07
---

**In short:** for listening to music at home, a decay between 0.2 and 0.5 seconds is a good starting point. This is **a
recommendation, not a rule**: if you like it differently, that is not a mistake.

## What is decay?
It is how long the sound stays in the room after the music stops. More precisely: the time it takes to get 60 dB quieter. The
program looks at the average of the sounds between 200 Hz and 4 kHz.

## Where do you see it?
1. On the [Tools](ui:nav.tools) page press [Open measurement](ui:meas.cardOpen), and choose the
   [Decay](ui:meas.page.decay) page at the top.
2. Open the [Reverberation times](ui:meas.view.acoustics) view.
3. Choose what to compare with: [Listening at home](ui:decay.home) or [Studio (EBU / ITU)](ui:decay.studio).
4. See where the measured curve runs compared with the [recommended range](ui:decay.band), and read the sentence below it.

The studio comparison also needs the volume of the room. The program works it out from the dimensions in the
[Room plan](ui:meas.page.plan), or you can type it into the [Room volume (m³)](ui:decay.volume) field.

## The four grades
| Average decay | What does it mean? |
| --- | --- |
| below 0.2 s | Very dry. Music may sound lifeless. |
| 0.2–0.4 s | Pleasant. It is in the range recommended for studios. |
| 0.4–0.5 s | Good for a home, a little lively. |
| above 0.5 s | Echoey. A carpet, curtains, a bookshelf or absorbers can help a lot. |

## Why is a room that is too dead not good?
Some of the reflections belong to the music: they may make it sound spacious and alive. If you absorb all of them, the sound may come close and turn dry. Besides,
thin absorbers may mainly catch the high notes. The bass can keep ringing, so the sound can be dull and boomy at the same time.

## Why is the bass different?
In a small room, below 200 Hz the room does not fade evenly; single notes ring on their own. The average says nothing about
this, so there the program looks at each note.

The lower a note, the longer it can last before it disturbs you. According to research, with music this limit may be about
0.5 s at 63 Hz and about 0.12 s at 250 Hz. The program does not check this. But the [Noise or ringing](ui:meas.view.noise) view shows how long
each low note takes to die away, so you can compare it yourself.

## If the decay is long
- Large, soft surfaces may act on the midrange and the treble: a carpet, curtains, upholstered furniture, a bookshelf.
- For low notes, thick absorbers may help more.
- EQ does not make the echo of the room shorter. When a low note rings, turning down the part that is too strong can help.

## Where do the numbers come from?
- **EBU Tech 3276** (1998): 0.2–0.4 s for studios. A larger room goes with a longer time, for example 0.25 s for 100 m³.
- **ITU-R BS.1116-3** (2015): the same formula for rooms used in listening tests.
- **F. Toole**, Acoustics Today (2013): at most about 0.5 s for a room at home, so that speech stays clear.
- **Fazenda, Stephenson and Goldberg**, Journal of the Acoustical Society of America (2015): how long a low note can ring
  before we hear it.

## Common mistakes
- **You chase the number.** There is little difference between 0.35 and 0.45 s. Look for the notes that stand out first.
- **You measure an empty room.** Measure the way you usually listen: furnished, with the door closed.

## Limits
- Decay cannot always be calculated from a noisy measurement. In that case the program gives no verdict.
- The recommendation is for listening with speakers. With headphones, your room does not matter.
