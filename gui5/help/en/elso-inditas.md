---
id: elso-inditas
title: "First start: what is where?"
lang: en
group: kezdo
order: 1
platforms: [linux, pi, windows, macos]
keywords: [getting started, tabs, language, theme, permission, engine]
phrases: [how do I start, just installed, what does this program do, where is everything]
related: [kesz-profil-fejhallgatohoz, zenelejatszas, nem-szol-semmi]
checked: cad1727
---

**In short:** Aqulify improves and shapes the music playing on your computer, and it has its own music player.

## What is it for?
It has two parts. One is the window you see. The other is the **engine**, which works on the sound in the background, even
when the window is closed. If the engine is not running, the settings do not affect the sound.

## When to read this
If you are seeing the program for the first time, or cannot find something in it.

## Steps
1. Look at the engine status in the top right corner. If it says “Engine” and a version number, all is well.
2. Allow access to the sound if the system asks. This differs by computer:
   - **Linux, Raspberry Pi:** in the system's sound settings, **Aqulify** should be the output.
   - **Windows:** the installer sets everything up. If you connect a new sound card, the program tells you if it has to be
     turned on separately.
   - **macOS 14.2 or later:** on first start, allow recording of the system audio. Older macOS versions also need a free
     virtual sound device (a program that looks like a sound card); Aqulify shows its name. If your output also has a
     microphone (such as a USB headset), or you use the virtual device, the Microphone permission is needed too. Aqulify does
     not record from the microphone for this.
3. Choose the language in the top bar, in the [Language](ui:ui5.language) list.
4. Start some music in any program and open the [Sound](ui:view.sound) tab. A picture of the music moves behind the curve.

## What is where?
- [Sound](ui:view.sound): shaping the sound, for example with the equaliser.
- [Library](ui:view.library): your own music, playlists and radio.
- [Now Playing](ui:nav.cover): the current track and the path the sound takes.
- [Tools](ui:nav.tools): headphone profile search, room measurement, remote control.
- [Settings](ui:nav.settings): sound device, player, appearance, updates.

If you cannot find a setting, type its name into the [Search settings](ui:set.search) field on the [Settings](ui:nav.settings) page. The ones you
need less often are under [More settings](ui:set.more).

You can also switch with the keyboard: Alt+1 to Alt+5. On the Sound page the first Tab shows the [Skip to the DSP chain](ui:chain.skip)
button; Enter takes you to the modules. The [Tools](ui:nav.tools) page opens where you last left it; the
[Tools](ui:nav.tools) button at the top left takes you back to the full list.

The **side panel** at the edge of the window holds the detailed settings, for example the list of sound modules. In a
small window it is hidden. The [Side panel](ui:ui5.inspectorToggle) button at the top brings it up.

## What will you hear?
By default nothing changes until you turn something on. To begin with, a headphone profile makes the biggest difference.

## Common mistakes
- **You closed the window and the sound changed too.** When you close it, the program asks what you want. If you choose
  [Quit](ui:close.quit), the engine stops as well and the sound returns to the original. To keep it running, choose
  [To tray](ui:close.trayWin) on Windows, [To menu bar](ui:close.trayMac) on macOS or
  [To background](ui:close.trayLinux) on Linux.
- **The program asks a question on startup.** [Restore](ui:restore.restore) brings back your last settings;
  [Defaults](ui:restore.default) starts with everything turned off.

## Limits
- On Linux, running in the background needs a desktop with an icon area (tray). Without one, you can only quit.
