---
id: celgorbe-profil
title: "A target for each profile, and switching between speakers and headphones"
lang: en
group: hangzas
order: 4.5
platforms: [linux, pi, windows, macos]
keywords: [target curve, profile, quick switch, speakers, headphones, target band]
phrases: [switch quickly between speakers and headphones, my target curve disappeared, this profile has no target, one button for another profile]
related: [profil-mentese, varhato-gorbe, celgorbe-illesztes, auto-profil]
checked: 2b20168
---

**In short:** each profile remembers its own target curve, and two buttons let you switch between your speaker profile and
your headphone profile.

## What is a target curve?
The **target curve** shows on the graph what kind of sound you want to get close to. It is only a drawing: it does not change
the sound. Speakers, headphones and in-ears need different targets, because they are measured in different ways.

## The target changes with the profile
1. Open the [Sound](ui:view.sound) page, choose the profile, and the [Equalizer](ui:mod.eq) module.
2. In the row above the graph, click the name next to [Target](ui:eqTarget.btn), and choose from the list. The other settings
   (several targets, tolerance, tilt) are in the [View](ui:eq.viewMenu) menu, under [Target](ui:eqTarget.btn).
3. Done: the target belongs to this profile. With another profile you see the target of that profile.

The list starts with targets that suit your profile. Tick [All targets](ui:eqTarget.showAll) to see the others too.

The [Target](ui:st.target) part of the status row always tells which target is shown and what it is for. If it
says [this profile has no target](ui:st.targetNone), that is not an error: the sound is the same.

## The Speakers and Headphones buttons
1. Choose the profile you use with your speakers.
2. Press the three dots next to the profile name ([More profile actions](ui:preset.moreTitle)), and set it as the
   [Speakers](ui:quick.speaker) profile.
3. Do the same with the other profile, as the [Headphones](ui:quick.headphone) profile.

From now on there are two buttons next to the profile list, and one click loads the other profile. You only see a button that
already has a profile. You can clear it in the same menu.

## What will you hear?
Nothing from choosing a target curve. The quick switch is different: it loads the other profile, so the tone changes too.

## Common mistakes
- **You expect the output to change as well.** The button changes only the profile. Choose the output device separately. To
  tie a profile to a device, see the article about saving settings and tying them to a device.
- **An imported profile has no target.** Profiles loaded from your own file or from OPRA start without one. Choose a target
  for it.
- **The target is not on this computer.** A target you drew yourself stays on the computer where you made it. You can get a
  research target with the [Download](ui:tdl.btn) button that appears below the graph.

## Limits
- The setting of the two buttons belongs to the window on this computer and does not travel with the profiles.
- If you delete the profile of a button, the button cannot be pressed until you set another one.
