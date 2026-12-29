---
id: meresek-tara
title: "Messungsspeicher: alte Messungen und ihr Vergleich"
lang: de
group: meres
order: 7.8
platforms: [linux, pi, windows, macos]
keywords: [alte Messung, gespeicherte Messung, Vergleich, vergleichen, Archiv, wieder öffnen]
phrases: [wo sind meine alten Messungen, zwei Messungen vergleichen, was hat der Absorber verbessert, Messung speichern]
related: [elso-szobameres, eredmeny-oldal, szobarajz, gorbek-olvasasa]
checked: 200b22f2
source: f5a72bdf4874
---

**Kurz gesagt:** Jede Raummessung wird automatisch aufbewahrt. Sie können jede wieder öffnen und zwei übereinanderzeichnen,
um zu sehen, was sich verändert hat.

## Wo finde ich das?
Drücken Sie auf der Seite [Werkzeuge](ui:nav.tools) auf [Messung öffnen](ui:meas.cardOpen) und wählen Sie oben
[Messungen](ui:meas.page.archive).

## Zwei Messungen vergleichen
1. Klicken Sie eine Messung in der Liste an: das wird A.
2. Klicken Sie eine weitere an: das wird B. Die Schaltfläche [Tauschen](ui:arch.swap) tauscht beide.
3. Die obere Grafik zeigt beide Kurven, die untere die [Differenz](ui:arch.diff).

Drei Zahlen fassen die Änderung zusammen: wo der Unterschied am größten ist, wie viel näher die Kurve an die Zielkurve
rückte und wie sich die Nachhallzeit bei 1 kHz änderte. Was sich aus den beiden Messungen nicht berechnen lässt, wird nicht
angezeigt.

**Für einen guten Vergleich** stellen Sie das Mikrofon an denselben Platz, nutzen dieselbe Lautstärke und ändern jeweils nur
eine Sache. Das Programm richtet beide Kurven in den Mitten aneinander aus, damit Sie die Klangänderung sehen, nicht die
Lautstärke.

## Eine alte Messung öffnen
Die Schaltfläche [Öffnen](ui:arch.open) lädt die Messung samt ihrer genauen Aufnahme. Analysen, Abklingen und Korrektur
arbeiten dann damit. Ihre aktuelle Messung wandert ebenfalls in den Speicher.

## Name, speichern, löschen
- Neue Messungen werden ohne Namen mit ihrem Datum gespeichert. Über [Umbenennen…](ui:meas.rename) geben Sie ihnen einen.
- [In Datei speichern](ui:arch.export) schreibt die Kurven in eine Textdatei.
- [Aus Datei…](ui:arch.fromFile) öffnet eine früher komplett in einer Datei (.json) gespeicherte Messung.
- Das Programm löscht nie eine Messung von selbst. Was Sie löschen, lässt sich nicht wiederherstellen.

## Häufige Fehler
- **Zwei verschiedene Mikrofone.** Dann kann der Unterschied von den Mikrofonen stammen, nicht nur vom Raum.
- **Mehrere Dinge gleichzeitig geändert.** Dann lässt sich nicht erkennen, was welche Wirkung hatte.
