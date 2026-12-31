---
id: varhato-gorbe
title: "Erwartete Kurve: Was verspricht die Korrektur?"
lang: de
group: hangzas
order: 5.5
platforms: [linux, pi, windows, macos]
keywords: [erwartete Kurve, Filterdatei, Convolver, Zielband, berechnet]
phrases: [was bedeutet erwartet in der Grafik, was bewirkt die Filterdatei in meinem Raum, die Filterwirkung fehlt in der Grafik]
related: [celgorbe-profil, convolver, eredmeny-oldal, grafikon-kezelese]
checked: be48442d
source: be97da32bc1e
---

**Kurz gesagt:** Aus Ihrer Messung und der Korrektur berechnet die Grafik, was Sie im Raum hören würden. Das ist eine
Berechnung, keine neue Messung.

## Wofür ist das gut?
Die EQ-Kurve allein zeigt nur, was das Programm verändert. Die **erwartete Kurve** sagt mehr: sie rechnet die Korrektur zur
Raummessung hinzu, sodass Sie sehen, ob Sie der Zielkurve näherkommen.

## Was brauchen Sie?
- Für Lautsprecher: eine Raummessung und eine Zielkurve für Räume. Mit einer Kopfhörer-Zielkurve wird die Raummessung nicht
  verwendet.
- Für Kopfhörer: ein aus der AutoEq-Liste geladenes Profil. Gibt es eine Rohmessung, kommt sie mit dem Profil mit.
- Eine Korrektur: EQ-Bänder oder eine Filterdatei im Modul [Convolver](ui:mod.convolver).

## Schritte
1. Öffnen Sie die Seite [Klang](ui:view.sound) und wählen Sie das Modul [Equalizer](ui:mod.eq).
2. Wählen Sie in der Zeile über der Grafik bei [Ziel](ui:eqTarget.btn) eine Zielkurve.
3. In derselben Zeile schalten Sie um, was gezeigt wird: [Gemessen](ui:eqTarget.measured), [Ziel](ui:eqTarget.btn),
   [Erwartetes Ergebnis](ui:eqTarget.expected), [EQ-Kurve](ui:eqTarget.eqCurve). Bei Kopfhörern sind EQ-Kurve und ihre
   Punkte anfangs ausgeblendet.

## Bei Kopfhörern: Messung, Ziel und Abweichung
Dann lässt sich über der Grafik Folgendes schalten:

- [Gemessen (roh)](ui:eqTarget.measuredRaw): die Messung des Kopfhörers ohne Korrektur.
- [Ziel](ui:eqTarget.btn): die gewählte Zielkurve.
- [Abweichung](ui:eqTarget.diff): wie weit die Messkurve vom Ziel entfernt ist, als [Linie](ui:eqTarget.diffLine) oder
  [Fläche](ui:eqTarget.diffBand).
- [EQ-Kurve](ui:eqTarget.eqCurveShort) und [Nach EQ](ui:eqTarget.after): die Form der Korrektur und das erwartete Ergebnis.
- [Geglättet](ui:eqTarget.smoothed): glättet die kleinen Schwankungen der Messkurve.

Unter dem Mauszeiger erscheinen die Zahlen, bei der Quelle steht, wer gemessen hat. Mit einer Filterdatei heißt das Ergebnis
[Erwartetes Ergebnis](ui:eqTarget.expected).

Bei einem fertigen Kopfhörer-EQ wird zunächst das Ziel angezeigt, für das er erstellt wurde. Eine Zeile unter der Grafik
sagt, wenn es nicht bekannt ist, wenn Sie ein anderes gewählt haben oder wenn der EQ für andere Polster oder eine andere
Ausführung erstellt wurde; [EQ für dieses Ziel erstellen](ui:eqFor.make) berechnet einen eigenen für das gewählte Ziel.

## Was bedeutet der Hinweis?
- [Erwartet: gemessen + EQ](ui:eqTarget.expectedBadge) – die Messung und Ihre aktuellen EQ-Bänder zusammen.
- [Erwartet: gemessen + Filter (berechnet, nicht nachgemessen)](ui:eqTarget.expectedConv) – die Messung und die geladene
  Filterdatei zusammen.
- [Gemessene Kurve ohne Filter: Für diesen Filter hat die Oberfläche keine Daten. Laden Sie die Filterdatei erneut, um die erwartete Kurve zu sehen.](ui:eqTarget.expectedConvNoData)
  – das Filter wirkt trotzdem; es fehlt nur in der Zeichnung.

## Wenn Sie die Wirkung des Filters nicht sehen
Das Programm kann nur ein Filter zeichnen, das Sie in diesem Fenster seit dem letzten Öffnen geladen haben. Für ein aus
einem Profil wiederhergestelltes Filter gibt es keine Kurve. Laden Sie die Datei im Convolver-Panel erneut mit
[WAV / IRS durchsuchen...](ui:cv.browse), dann erscheint die Kurve.

## Was werden Sie hören?
Nichts. Das ist nur ein Bild; den Klang verändert die Korrektur.

## Häufige Fehler
- **Sie halten die Kopfhörerkurve für Ihr eigenes Exemplar.** Gemessen wurde ein anderes Paar; Ihres kann abweichen.
- **Sie halten es für eine Messung.** Die Wirklichkeit kann abweichen. Für eine sichere Antwort nutzen Sie
  [Prüfmessung…](ui:verify.openBtn) in der Messansicht.
- **Sie vergleichen mit einer alten Messung.** Haben Sie den Raum seither umgestellt, stimmt auch die erwartete Kurve nicht
  mehr.

## Grenzen
- Bei einer Vierkanal-Filterdatei zeichnet das Programm nur die Pfade links–links und rechts–rechts, nicht die gekreuzten.
- Die Kurve steht in der Grafik des Equalizers. Wählen Sie das Modul Convolver, sehen Sie dort die Wellenform des Filters.
