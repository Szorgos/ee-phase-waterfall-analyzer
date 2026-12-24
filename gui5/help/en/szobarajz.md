---
id: szobarajz
title: "Room plan: speaker positions and the bass"
lang: en
group: meres
order: 7.5
platforms: [linux, pi, windows, macos]
keywords: [room plan, floor plan, speaker position, corner, opening, passage, symmetry]
phrases: [where should I put my speakers, speaker placed in a corner, open passage in the wall, where should I sit in the room, room dimensions]
related: [elso-szobameres, eredmeny-oldal, gorbek-olvasasa]
checked: 2b20168
---

**In short:** you draw your room, and the program calculates how the bass sounds where you sit. You do not need a
microphone.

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

## Speakers in the corners
The [Speakers into the corners](ui:roomplan.corners) button puts both speakers near the front corners. A corner usually makes
the lowest notes stronger. This can be good, but it can also cause booming: check the curve before you rearrange the room.

## An opening in the wall
If a wall has a passage without a door, or a part of the wall is missing, press [Add opening](ui:roomplan.openingAdd). Enter
which wall it is in, where it starts, and how wide and high it is. You can also slide it on the plan. You can add two
openings at most.

The program calculates as if the sound left through the opening and did not come back. If only one side wall has an opening,
the bass of the two speakers can differ; you can read this below the [Not symmetrical](ui:roomplan.symOff) label.

## If you have already measured
The measured curve is drawn over the calculated one. The program aligns its level to the calculated curve, so compare their
shape, not their height. A phone measurement is not drawn, because a phone can cut off the low notes.

## What is it not for?
- **It is not a measurement.** The curve is [Calculated, not measured](ui:roomplan.notMeasured). No correction is made from
  it.
- **It does not find a place for you.** It only calculates what you put down.
- **It covers only the bass,** between 20 and 300 Hz. It says nothing about the tone or the stereo image.
- **It does not know the furniture,** slanted walls or the sound of your speakers. It calculates with an empty rectangular
  room.
- For an L-shaped room or an attic it is only a rough guide.

## Common mistakes
- **You take the curve as exact.** It shows the direction, not the dB values. Check your decision with a measurement.
- **Moving one speaker moves the other too.** Then [Move the two speakers together, mirrored](ui:roomplan.mirror) is ticked.
  Clear it if you want to move them separately.
- **The listener is too close.** The calculation needs at least half a metre from a speaker.
