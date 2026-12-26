---
id: szobarajz
title: "Room plan: speaker positions and the bass"
lang: en
group: meres
order: 7.5
platforms: [linux, pi, windows, macos]
keywords: [room plan, floor plan, speaker position, corner, opening, passage, symmetry, panel, absorber, reflection, 3d, attic, sloped ceiling, l-shaped room, furniture, absorption, stone wool, passage, window]
phrases: [where should I put my speakers, speaker placed in a corner, open passage in the wall, attic room, l-shaped room, where to put an absorber panel, how thick should a panel be, where should I sit in the room, room dimensions]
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
- **Exact position.** On the [Positions (m)](ui:roomplan.places) card you can type how far each speaker and the listener are from
  the two nearest walls and from the floor. The wall numbers are shown in the top view. The arrow keys move them in 5 cm steps, with
  Shift in 1 cm steps.
- **Passages and windows.** Select a straight wall and add a [Passage](ui:shape.addDoor) or a [Window](ui:shape.window). Sound
  leaves through a passage; the program does not know the room behind it.
- **Furniture and materials.** You can set the size and colour of the furniture and the material of the surfaces. At the lowest
  notes furniture helps little, so the bass curve still assumes an empty room.
- **Saving.** Keep the finished room with [Save to file](ui:shape.save) and open it again at any time.

The graphics card does the calculation if it can; if not, the processor does it more slowly.

## Where could absorption help?
Next to 3D, choose the [Absorption](ui:shape.viewHeat) view. The program sends out millions of sound rays and calculates which
part of the walls, ceiling or floor sends the most early reflected sound to you. This can take up to half a minute.

The first time it asks how warm the room is: sound travels faster in warm air. You can enter it in °C, °F or kelvin.

1. **Look at the spots.** A redder spot sends more sound to where you sit. The numbered list sorts the places by strength.
   The moving lines show the path of the sound in slow motion: blue is [Direct sound](ui:shape.direct), yellow is
   [Reflected sound](ui:shape.reflected). The [Pause](ui:shape.pause) button stops the motion.
2. **Choose a number,** and below it you see how much each material may weaken the sound coming from there.
3. **Click a material,** and the program puts it up as a trial: it recalculates the spots and how long the room rings.
   With the [Before](ui:shape.before) – [After](ui:shape.after) slider you can compare the two.
4. **Build your own panel** under [Your own panel](ui:shape.own): material, thickness, air gap and density. A thicker panel and a
   larger air gap may reach lower notes too.

The program calculates the places and the effect; what goes where in the end is your decision. Below about 250 Hz sound no
longer travels like a ray; there the bass curve and a room measurement are your guide. The material values come from tables or
estimates, so the panel you buy may differ.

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
- **The bass curve does not know the furniture** or the sound of your own speakers. The absorption view knows the furniture, but not the direction of the speakers.

## Common mistakes
- **You take the curve as exact.** It shows the direction, not the dB values. Check your decision with a measurement.
- **Moving one speaker moves the other too.** Then [Move the two speakers together, mirrored](ui:roomplan.mirror) is ticked.
  Clear it if you want to move them separately.
- **The listener is too close.** The calculation needs at least half a metre from a speaker.
