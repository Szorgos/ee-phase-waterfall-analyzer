---
id: eq-szuromodok
title: "EQ filter modes and Decramp"
lang: en
group: hangzas
order: 2
platforms: [linux, pi, windows, macos]
keywords: [IIR, FIR, FFT, SPM, decramp, phase, delay]
phrases: [which eq mode is better, iir or fir, linear phase eq, pre ringing]
related: [parametrikus-eq, video-kesik, torz-vagy-recseg]
checked: cad1727
---

**In short:** the program can calculate the same EQ curve in several ways. The main difference between the modes is delay.

## What is it for?
The EQ curve says **how much** the sound should change. The filter mode is **how** the program calculates it.
- **IIR** – fast, does not delay the sound. High and low sounds shift slightly in time compared with each other. This is
  called a phase change, and with most music you cannot hear it.
- **FIR, FFT, SPM** – all sounds keep their place relative to each other (this is **linear phase**), but the whole sound arrives
  later. The three modes calculate differently, but their goal is the same. In FIR and FFT modes the
  [Bass bands:](ui:eq.lowBands) setting decides how the bass is handled (see below).

## When to use it
- For video, games and calls: **IIR**.
- For music: any of them. If you don't want to think about it, pick a sound quality level and it will choose for you.

## Steps
1. Open the [Sound](ui:view.sound) page and choose the [Equalizer](ui:mod.eq) module.
2. Choose from the [EQ mode:](ui:strip.eqMode) list above the graph.
3. Play music you know, and watch a video too. If the sound lags behind the picture, go back to **IIR**.

## Bass bands
This choice is shown only in FIR and FFT modes.
- [Accurate (recommended)](ui:eq.lowBandsExact): narrow bass bands act by exactly the amount you set. The phase in the bass
  is not linear. Room correction is calculated for this setting.
- [Fully linear](ui:eq.lowBandsLinear): the phase is linear everywhere, but narrow bass bands take only partial effect. The
  curve shows what you actually hear.

## What is Decramp?
In IIR and FIR modes, the shape of the bands can be slightly distorted at the highest sounds.
[Decramp:](ui:eq.decramp) (in the [More settings](ui:eq.moreMenu) menu) reduces this: the program calculates at a finer rate internally. **x2** can be a good start. **x3** and **x4** are
finer still, but use more processing power. For music with a high sample rate (176.4 kHz and above) the program does not use
it, because it is not needed there.

## What will you hear?
Usually nothing, or very little. The tone comes from the bands, not from the mode. When you change modes, the sound goes quiet
for a moment; this is not a fault.

## Common mistakes
- **Sound starts later or lags.** This is the price of linear phase. With 48 kHz sound, **SPM** adds about 85 milliseconds, and
  **FIR** and **FFT** about 128.
- **A faint sound just before a sharp hit.** With linear phase, very steep filters can cause a little ringing before the sound.
  If it bothers you, switch to IIR or use wider bands.
- **The program shows a different mode from the one you set.** On Linux and macOS the “live cap” may switch to a shorter mode
  so that sound from other programs is not delayed. Your setting is kept.

## Limits
- Leave the filter setting of each band as the profile set it. With another value, the same numbers can give a different curve.
- Linear phase is not “better quality”; it is a different compromise.
