---
id: pi-kis-kijelzo
title: "Raspberry Pi with a small display"
lang: en
group: beallitasok
order: 8
platforms: [pi, linux]
keywords: [Raspberry Pi, small display, touchscreen, VU, reel, turntable]
phrases: [small touch screen, raspberry display, 7 inch screen, menus missing on small display]
related: [analog-nezet, megjelenes-nyelv, vezerles-telefonrol]
checked: 15b7bf5
---

**In short:** on a small touchscreen the program switches to a simpler view: cover, analogue machine and a few large buttons.

## What is it for?
On a palm-sized display the full interface is too small to use. The small view shows only what a player on a shelf needs.

## When to use it
If you connected a small display to the Raspberry Pi, for example 800×480. On a screen like this it turns on by itself.

## Steps
1. Start the program on the Pi. On a small screen the small view appears right away.
2. Swipe the machine sideways for another one: [VU](ui:pi.machine.vu), [Reel](ui:pi.machine.reel) or
   [Vinyl](ui:pi.machine.tt).
3. Open the [Display settings](ui:pi.settings) window with the gear.
4. Choose a layout: [Full](ui:pi.preset.full), [Machine and controls](ui:pi.preset.machineControls) or
   [Machine only](ui:pi.preset.machine).
5. If you can't see the buttons, touch the screen. They disappear again after a few seconds.
6. The [Desktop](ui:pi.desktop) button switches to the full interface.

## What will you hear?
The same sound. This is only the picture on the display; your sound settings keep working.

## Common mistakes
- **You want the small view on a large display too.** On the [Settings](ui:nav.settings) → [General](ui:dev.tabGeneral) tab,
  under [Small display (Pi) view](ui:pi.mode.title), choose [Small display](ui:pi.mode.pi).
- **You made the window small and it doesn't switch.** The program looks at the size of the screen, not of the window.
- **You want to change a setting that isn't here.** Switch to the full interface, or use the phone app.

## Limits
- The small view has no EQ editor and no measurement.
- The automatic switch happens on screens up to about 900×540.
- You can control a Pi without a display from your phone.
