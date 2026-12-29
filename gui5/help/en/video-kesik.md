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
1. Open the [Tools](ui:nav.tools) tab and press [Open](ui:sq.openBtn) next to [Sound Quality](ui:sq.title).
2. **On Windows and macOS:** in the [Live latency cap](ui:sq.cap.title) row, [Automatic](ui:sq.cap.mode.auto) mode
   switches to low latency by itself for browsers and known video players. For other programs choose
   [Always short](ui:sq.cap.mode.short).
3. **On Linux and Raspberry Pi:** if the sound is late in a browser, choose “Always short”.
4. Further down, under [Latency](ui:sq.latencySection), check the value of [Live path in total](ui:sq.path.total). It shows how much the
   sound of other programs is delayed; the parts are listed below it. **ms** means thousandths of a second.
5. Restart the video and watch a face that is speaking.

For listening to music you can switch back here at any time.

## What will you hear?
The sound moves closer to the picture. Meanwhile shorter filters work instead of the long, linear-phase ones. They shape
the tone in the same way, but their timing differs, so the sound may change slightly. The sound may dip for a moment when
switching.

## Common mistakes
- **You listen to music in a browser (Windows, macOS).** The program cannot see whether it is a video or music. Under the
  “Live latency cap” row, press “I listen to music in it” next to the browser. The choice is remembered.
- **Relying on Automatic mode in a browser on Linux.** There it only recognises known video players.
- **You are using Bluetooth headphones.** Bluetooth has a delay of its own. Try a cable; if that is fine, the program is not
  the cause.
- **The buffer is large.** The **buffer** is a small reserve of sound that the computer prepares in advance. On Linux and
  macOS, on the [Settings](ui:nav.settings) → [Audio output](ui:dev.tabOutput) tab, set [Buffer size](ui:ao.buffer) to
  [Automatic](ui:ao.auto).

## Limits
- No sound processor works entirely without delay, but a few thousandths of a second are not noticeable.
- About 10 seconds after the video, at a quiet moment, your chosen quality comes back.
- The “All audio” mode has a delay of its own. For video it also switches to a short one, but about a tenth of a second
  remains.
- If a video starts in “All audio” mode while music is playing, about 0.7 seconds of sound are skipped at the switch. If
  it was silent before, you hear nothing of this.
- If you press “I listen to music in it” while sound is playing, about the last 0.7 seconds are repeated.
- On macOS, recognising the sound source needs at least version 14.2.
