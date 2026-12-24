---
id: frissites-hibabejelentes
title: "Updating and reporting a problem"
lang: en
group: kezdo
order: 12
platforms: [linux, pi, windows, macos]
keywords: [update, new version, bug, log, privacy]
phrases: [how to update, is there a new version, I found a bug, where do I report, something broke, the program froze]
related: [nem-szol-semmi, torz-vagy-recseg]
checked: 8362dfa
---

**In short:** how to get the new version, and how to tell us when something goes wrong.

## Updating
At most once a day the program checks whether there is a new version, and tells you if there is. It sends no identifier.

1. Open the [Settings](ui:nav.settings) → [General](ui:dev.tabGeneral) tab.
2. Under [Updates](ui:upd.section) press [Check now](ui:upd.checkNow).
3. If there is a new version, you can read what has changed. Then press [Update](ui:upd.update).
4. The rest differs by computer:
   - **Windows:** the program downloads and checks the installer. Approve the Windows prompt. Aqulify closes and then
     restarts. When updating, the installer also restarts the Windows audio service if needed; the sound then drops out for
     a moment. If that fails, you have to restart the computer: if you run the installer yourself, its last page says so,
     but an update started from the program does not. If your settings do not affect the sound after an update, restart the
     computer.
   - **macOS:** the downloaded disk image opens. Quit Aqulify from its menu bar icon, drag the new Aqulify to the Applications
     folder in place of the old one, and start it.
   - **Linux, Raspberry Pi:** the program shows the command that suits your computer. Copy it with
     [Copy](ui:upd.copy) and run it in the terminal (command line). On some systems the new version also arrives with the system updates.

On Windows and macOS the program asks before it downloads anything. The first time you start the new version, the
[What's new](ui:whatsNew.title) list appears once.

Your settings and profiles are kept.

## Reporting a problem
1. Open the three dots in the top bar ([More actions](ui:ui5.moreMenu)) and choose
   [Report a problem](ui:er.reportBtn).
2. Select what went wrong.
3. Briefly describe what you did right before. This helps the most.
4. Look through what will be sent; the window shows it. Then press [Send](ui:er.sendBtn).
5. At the end you get a reference number. If you also write about the problem elsewhere, include it.

Without internet, you can save the report with the [Save to file](ui:er.saveBtn) button.

## What data is sent?
The program version, system information, the path of the sound, the model name of the sound card, the last lines of the engine
log, and what you type in the box. No name, computer name, folder name or address. We keep the report for 90 days.

The automatic, anonymous report is a separate switch: [Anonymous error reporting](ui:er.setting). It works only if you have
turned it on, and you can turn it off at any time.

## Common mistakes
- **The update fails.** Press [Update](ui:upd.update) again: the release page opens, and you can download it there yourself.
- **You type personal data in the description.** The program tries to filter it out, but it is safer not to enter names,
  addresses or passwords at all.

## Limits
- You cannot start an update while controlling another computer. Do it on the computer where Aqulify is running.
