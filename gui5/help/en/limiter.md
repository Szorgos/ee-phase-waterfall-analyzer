---
id: limiter
title: "Limiter: protection against peaks"
lang: en
group: hangzas
order: 13
platforms: [linux, pi, windows, macos]
keywords: [limiter, peak, distortion, True Peak, protection]
phrases: [peaks too high, distorts in loud parts, protect my speakers, clipping light]
related: [preamp-tulvezerles, torz-vagy-recseg, bass-enhancer]
checked: 15b7bf5
---

**In short:** if the sound would be too large for a moment, the Limiter quickly turns it down so that it does not distort.

## What is it for?
Digital sound has an upper limit. Anything above it is cut off with a crackle. The Limiter looks slightly ahead, gently lowers
the level before the peak, and then lets go. It works like a **safety net**.

## When to use it
- If you boost something with the EQ, [Bass Enhancer](ui:mod.bass) or another module.
- If the loud parts are distorted.

Often you don't turn it on yourself: when the program lowers the Preamp because of a boost, it starts the Limiter as well.

## Steps
1. Open the [Sound](ui:view.sound) page, choose the [Limiter](ui:mod.limiter) module and turn it on.
2. Leave everything else at the default. [Threshold](ui:ctl.limThreshold) is −1 dB: it keeps peaks below this.
3. Play loud music and watch the reduction meter. If it moves rarely and only a little, all is well.
4. If it works all the time, don't adjust the Limiter; reduce the boost or the Preamp instead.

## Other settings
- [Oversampling](ui:ctl.limOvs) – the default **True Peak** also watches for peaks that would only appear in the DAC, between
  two pieces of data. The **DAC** is the part that turns data into a signal you can hear.
- [Lookahead](ui:ctl.limLookahead) – how far ahead it looks. The sound is delayed by the same amount; the default is 5 ms, which
  you won't notice.
- [Attack](ui:ctl.limAttack) and [Release](ui:ctl.limRelease) – how quickly it grabs and lets go.
- [ALR (automatic level regulation)](ui:ctl.limAlr) – also holds back long loud parts. Off by default.
- **Gain Boost** – turns the music up to the threshold. Music gets louder but flatter; leave it off.

## What will you hear?
With good settings, nothing. If it works a lot, the music becomes flatter, or its level “breathes” with the drum hits.

## Common mistakes
- **Using the Limiter to make things louder.** It takes the life out of the music. Use the amplifier for loudness.
- **The distortion is still there.** The recording or the speaker itself may be distorting. Turn down the amplifier and listen
  again.

## Limits
- It does not protect your hearing: speakers can still play dangerously loud.
- At sample rates of 176.4 kHz and above, it does not check separately for peaks between two pieces of data.
