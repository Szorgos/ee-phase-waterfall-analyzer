---
id: telefon-mikrofon
title: "Your phone as a microphone"
lang: en
group: meres
order: 9
platforms: [linux, pi, windows, macos]
keywords: [phone, microphone, measurement, path test, calibration, Android]
phrases: [measure with my phone, use my mobile as a microphone, I have no measurement microphone]
related: [elso-szobameres, mikrofon-kalibracio, vezerles-telefonrol]
checked: 8362dfa
---

**In short:** measuring with a phone is **experimental**. You can only look at the result: no correction is made from it.
The phone app for it has not been released yet.

## What is it for?
No long cable: you put the phone at the listening spot and the recording reaches the computer over Wi-Fi.

The phone may cut the lows and highs, and the test cannot reveal this. That is why the program suggests no filters from a
phone measurement, and why [Experimental](ui:rmic.experimental) stands next to
[Phone measurement microphone](ui:rmic.title) on the computer.

## When to use it
If you only want an idea of what the curve looks like. For correction, measure with a microphone connected to the computer.

## What do you need?
- A phone with Android 10 or newer, paired with your computer.
- Administrator access for the phone (set on the computer in [Phone remote](ui:remote.title)).
- A Wi-Fi connection, and the phone's microphone permission.
- A calibration file, if you have one.

## Steps
1. In the phone app, open [Measurement microphone and calibration](ui:ph.mic.open).
2. Choose the microphone; if you have a calibration file, add it with [Calibration…](ui:ph.mic.chooseCal).
3. Press [Arm for 10 minutes](ui:ph.mic.arm).
4. On the computer, in step 1 of the room measurement, under [Phone measurement microphone](ui:rmic.title), press
   [Test now](ui:rmic.testNow) (about 25 seconds, noise plays on the output). Do not move the phone.
5. If the path is verified, put the phone at the listening spot and start the measurement on the computer, or on the phone
   with [Start measurement](ui:ph.mic.measureStart).

You can look at the result in the computer's Measurement view. There is no corrected curve and no suggested filter, and
[Apply Correction](ui:room.applyBtn) cannot be pressed.

## What will you hear?
During the measurement the computer plays a test signal on the speakers.

## Common mistakes
- **Skipping the path test.** You can only measure with a phone on a verified path.
- **A Bluetooth microphone.** It cannot be used, because it compresses the sound.
- **The test blocks the phone.** It means the phone changes the recording, or noise, level or clock drift got in the way.
  Try it again.

## Limits
- No correction, refinement, bass proposal or subsonic cut suggestion is made from a phone measurement, and phase smoothing
  cannot be switched on either.
- If the series also has points measured with a microphone connected to the computer, delete the phone points: correction
  is available again.
- The “Recommended” mark only helps you choose among phone microphones.
- A built-in microphone usually has no calibration file, so the result is less accurate.
- The recording goes to the computer unencrypted over the local network.
- The test cannot find every kind of sound processing.
- The recording is not saved to a file.
