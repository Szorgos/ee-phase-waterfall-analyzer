---
id: mashogy-szol
title: "The tone differs between two modes"
lang: en
group: kezdo
order: 10
platforms: [linux, pi, windows, macos]
keywords: [exclusive mode, sound enhancements, tone, laptop, difference]
phrases: [sounds different than before, better in the player than in the browser, different sound in the two modes, strange laptop sound]
related: [torz-vagy-recseg, kesz-profil-fejhallgatohoz]
checked: 15b7bf5
---

**In short:** if the same music sounds different in two cases, it usually takes two different paths, and something else is
shaping it on one of them.

## When to read this
If the tone changes when you turn exclusive mode on or off, although you changed nothing else. Or if Aqulify's player sounds
different from another program.

## Why does it happen?
Normally the sound goes through the system's mixer. **Exclusive mode** skips it: the player sends the music straight to the
sound card. On many laptops the manufacturer adds its own tuning to the system's path, for example a bass boost for small
speakers. Exclusive mode leaves this out, so it sounds different.

## Steps on Windows
1. Open the Windows settings: System → Sound.
2. Choose the output device you are listening on.
3. In the advanced settings, **Audio enhancements** should be off.
4. **Spatial sound** should be off as well.
5. Listen to both modes again. They should now sound the same.

If you like the factory tuning better, feel free to leave it on. This is a matter of taste, not a fault.

## Steps on Linux, Raspberry Pi and macOS
1. Check the system's sound settings and your other programs for a second equaliser. If there is one, turn it off.
2. On Linux the system's output should be **Aqulify**; otherwise the sound of other programs bypasses your settings.
3. On macOS try the music in exclusive mode too: [Settings](ui:nav.settings) → [Player](ui:dev.tabPlayer) →
   [Exclusive mode (hog mode)](ui:ao.exclusiveHog). It takes effect from the next track.

## What will you hear?
The two paths sound much closer to each other. If a difference remains, check the volume: louder almost always seems better.

## Common mistakes
- **Two corrections at once.** The headphones' own app and an Aqulify profile together are too much.
- **Other programs are silent in exclusive mode.** This is not a fault: only the player uses the sound card then.

## Limits
- Bluetooth compresses the sound, so it can always differ from a cable.
- External USB sound cards rarely have a factory tuning, so this usually does not happen with them.
