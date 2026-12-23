---
id: video-kesik
title: "The sound lags behind the video"
lang: en
group: kezdo
order: 7
platforms: [linux, pi, windows, macos]
keywords: [delay, latency, video, sync, lip sync, browser]
phrases: [video out of sync, sound comes later than the picture, lips do not match, delay in games, audio lag]
related: [torz-vagy-recseg, mashogy-szol]
checked: 15b7bf5
---

**In short:** more precise sound processing takes time. Switch to low latency for watching videos.

## Why does it happen?
Some settings “look ahead” in the sound to work more precisely. To do so they have to wait a little. With music this does not
matter, because there is nothing to lag behind. With video, however, the sound can fall behind the lips.

## When to read this
If the sound comes later than the picture in films, games or calls.

## Steps
1. Open the [Tools](ui:nav.tools) tab and press [Open](ui:sq.openBtn) on the [Sound Quality](ui:sq.title) card.
2. **On Linux, Raspberry Pi and macOS:** in the [Live latency cap](ui:sq.cap.title) row choose
   [Always short](ui:sq.cap.mode.short).
3. **On Windows** this row is missing. Choose the [Low load](ui:sq.tierLow) tier instead.
4. Further down, under [Latency](ui:sq.latencySection), check the value of [Live path](ui:sq.liveMs). It shows how much the
   sound of other programs is delayed. **ms** means thousandths of a second.
5. Restart the video and watch a face that is speaking.

For listening to music you can switch back here at any time.

## What will you hear?
The sound matches the picture again. The tone changes very little or not at all, because only the way of calculating becomes
simpler.

## Common mistakes
- **Relying on Automatic mode in a browser.** [Automatic](ui:sq.cap.mode.auto) mode recognises known video players, but not
  the browser. If you watch videos there, you need “Always short”.
- **You are using Bluetooth headphones.** Bluetooth has a delay of its own. Try a cable; if that is fine, the program is not
  the cause.
- **The buffer is large.** The **buffer** is a small reserve of sound that the computer prepares in advance. On Linux and
  macOS, on the [Settings](ui:nav.settings) → [Audio output](ui:dev.tabOutput) tab, set [Buffer size](ui:ao.buffer) to
  [Automatic](ui:ao.auto).

## Limits
- No sound processor works entirely without delay, but a few thousandths of a second are not noticeable.
- Switching automatically by sound source works only on Linux and Raspberry Pi.
