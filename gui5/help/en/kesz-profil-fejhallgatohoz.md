---
id: kesz-profil-fejhallgatohoz
title: "A ready-made profile for your headphones"
lang: en
group: kezdo
order: 2
platforms: [linux, pi, windows, macos]
keywords: [headphones, earphones, AutoEq, OPRA, EQ, import]
phrases: [set up my headphones, better sound from my headphones, ready made settings for earphones, find my headphone model]
related: [profil-mentese, video-kesik, torz-vagy-recseg]
checked: be48442d
---

**In short:** find your headphone model and load a ready-made sound setting for it.

## What is it for?
Every headphone sounds a little different: one has a lot of bass, another has sharp treble. Other people have already
measured most well-known models and calculated a correction from the measurement. We call this correction a **profile**. It
sets the equaliser (the **EQ**) for you.

## When to use it
For headphones and earphones. It is not meant for speakers, where the room matters too: those need a room measurement.

## Steps
1. Open the [Tools](ui:nav.tools) tab and, under [AutoEq & Profile Importer](ui:imp.title), press
   [Search & import](ui:tools.btnAutoEq).
2. Stay on the [AutoEq Headphone Search (8,850+ models)](ui:imp.tabOnline) tab.
3. Type the model, for example just its number or part of its name.
4. One model can have several results, because several people have measured it. Below each row you can see who did. If you
   don't know which one you need, start with the first.
5. Press [Load](ui:imp.load) next to it. The profile takes effect at once and is added to your list.
   The measurement and the target curve are downloaded with it, if available; you see them on the graph of the Sound page.
6. Close the window and open the [Sound](ui:view.sound) tab. While music is playing, switch between
   [Processed](ui:ab.processed) and [Original](ui:ab.original).

If your model is not there, try the [OPRA EQ database](ui:imp.tabOpra) tab. This database has to be downloaded once,
about 12.6 MB.
A setting loaded from here also gets a measured curve if a headphone of the same name has been measured; if not, the program
says so.
The list of versions also shows which target each one was made for, if the database names it.

Loaded profiles also appear in a list on the [Tools](ui:nav.tools) page. Filter it with [Find a profile…](ui:preset.searchPh), and switch back to an earlier one with
[Apply](ui:bj.apply).

## What will you hear?
A more balanced sound: ranges that were too strong step back, weak ones come forward. It may feel unusual at first. Listen
for half an hour before you decide. When you compare, the program matches the two volumes, so that the louder one does not
simply seem better.

## Common mistakes
- **The music got quieter.** This is intentional. The profile lowers the overall level so that boosted sounds do not
  distort. Turn the volume up.
- **You loaded the wrong profile.** Models with similar names can differ a lot. Check the exact name on the headphones.
- **Two corrections at once.** Turn off the equaliser in the headphones' own app or in your music player.

## Limits
- Searching works with the program alone; downloading a profile also needs the internet.
- A profile was made for one measured pair. Yours may differ slightly, and so may worn ear pads or the way you wear them.
