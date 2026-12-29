---
id: grafikon-kezelese
title: "Die EQ-Grafik bedienen"
lang: de
group: hangzas
order: 3
platforms: [linux, pi, windows, macos]
keywords: [Grafik, Kurve, Zoom, Tastatur, Maus, Vergleich, Zielband]
phrases: [Grafik vergrößern, die Kurve ist verschwunden, Punkte mit der Maus ziehen, Ansicht zurücksetzen]
related: [parametrikus-eq, eq-szuromodok, preamp-tulvezerles]
checked: 15b7bf5
source: 91442252c810
---

**Kurz gesagt:** Wie Sie die EQ-Grafik vergrößern, verschieben und Kurven vergleichen.

## Was zeigt sie?
Die Töne laufen von tief links nach hoch rechts. Oben ist lauter, unten leiser. Die Linie ist die EQ-Kurve, die Punkte sind
die Bänder. Das bewegte Bild dahinter ist die gerade spielende Musik.

## Wann sollten Sie es nutzen?
Wenn Sie ein Band genau einstellen oder zwei Profile nebeneinander sehen möchten.

## Schritte
1. Öffnen Sie die Seite [Klang](ui:view.sound), wählen Sie das Modul [Equalizer](ui:mod.eq) und oben die Ansicht
   [Kurve + Spektrum](ui:ui5.stageCurve).
2. Klicken Sie auf einen Punkt. Ab jetzt wirken die Tasten auf dieses Band.
3. Wenn Sie sich beim Hineinzoomen verirren, öffnen Sie das Menü [Ansicht](ui:eq.viewMenu) über der Grafik und drücken Sie
   [Anpassen](ui:zoom.fit): die ganze Kurve wird wieder sichtbar.

## Maus und Tastatur
- **Doppelklick** auf eine freie Stelle: neues Band.
- **Punkt ziehen:** Tonhöhe und Lautstärke.
- **Mausrad** bei gewähltem Band: Breite (Q).
- **Strg + Mausrad:** seitlich zoomen. **Umschalt + Mausrad:** seitlich verschieben.
- **Strg + Umschalt + Mausrad:** senkrecht zoomen. **Alt + Mausrad:** hoch und runter verschieben.
- **Pfeiltasten:** gewähltes Band fein einstellen. Hoch und runter für Lautstärke, links und rechts für Tonhöhe.
- **Umschalt + hoch oder runter:** Breite. **Entf:** Band entfernen. **Pos1:** volle Ansicht.
- **In den Messgrafiken:** Pfeil links und rechts bewegen den Zeiger um 1/48 Oktave, mit Umschalt um 1/3 Oktave. Pos1 und
  Ende springen an den Rand der Grafik. Ein Klick sperrt den Zeiger; ein weiterer Klick oder Esc gibt ihn frei.

## Was kann sie sonst noch zeigen?
Die ersten drei liegen im Menü [Ansicht](ui:eq.viewMenu) über der Grafik.

- [Verzögerung (ms)](ui:eq.delayBtn) und [Phase (°)](ui:eq.phaseBtn): was der EQ mit dem Zeitverhalten der Töne macht. Für
  Fortgeschrittene.
- [Bänder](ui:zoom.bandLabels): beschriftet Bass, Mitten und Höhen.
- [Ziel](ui:eqTarget.btn): zeichnet eine Zielkurve hinter Ihre eigene, damit Sie sehen, wie weit Sie davon entfernt sind.
- [Vergleich](ui:eq.compareTitle): unter der Grafik können Sie bis zu zwei andere Profile oder Dateien neben Ihr eigenes
  legen.

## Was werden Sie hören?
Nichts. Zoomen, Zielkurve und Vergleich ändern nur das Bild. Der Klang ändert sich erst, wenn Sie ein Band bewegen.

## Häufige Fehler
- **Das Mausrad ändert die Breite nicht.** Klicken Sie zuerst in die Grafik und achten Sie darauf, dass ein Band gewählt ist.
- **Die Kurve ist verschwunden.** Sie liegt außerhalb der Ansicht oder ist ausgeschaltet. Drücken Sie
  [Anpassen](ui:zoom.fit) und prüfen Sie, ob [EQ-Kurve (dB)](ui:eq.curveBtn) eingeschaltet ist.
- **Sie haben ein Band versehentlich verschoben.** Tippen Sie die Zahl in den Bandeinstellungen wieder ein oder laden Sie das
  gespeicherte Profil erneut.

## Grenzen
- Sie können bis zu zwei Kurven gleichzeitig mit Ihrer eigenen vergleichen.
- Ein verglichenes Profil wird nur gezeigt, nicht abgespielt. Zum Anhören laden Sie es.
