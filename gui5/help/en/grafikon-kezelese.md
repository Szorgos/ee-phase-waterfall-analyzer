---
id: grafikon-kezelese
title: "Using the EQ graph"
lang: en
group: hangzas
order: 3
platforms: [linux, pi, windows, macos]
keywords: [graph, curve, zoom, keyboard, mouse, compare, target band]
phrases: [zoom the graph, the curve disappeared, drag points with the mouse, reset the view]
related: [parametrikus-eq, eq-szuromodok, preamp-tulvezerles]
checked: 15b7bf5
---

**In short:** how to zoom, move and compare curves on the EQ graph.

## What does it show?
Sounds run from low on the left to high on the right. Up is louder, down is quieter. The line is the EQ curve and the points
are the bands. The moving picture behind them is the music playing now.

## When to use it
When you want to set a band precisely, or see two profiles side by side.

## Steps
1. Open the [Sound](ui:view.sound) page, choose the [Equalizer](ui:mod.eq) module, and at the top choose the
   [Curve + live spectrum](ui:ui5.stageCurve) view.
2. Click a point. From now on, the keys act on this band.
3. If you get lost while zoomed in, open the [View](ui:eq.viewMenu) menu above the graph and press [Fit](ui:zoom.fit): the
   whole curve becomes visible.

## Mouse and keyboard
- **Double-click** an empty spot: new band.
- **Drag a point:** pitch and loudness.
- **Mouse wheel** with a band selected: width (Q).
- **Ctrl + wheel:** zoom sideways. **Shift + wheel:** move sideways.
- **Ctrl + Shift + wheel:** zoom vertically. **Alt + wheel:** move up and down.
- **Arrow keys:** fine-tune the selected band. Up and down for loudness, left and right for pitch.
- **Shift + up or down:** width. **Delete:** remove the band. **Home:** full view.
- **On the measurement graphs:** the left and right arrows move the cursor by 1/48 octave, with Shift by 1/3 octave. Home
  and End jump to the edge of the graph. A click locks the cursor; another click or Esc releases it.

## What else can it show?
The first three are in the [View](ui:eq.viewMenu) menu above the graph.

- [Delay (ms)](ui:eq.delayBtn) and [Phase (°)](ui:eq.phaseBtn): what the EQ does to the timing of sounds. For advanced users.
- [Bands](ui:zoom.bandLabels): labels the bass, the midrange and the treble.
- [Target](ui:eqTarget.btn): draws a target curve behind yours, so you can see how far from it you are.
- [Compare](ui:eq.compareTitle): below the graph, you can put up to two other profiles or files next to your own.

## What will you hear?
Nothing. Zooming, the target band and comparing only change the picture. The sound changes when you move a band.

## Common mistakes
- **The wheel does not change the width.** Click the graph first, and make sure a band is selected.
- **The curve has disappeared.** It is outside the view, or turned off. Press [Fit](ui:zoom.fit), and check that
  [EQ curve (dB)](ui:eq.curveBtn) is on.
- **You moved a band by accident.** Type the number back in the band's settings, or load a saved profile again.

## Limits
- You can compare up to two curves with your own at a time.
- A compared profile is only shown, not played. To hear it, load it.
