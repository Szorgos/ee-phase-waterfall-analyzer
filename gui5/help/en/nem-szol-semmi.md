---
id: nem-szol-semmi
title: "There is no sound"
lang: en
group: kezdo
order: 8
platforms: [linux, pi, windows, macos]
keywords: [no sound, silent, output, engine, permission]
phrases: [no sound, headphones do not work, I hear nothing, silent, sound is gone, nothing plays]
related: [torz-vagy-recseg, elso-inditas, frissites-hibabejelentes]
checked: 8362dfa
---

**In short:** go through these steps in order. The first ones are the most common causes.

## When to read this
If there is no sound, or there is sound but your settings have no effect on it.

## Steps
1. **Volume.** Check the bar at the bottom of the window, the system volume and the amplifier. One of them may be muted.
2. **Is the sound going to the right place?** Open the [Settings](ui:nav.settings) → [Device](ui:dev.tabDevice) tab and in
   the [Output device (DAC)](ui:sink.label) list choose what you want to listen on. The **DAC** is the part or external box
   that passes the sound on to the headphones or the amplifier.
3. **Is the engine running?** Look at the top right corner. If it says [Engine offline](ui:engine.offline), close Aqulify
   completely and start it again.
4. **Is it playing to a network player?** If the bottom bar shows the name of another device, choose this computer again.
5. **Is another program holding the sound card?** Close other music players.

## If you use Linux (including Raspberry Pi)
- In the system's sound settings, **Aqulify** should be the output. If something else is selected, there is sound but your
  settings have no effect.

## If you use Windows
- The label [Standby – nothing playing](ui:engine.idle) is not an error. It disappears when music starts.
- If a yellow warning at the top says that audio processing is not running on this device, press the button in it. Tick the
  device in the list that opens, then restart the computer. New or re-paired devices may need this.

- Settings have no effect after an update? Restart the computer: the old plugin may still be loaded.

## If you use macOS
- If you see [Permission needed](ui:engine.macPermission), open System Settings → Privacy & Security → Screen & System Audio
  Recording. Allow Aqulify, and restart it if there is still no sound. If your output also has a microphone (such as a USB
  headset), the Microphone permission is needed too; Aqulify does not record from the microphone for this.
- macOS versions older than 14.2 also need a free virtual sound device. The program shows its name when you point at the
  status label at the top.

## Common mistakes
- **Only the other programs are silent.** You have turned on exclusive mode. The sound card is then used only by Aqulify's
  player. Turn it off on the [Settings](ui:nav.settings) → [Player](ui:dev.tabPlayer) tab.
- **You unplugged the headphones.** Plug them back in, or choose another output as in step 2.

## If none of this helps
Open the three dots in the top bar ([More actions](ui:ui5.moreMenu)) and choose
[Report a problem](ui:er.reportBtn). Select [No sound](ui:er.sym_noSound) there.
