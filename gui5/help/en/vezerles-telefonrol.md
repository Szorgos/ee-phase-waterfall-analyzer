---
id: vezerles-telefonrol
title: "Control from a phone or another computer"
lang: en
group: kezdo
order: 6
platforms: [linux, pi, windows, macos]
keywords: [remote, phone, QR code, pairing, Wi-Fi, Bluetooth]
phrases: [my phone cannot find the computer, control from my phone, remote control, mobile app, control another computer]
related: [elso-inditas, zenelejatszas]
checked: 15b7bf5
---

**In short:** you can control the music and the sound settings from an Android phone or from another computer.

## What is it for?
You can skip tracks, set the volume and adjust the sound from the sofa. It is also useful when the music plays on a computer
without a screen.

## When to use it
When the phone and the computer are on the same home network. Do not turn it on in public Wi-Fi, because the connection is
not encrypted.

## Pairing a phone
1. Install the **Aqulify Remote** app on the phone from the Aqulify website.
2. On the computer, on the [Tools](ui:nav.tools) tab, press [Pair phone](ui:tools.btnRemote).
3. Turn on [Network access for the phone remote](ui:remote.enable). A QR code appears.
4. On the phone choose to pair a new computer and scan the QR code.

**Pairing** means that the computer remembers your phone. Without pairing, nobody can control the computer.

## Controlling another computer
1. On the other computer also open the remote control window, turn on network access and leave it open. It shows the address
   and the 6-digit code.
2. On this computer, on the [Tools](ui:nav.tools) tab, choose [+ Add machine…](ui:target.addMachine).
3. Enter the address and the code, then press [Pair and control](ui:target.btnPair).
4. The top of the window shows which computer you are controlling. To return, press
   [Switch to local machine](ui:target.switchBack).

## What will you hear?
The sound does not change. The music still plays on the computer you are controlling.

## Common mistakes
- **The code has expired.** A code is valid for a short time. Press [New code](ui:remote.newCode).
- **The phone sees the computer but does not connect.** The computer's firewall may be blocking it. If the window shows a
  command for this, you can copy it with the [Copy](ui:remote.firewallCopy) button.
- **It is not the same network.** From a guest Wi-Fi or mobile data the phone cannot see the computer.
- **You cannot change the music folders from the phone.** This needs a separate permission, given on the computer in the list
  of paired devices: tick the **Admin** box next to the phone.

## Limits
- The phone app is made for Android.
- As a fallback it also works over Bluetooth if the computer runs Windows or Linux. This is not available on macOS.
- If you lose a phone, you can block it in the list of paired devices with the [Remove](ui:remote.revoke) button.
