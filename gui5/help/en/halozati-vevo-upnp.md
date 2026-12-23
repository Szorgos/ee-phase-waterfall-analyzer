---
id: halozati-vevo-upnp
title: "Network receiver and UPnP: music from your phone"
lang: en
group: beallitasok
order: 6
platforms: [linux, pi, windows, macos]
keywords: [UPnP, DLNA, network receiver, phone, NAS, remote]
phrases: [send music from my phone to the computer, use the computer as a network speaker, receive music from another device]
related: [vezerles-telefonrol, halozati-lejatszok, internetradio]
checked: 15b7bf5
---

**In short:** other devices can send music to Aqulify over the home network, and it plays on this computer's speakers.

## What is it for?
Your computer becomes a network player. You choose the music on the phone, and it plays on your good sound system, with your
sound settings.

## When to use it
There are two kinds, both off by default:
- [UPnP / DLNA player](ui:ao.upnp) – for an app that can send to a UPnP or DLNA player. The original file plays. It works on
  every system.
- [Network receiver](ui:ao.netRecv) – if your phone or computer looks for a network speaker among its own sound outputs.
  About CD quality. Only on Linux and Raspberry Pi.

## Steps
1. Open the [Settings](ui:nav.settings) → [Audio output](ui:dev.tabOutput) tab.
2. Turn on the one you need.
3. Give it a name if you like. This is what you will see on the phone.
4. Wait until the status line says it is running.
5. On the phone, choose this name as the player and start the music.

## What will you hear?
The music you chose on the phone, on the computer's speakers. Both devices must be on the same network.

## Common mistakes
- **You can't see it on the phone.** You are on a guest network, or the computer's firewall blocks it. UPnP needs port UDP
  1900 and TCP 49494.
- **[Network receiver](ui:ao.netRecv) doesn't start.** It needs a separate program. The app shows what to install with the
  package manager.
- **The volume doesn't change from the phone.** [Fixed volume (bit-perfect)](ui:ao.upnpFixed) is on.

## Limits
- UPnP has no password: anyone on the home network can control it. In [Only from these addresses](ui:ao.upnpAllow) you can
  say which devices it accepts.
- [Network receiver](ui:ao.netRecv) is not bit-perfect, and does not carry high-resolution music.
