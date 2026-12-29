---
id: magic-touch
title: "Magic Touch: automatische Klangverbesserung"
lang: de
group: hangzas
order: 7
platforms: [linux, pi, windows, macos]
keywords: [Magic Touch, automatisch, alte Aufnahme, Sprache, Rauschen, Brummen]
phrases: [Verbesserung mit einem Knopf, Klang schöner machen, alte Aufnahmen verbessern, alte Aufnahme rauscht, es soll einfach gut klingen]
related: [eredeti-feldolgozott, parametrikus-eq, autogain]
checked: 15b7bf5
source: 466fabcbb6ec
---

**Kurz gesagt:** Hört der Musik zu und korrigiert von selbst sanft, was fehlt oder stört.

## Wofür ist das gut?
Nicht jede Aufnahme ist gelungen. Eine klingt topfig, eine andere dumpf, und eine alte rauscht oder brummt. Magic Touch
analysiert den Ton laufend und korrigiert jeden Titel anders. Es macht nichts lauter: was herauskommt, ist so laut wie das,
was hineinging.

## Wann sollten Sie es nutzen?
- Bei Musik gemischter Qualität, etwa alten Aufnahmen und Radio.
- Bei Sprache und Podcasts, die schwer zu verstehen sind.

Wenn Sie gute Aufnahmen hören und genau das hören möchten, was darauf ist, lassen Sie es aus.

## Schritte
1. Öffnen Sie die Seite [Klang](ui:view.sound), wählen Sie das Modul [Magic Touch](ui:mod.magic) und schalten Sie es ein.
2. Spielen Sie Musik und warten Sie einige Sekunden. So lange braucht die Analyse.
3. Stellen Sie mit dem Regler [Magic Touch (Intensität)](ui:ctl.magicAmount) ein, wie stark es eingreifen soll. Standard
   sind 50 %.
4. Wählen Sie einen [Klangcharakter](ui:ctl.magicCharacter): [Natürlich](ui:mt.charNatural), [Warm](ui:mt.charWarm),
   [Hell](ui:mt.charBright) oder [Räumlich](ui:mt.charSpacious).
5. Wechseln Sie zwischen [Verarbeitet](ui:ab.processed) und [Original](ui:ab.original).

[Inhaltstyp](ui:ctl.magicContent) kann auf [Automatisch](ui:mt.contentAuto) bleiben. Irrt sich das Programm, wählen Sie
Musik, Sprache oder alte Aufnahme selbst.

## Was werden Sie hören?
Eine dezente Änderung, die sich von Titel zu Titel unterscheidet. Bei einer guten Aufnahme vielleicht nichts. Bei einer
schlechten klarere Mitten, lebendigere Höhen und weniger Rauschen.

Wenn Sie neugierig sind, was es gerade tut, öffnen Sie [Details / Diagnose](ui:mt.diagTitle).

## Häufige Fehler
- **Sie haben es eingeschaltet und hören keinen Unterschied.** Die Aufnahme ist wahrscheinlich gut. Probieren Sie einen alten
  oder einfachen Titel.
- **Es ist zu viel.** Über 100 % sind Sie im Bereich [Kräftig](ui:mt.bold), in dem sich auch gute Aufnahmen hörbar ändern.
  Gehen Sie zurück in Richtung Standard, 50 %.
- **Zwei Dinge korrigieren gleichzeitig.** Wenn Sie im EQ zusätzlich die Höhen stark anheben, kann beides zusammen scharf
  klingen.

## Grenzen
- Was auf einer Aufnahme fehlt, kann es nicht wirklich zurückholen; es macht den Klang nur angenehmer.
- Die Rauschminderung kann eine kleine Verzögerung hinzufügen. Ihren Wert sehen Sie in den Details.
