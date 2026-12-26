---
id: szobarajz
title: "Room plan: speaker positions and the bass"
lang: en
group: meres
order: 7.5
platforms: [linux, pi, windows, macos]
keywords: [room plan, floor plan, speaker position, corner, opening, passage, symmetry, panel, absorber, reflection, 3d, attic, sloped ceiling, l-shaped room, furniture]
phrases: [where should I put my speakers, speaker placed in a corner, open passage in the wall, attic room, l-shaped room, where should I sit in the room, room dimensions]
related: [elso-szobameres, eredmeny-oldal, gorbek-olvasasa, lecsenges-ajanlas]
checked: 2b20168
---

**In short:** you draw your room, and the program calculates how the bass may sound where you sit. You do not need a
microphone. **This is for guidance only: it does not replace a measurement with a measurement microphone.**

## What is it for?
Low notes bounce off the walls, so they become stronger at some points of the room and weaker at others. On the plan you can
drag the speakers and the listener, and you see at once how the curve moves. This saves you some furniture moving.

## Steps
1. On the [Tools](ui:nav.tools) page press [Open measurement](ui:meas.cardOpen), and choose the
   [Room plan](ui:meas.page.plan) page at the top.
2. Enter the [Dimensions](ui:roomplan.sizes) of the room: width, depth, height.
3. Drag the speakers and the listener to their places, or type the distances into the [Positions (m)](ui:roomplan.places)
   table.
4. Above the curve choose whether the left, the right or both speakers play.
5. Try another place, and compare the curve.

## Attic, L shape, alcove
If your room is not a rectangle, choose [Any shape · 3D](ui:shape.modeShape) at the top. This mode is experimental.

- **Shape.** Drag the corners on the [Top view](ui:shape.viewPlan). The + on the selected wall adds a corner, a double click
  removes one. You can also start from an L shape.
- **Angles and curves.** Walls can meet at any angle: drag the corner or type the angle. [Curved wall](ui:shape.arc) turns the
  wall into an arc; you can set its radius and whether it curves outward or inward.
- **Sloped ceiling.** Select a wall and tick [Sloped ceiling above this wall](ui:shape.slope). You can set how high the low
  side is and how wide the slope is. Any wall can have a slope, and so can several walls.
- **3D.** Drag to rotate the room, scroll to zoom. You can grab and move the speakers, the listener and the furniture.
- **Furniture and materials.** The program estimates how long the room rings when empty and when furnished. At the lowest notes
  furniture helps little, so the bass curve still assumes an empty room.

The graphics card does the calculation if it can; if not, the processor does it more slowly. For now, openings, neighbouring
rooms and panel positions are only available in the [Rectangular room](ui:shape.modeRect) mode.

## Speakers in the corners
The [Speakers into the corners](ui:roomplan.corners) button puts both speakers near the front corners. A corner usually makes
the lowest notes stronger. This can be good, but it can also cause booming: check the curve before you rearrange the room.

## An opening in the wall
If a wall has a passage without a door, or a part of the wall is missing, press [Add opening](ui:roomplan.openingAdd). Enter
which wall it is in, where it starts, and how wide and high it is. You can also slide it on the plan. You can add two
openings at most.

The program calculates as if the sound left through the opening and did not come back. If only one side wall has an opening,
the bass of the two speakers can differ; you can read this below the [Not symmetrical](ui:roomplan.symOff) label.

## Where could a panel go?
Turn on the [Panel positions](ui:roomplan.panels) switch above the plan. The program calculates from which point of the walls,
the ceiling and the floor the sound of the two speakers may first bounce to your seat. An absorbing panel could help the most at
these places, and a rug on the floor.

- **Colour and number.** The colour of the strip shows how strong the reflected sound may be: strong, medium or weak. The list
  on the right sorts the places by strength.
- **The panel.** Below the plan you can choose its material, its thickness and the air gap in front of the wall. The curve shows
  how much of each note it could absorb. A thicker panel and an air gap may reach lower notes too.
- **Dragging.** You can drag the seat and the speakers here too, and everything follows at once.
- **Back to the dimensions.** The room dimensions, the openings and the bass curve are shown again when you turn the switch off.

This too is a calculation, not a measurement. It does not know the furniture, the curtains or the direction of the speakers. It
uses typical values for the materials, not the data of a certain product, and below about 120 Hz the absorption is only an
estimate. At the lowest notes a corner trap may help more.
## If you have already measured
The measured curve is drawn over the calculated one. The program aligns its level to the calculated curve, so compare their
shape, not their height. A phone measurement is not drawn, because a phone can cut off the low notes.

## Why does the calculation differ from the measurement?
The program calculates with an empty room whose walls are all equally hard. Your room is different:

- **Furniture.** A sofa, a bed and a full bookshelf may absorb some of the bass too. The program uses the same absorption for every
  room, so in reality the peaks can be higher or flatter.
- **Doors, windows, light walls.** These may let some of the bass through. It also matters whether the door was open during the
  measurement.
- **Slanted walls, alcoves, beams.** They may reflect the sound from elsewhere, so a peak can move to another note.
  You can enter slanted walls and alcoves in the [Any shape · 3D](ui:shape.modeShape) mode.
- **The direction of the speaker.** In the calculation, the speaker plays equally in every direction. A real one is close to
  this at the lowest notes, but higher up it plays more and more towards the front, so there it matters which way it faces.
  The program does not know the sound of your own speaker either.
- **Inexact dimensions.** Even ten centimetres can move the valleys.

If the peaks are at about the same notes, the plan describes your room well. If not, check the dimensions, the positions and the
openings. If the two contradict each other, trust the measurement.

## What is it not for?
- **It is not a measurement.** The curve is [Calculated, not measured](ui:roomplan.notMeasured). No correction is made from
  it.
- **It does not find a place for you.** It only calculates what you put down.
- **It covers only the bass,** between 20 and 300 Hz. It says nothing about the tone or the stereo image.
- **The bass curve does not know the furniture** or the sound of your own speakers.

## Common mistakes
- **You take the curve as exact.** It shows the direction, not the dB values. Check your decision with a measurement.
- **Moving one speaker moves the other too.** Then [Move the two speakers together, mirrored](ui:roomplan.mirror) is ticked.
  Clear it if you want to move them separately.
- **The listener is too close.** The calculation needs at least half a metre from a speaker.
