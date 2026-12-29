---
id: meres-vizeses
title: "Der Messungs-Wasserfall: was er zeigt und wofür er gut ist"
lang: de
group: meres
order: 1.7
platforms: [linux, pi, windows, macos]
keywords: [Wasserfall, Messung, Abklingen, Rücken, Scheibe, CSD, drehen, Blickpunkt]
phrases: [was bedeuten die Rücken in der Messung, dreidimensionales Bild meines Raums, warum dröhnt der Bass nach, Wasserfall bei der Raummessung]
related: [zaj-zenges, lecsenges-ajanlas, gorbek-olvasasa, grafikon-tartomany]
checked: b7e9c07
source: 7ced73776696
---

**Kurz gesagt:** Zeigt, wie Töne in Ihrem Raum abklingen, nachdem der Testton aufgehört hat.

## Was zeigt er?
Ein dreidimensionales Bild, das Sie **drehen** können. Töne laufen von tief links nach hoch rechts. Die Höhe ist die
Lautstärke. Das Bild besteht aus Scheiben: der erste Augenblick liegt hinten, und jede Scheibe näher zu Ihnen liegt etwas
später.

Wo die Fläche rasch abfällt, klingt der Ton schnell ab. Wo ein langer **Rücken** auf Sie zukommt, schwingt dieser Ton lange
nach.

Mit dem Schalter [Farbe](ui:csd.color) wählen Sie, was die Farbe bedeutet: die Stärke des Tons oder die vergangene Zeit.

Das ist nicht derselbe wie der 3D-Wasserfall auf der Seite Klang. Jener zeigt Ihre Musik live; dieser zeigt Ihren Raum aus
einer Messung.

## Schritte
1. Drücken Sie auf der Seite [Werkzeuge](ui:nav.tools) auf [Messung öffnen](ui:meas.cardOpen).
2. Wählen Sie oben die Seite [Abklingen](ui:meas.page.decay) und dann die Ansicht [Wasserfall](ui:meas.view.csd).
3. Drücken Sie [Bereich](ui:chart.range), wählen Sie [Bass (10–200 Hz)](ui:chart.range.bass) und suchen Sie nach dem
   längsten Rücken.
4. Bewegen Sie den Zeiger darauf: das Programm zeigt Frequenz, Zeit und Pegel.

## Das Bild drehen
- **Mit der Maus ziehen:** drehen. **Mausrad:** zoomen. **Umschalt + ziehen:** verschieben.
- [Vorn](ui:wf3d.view.front): so startet das Bild, und so ist es am leichtesten zu lesen.
- [Seite](ui:wf3d.view.side): zeigt gut, wie lange jeder Ton dauert.
- [Oben](ui:wf3d.view.top): sieht dem Spektrogramm ähnlich.
- [Ansicht zurücksetzen](ui:wf3d.home) oder Doppelklick: zurück zur Startansicht.
- **Mit der Tastatur:** Pfeile drehen, + und − zoomen, Pos1 setzt zurück.

Unter [Darstellung](ui:wf3d.style) wählen Sie das Aussehen der Fläche: [Vorhänge](ui:wf3d.style.curtains),
[Weiche Fläche](ui:wf3d.style.surface) oder [Nur Linien](ui:wf3d.style.lines).

Das Programm merkt sich, von wo Sie zuletzt geschaut haben. Das Drehen ändert nur das Bild, nicht die Messung.

## Wofür ist er gut?
- Zeigt auf einen Blick, welcher tiefe Ton am längsten nachschwingt.
- Hilft zu verstehen, warum ein Ton dröhnt, selbst wenn der Frequenzgang dort nicht auffällt.
- Zum Vergleichen zweier Messungen, wenn Sie dazwischen etwas im Raum geändert haben. Stellen Sie für beide denselben
  Bereich ein.

## Wofür ist er nicht gedacht?
- **Genaues Ablesen.** Aus einem dreidimensionalen Bild lassen sich Zahlen schwer ablesen, und vordere Scheiben können
  hintere verdecken. Nutzen Sie dafür [Spektrogramm](ui:meas.view.spectrogram) und
  [Frequenzgang](ui:meas.view.response).
- **Rauschen erkennen.** Gleichmäßiges Rauschen sieht ebenfalls wie ein langer Rücken aus. Die Ansicht
  [Rauschen oder Nachschwingen](ui:meas.view.noise) trennt beides.
- **Beurteilen, ob Ihr Raum gut ist.** Dafür liefert die Ansicht [Nachhallzeiten](ui:meas.view.acoustics) eine Zahl.
- **Korrektur prüfen.** Die Wirkung des EQ sehen Sie mit einer neuen Messung.

## Häufige Fehler
- **Die Rücken im Bass erschrecken Sie.** In einem Wohnzimmer klingen tiefe Töne meist länger nach als hohe.
- **Sie vergleichen zwei Bilder mit verschiedenen Skalen oder Blickrichtungen.** Derselbe Raum sieht dann ganz anders aus.

## Grenzen
- Im Bass kann das Bild die Zeit nur unscharf zeigen. Nehmen Sie dort Unterschiede von wenigen Hundertstelsekunden nicht zu
  genau.
- Unterhalb des Grundrauschens der Messung sehen Sie nicht mehr den Raum, sondern das Hintergrundgeräusch.
- Hat der Computer keine 3D-Beschleunigung oder steht der Wasserfall auf der Seite Klang auf 2D, sehen Sie ein Standbild
  von vorn.
