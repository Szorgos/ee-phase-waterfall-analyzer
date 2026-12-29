---
id: ellenorzo-meres
title: "Prüfmessung: Hat die Korrektur geholfen?"
lang: de
group: meres
order: 4
platforms: [linux, pi, windows, macos]
keywords: [Prüfmessung, Verfeinerung, Durchgang, Raumkorrektur]
phrases: [hat die Korrektur geholfen, nochmal messen, Ergebnis nach Korrektur prüfen]
related: [elso-szobameres, gorbek-olvasasa, bal-jobb-bekotes]
checked: 8362dfa
source: 994afe38f37c
---

**Kurz gesagt:** Sie messen mit eingeschalteter Korrektur noch einmal und sehen in Zahlen, ob der Klang näher am Ziel liegt.

## Wofür ist das gut?
Die Korrektur ist eine Berechnung, aber der Raum ist echt. Diese Messung zeigt, was tatsächlich herausgekommen ist. Bleibt
ein Unterschied übrig, bietet das Programm eventuell eine Verfeinerung an.

## Wann sollten Sie es nutzen?
Nach dem Anwenden der Raumkorrektur, bevor Sie das Mikrofon wegräumen.

## Schritte
1. Messen Sie zuerst und wenden Sie dann die Raumkorrektur an. Ohne das gibt es nichts zu vergleichen.
2. Drücken Sie in der Messansicht auf [Prüfmessung…](ui:verify.openBtn).
3. Stellen Sie das Mikrofon wieder an **denselben Platz** wie bei der ersten Messung. Das Programm sagt Ihnen, welche Position
   als Nächstes dran ist.
4. Drücken Sie [Prüfmessung starten](ui:verify.startSweep) und bleiben Sie ruhig.
5. Wiederholen Sie das an den anderen Positionen und drücken Sie dann [Ergebnis ansehen](ui:verify.viewResult).
6. Schauen Sie unter [Prüfung](ui:verify.sectionTitle), ob die Abweichung von der Zielkurve kleiner geworden ist.
7. Schlägt das Programm eine Verfeinerung vor, können Sie sie anwenden und noch eine Runde messen.

## Was werden Sie hören?
Von der Messung selbst nichts. Die Verfeinerung ist eine kleine Änderung: die Hauptarbeit hat die erste Korrektur geleistet.

## Häufige Fehler
- **Sie stellen das Mikrofon woanders hin.** Dann messen Sie den Unterschied zwischen den Plätzen, nicht die Korrektur.
- **Sie nutzen ein anderes Mikrofon als beim ersten Mal.** Das Programm warnt Sie, weil der Vergleich nicht genau wäre.
- **Sie haben zwischendurch den EQ geändert.** Messen Sie alle Positionen mit der aktuellen Einstellung neu.
- **Sie jagen der Null hinterher.** Ist die Abweichung kleiner als der Unterschied zwischen den Positionen, stoppt auch das
  Programm.

## Grenzen
- Wurde die Prüfmessung mit einem Telefon gemacht, entsteht keine Verfeinerung und die Korrektur ändert sich nicht.
- Während dieser Messung läuft nur die Korrektur. Klangändernde Module wie Loudness sind aus.
- Auch die Verfeinerung kann tiefe Täler nicht auffüllen. Dabei hilft nur, Lautsprecher oder Sitzplatz zu verschieben.
- Bei einer aus einer Datei geladenen Messung lässt sich die Verfeinerung nicht anwenden.
