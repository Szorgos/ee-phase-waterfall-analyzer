---
id: latvany-nezet
title: "Light show: five 3D visuals for your music"
lang: en
group: hangzas
order: 21
platforms: [linux, pi, windows, macos]
keywords: [light show, visual, 3D, time tube, tunnel, funnel, pearls, pearl tube, stereo, palette]
phrases: [3D music visualizer, what do the axes mean, calm tunnel motion, reduced motion]
related: [vizeses, analog-nezet, grafikon-kezelese]
checked: be48442d
---

**In short:** five 3D visuals drawn from the real audio spectrum; they do not alter the sound.

## What do the directions mean?
- **Pitch:** on [Time tube](ui:vis.kind.tube), [Pearls](ui:vis.kind.pearls) and [Pearl tube](ui:vis.kind.pearltube), pitch
  runs from left (bass) to right (treble). On [Tunnel](ui:vis.kind.tunnel) and [Funnel](ui:vis.kind.funnel), bass is at
  the bottom and treble is at the top.
- **Loudness:** distance from the centre axis (or height in Pearls) reflects how loud each frequency is.
- **Numbers:** the tubes show frequency below; Pearls show frequency, level (dB, relative to the current peak of the music) and
  elapsed time (s).
- **Time:** Time tube and Pearl tube wrap the last few seconds around the cylinder; Tunnel and Funnel stack rings in
  time; Pearls drift backwards as they age.
- **Left and right channels:** on [Tunnel](ui:vis.kind.tunnel) and [Funnel](ui:vis.kind.funnel), the left half is the left
  channel and the right half is the right channel. If an older engine does not send separate stereo spectra, both sides
  draw the shared spectrum and a small note appears on screen.

## Steps
1. Open the [Sound](ui:view.sound) page and pick [Light show](ui:vis.tab) at the top.
2. Choose one of the five visuals and pick a colour palette (each visual remembers its own palette).
   [Rainbow](ui:vis.pal.szivarvany) colours by pitch, the other palettes by loudness; the pearls are always coloured by pitch.
3. **Rotate it:** drag with the mouse and use the wheel to zoom. On the keyboard use the arrows, + and −; Home resets the view.
   None of the visuals turn by themselves.
4. Under [Settings](ui:nav.settings) the tubes have a [Diameter](ui:vis.diameter) and a [Rotation](ui:vis.turnMode) setting:
   the tube turns to the beat, or in the time you set. The other visuals have a speed, and Tunnel has a direction
   ([Incoming](ui:vis.tunnel.toward) / [Receding](ui:vis.tunnel.away)) and motion ([Calm](ui:vis.tunnel.calm) /
   [Lively](ui:vis.tunnel.lively)).
   The same place has the [Quality level](ui:vis.level): a higher level looks better but loads the graphics card more. This
   setting is shared with the 3D waterfall. If drawing stays too heavy for the computer, it switches to a lighter mode by itself.
5. Click [Fullscreen](ui:analog.fullscreen.enter) or double-click the canvas to expand.

## Comfort and reduced motion
- Keep Tunnel on [Calm](ui:vis.tunnel.calm) if movement bothers you: it does not sway and the centre stays still.
- When your system has reduced motion enabled, none of the visuals spin or sway—only the shape follows the music.

## What will you hear?
Nothing. The view only draws the outgoing audio signal.
