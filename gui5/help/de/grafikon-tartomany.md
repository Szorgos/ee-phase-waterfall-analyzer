---
id: grafikon-tartomany
title: "Den Bereich einer Messgrafik einstellen"
lang: de
group: meres
order: 1.9
platforms: [linux, pi, windows, macos]
keywords: [Bereich, Grafik, Skala, Zoom, Achse, Messung]
phrases: [ich möchte nur den Bass sehen, Skala der Grafik ändern, 10 Hz bis 200 Hz anzeigen, die Messung passt nicht ins Bild]
related: [gorbek-olvasasa, zaj-zenges, meres-vizeses, grafikon-kezelese]
checked: b7e9c07
source: ece668031fce
---

**Kurz gesagt:** Mit der Schaltfläche [Bereich](ui:chart.range) legen Sie fest, von wo bis wo die Grafik Frequenz, Pegel
und Zeit anzeigt.

## Wofür ist das gut?
Wenn Sie sich nur für den Bass interessieren, ist die Gesamtansicht dafür zu klein. Außerdem eignet es sich gut, um zwei
Messungen mit genau derselben Skala zu vergleichen.

## Schritte
1. Drücken Sie auf der Seite [Werkzeuge](ui:nav.tools) auf [Messung öffnen](ui:meas.cardOpen) und wählen Sie eine Grafik.
2. Drücken Sie darüber auf [Bereich](ui:chart.range).
3. Geben Sie den Wert für [Niedrigster](ui:chart.range.min) und [Höchster](ui:chart.range.max) ein. Das Bild folgt sofort.

Es erscheinen nur die Felder, die für diese Grafik sinnvoll sind. Zeit erscheint zum Beispiel nur, wenn die Grafik auch Zeit
zeigt.

## Schnelltasten
- [Bass (10–200 Hz)](ui:chart.range.bass): der Bereich, in dem Räume dröhnen.
- [Voll (20 Hz – 20 kHz)](ui:chart.range.full): der gesamte hörbare Bereich.
- [An Messung anpassen](ui:chart.range.fit): das Bild passt sich den sichtbaren Kurven an.
- [Zurücksetzen](ui:chart.range.reset): der ursprüngliche Bereich kommt zurück.

Die Tasten Bass und Voll gibt es nur bei Grafiken, die den gesamten Hörbereich zeigen.

## Die Maus stellt dasselbe ein
In flachen Grafiken können Sie auch mit dem Mausrad zoomen. Das Programm ändert denselben Bereich, die Felder zeigen also
immer das, was Sie sehen. Zoomt das Rad nicht, halten Sie beim Drehen die Strg-Taste gedrückt. Hineingezoomt können Sie das
Bild auch mit der Maus ziehen. Ein Doppelklick bringt die volle Ansicht zurück. Beim dreidimensionalen Wasserfall zoomt das
Rad den Blickpunkt und ändert den Bereich nicht.

## Was merkt sich das Programm?
- Was Sie im Fenster [Bereich](ui:chart.range) einstellen, bleibt erhalten, getrennt für jede Grafik. Zoomen allein mit dem
  Mausrad hält bis zum Schließen des Programms.
- Die Grafiken [Vorher](ui:res.before) und [Nachher (berechnet)](ui:res.after) teilen sich einen Bereich, damit Sie sie
  vergleichen können.
- Der eingestellte Bereich gilt auch für Bild, Tabelle und Export.

## Was werden Sie hören?
Nichts. Nur das Bild ändert sich, nicht die Messung oder die Korrektur.

## Häufige Fehler
- **Die Kurve ist verschwunden.** Sie haben einen Bereich gewählt, in dem es keine Daten gibt. Drücken Sie
  [Zurücksetzen](ui:chart.range.reset).
- **Das Feld zeigt einen Fehler.** Der niedrigste Wert darf nicht über dem höchsten liegen, und beide dürfen nicht zu nah
  beieinander sein. Solange die Zahl ungültig ist, ändert sich die Grafik nicht.
- **Die Kurve wirkt flach.** Der Pegelbereich ist sehr breit. Auf einer engeren Skala sieht dieselbe Kurve viel welliger aus.

## Grenzen
- In der Phasengrafik lässt sich die senkrechte Achse nicht ändern.
- Unter 20 Hz erhalten Sie zwar ein Bild, aber der Testton reicht nicht so tief; dieser Teil ist daher nicht zuverlässig.
