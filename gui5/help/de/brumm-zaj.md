---
id: brumm-zaj
title: "Brummen und Rauschen"
lang: de
group: meres
order: 8
platforms: [linux, pi, windows, macos]
keywords: [Brummen, Rauschen, Messung, Mikrofon, Netzbrummen, Störabstand]
phrases: [Mikrofon brummt, Brummen bei der Messung, lauter Raum beim Messen, Netzbrummen]
related: [elso-szobameres, mikrofon-kalibracio, ellenorzo-meres, zaj-zenges]
checked: 8362dfa
source: b2649e3f8c0d
---

**Kurz gesagt:** Hintergrundgeräusche während einer Messung verfälschen das Ergebnis. Das Programm kann Netzbrummen erkennen.

## Wofür ist das gut?
**Brummen** ist ein tiefes Dröhnen aus dem Stromnetz (50 oder 60 Hz und deren Vielfache). Ist es in der Aufnahme enthalten,
kann es die gemessene Kurve verändern. Das Programm meldet es, und wenn das Brummen während der Messung gleichmäßig bleibt,
kann es entfernt werden.

## Wann sollten Sie es nutzen?
Wenn nach einer Messung vor Brummen gewarnt wird oder die Kurve unruhig ist.

## Schritte
1. Schließen Sie vor dem Messen das Fenster und schalten Sie Lüfter sowie laute Geräte aus.
2. Prüfen Sie nach der Messung, ob das Programm Netzbrummen erwähnt.
3. Falls angeboten, setzen Sie den Haken bei [Brummen bei den nächsten Messungen entfernen](ui:hum.toggle) und messen Sie
   erneut.
4. Woher kommt das Brummen? Berühren Sie das Metall am Mikrofonstecker. Wenn das Brummen nachlässt, kommt es nicht aus dem
   Raum.
5. Bei starkem Rauschen erhöhen Sie die Lautstärke etwas oder wählen eine größere [Länge des Testsignals](ui:room.sweepLen)
   (3, 6 oder 12 Sekunden).

## Was werden Sie hören?
Das Entfernen des Brummens verbessert die gemessene Kurve; den Klang Ihrer Musik verändert es nicht.

## Häufige Fehler
- **Es lässt sich nicht entfernen.** Ändert sich die Stärke des Brummens während der Messung, ist es vielleicht kein
  Netzbrummen, sondern zum Beispiel ein Lüfter.
- **Leises Testsignal in einem lauten Raum.** Das Programm meldet, dass der Hintergrund zu laut oder das Signal zu leise ist.
  Messen Sie zuerst mit höherer Lautstärke. Reicht das nicht, machen Sie den Raum leiser.

## Grenzen
- Es entfernt nur das Netzbrummen und seine ersten beiden Obertöne, kein anderes Rauschen.
- Ein längeres Testsignal hilft vor allem bei gleichmäßigem Rauschen; in einem leisen Raum gibt es kaum einen Unterschied.
- Bei einem Brummen mit geringer Wirkung bietet das Programm nichts an.
