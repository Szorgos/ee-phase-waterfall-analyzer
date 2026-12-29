---
id: melyik-mikrofon
title: "Welches Messmikrofon sollten Sie wählen?"
lang: de
group: meres
order: 10
platforms: [linux, pi, windows, macos]
keywords: [Messmikrofon, UMIK-1, UMIK-2, iMM-6, iMM-6C, UMM-6, Seriennummer, Kauf]
phrases: [welches Mikrofon soll ich kaufen, Messmikrofon Empfehlung, welches Mikrofon taugt zum Messen, ich habe kein Messmikrofon, USB Mikrofon für Raummessung]
related: [mikrofon-kalibracio, elso-szobameres, telefon-mikrofon]
checked: 7cfeec7
source: 58d91a7e9f09
---

**Kurz gesagt:** Kaufen Sie ein Messmikrofon, für das der Hersteller anhand der Seriennummer eine Kalibrierungsdatei genau
für Ihr Exemplar bereitstellt.

## Warum ist die Seriennummer wichtig?
Selbst zwei Mikrofone desselben Typs unterscheiden sich. Die **Kalibrierungsdatei** beschreibt die Fehler des Mikrofons, und
das Programm zieht sie von der Messung ab. Eine allgemeine Datei für das Modell weiß nicht, wie Ihr Exemplar abweicht.

## Einige Beispiele
| Typ | Anschluss | Für wen gedacht? |
| --- | --- | --- |
| miniDSP UMIK-1 | USB | Für einen Computer. Misst mit 48 kHz und bietet sowohl eine 0°- als auch eine 90°-Datei. |
| miniDSP UMIK-2 | USB | Für einen Computer, wenn auch Abtastraten über 48 kHz nötig sind. Ebenfalls mit 0°- und 90°-Datei. |
| Dayton Audio UMM-6 | USB (Kabel liegt bei) | Für einen Computer. |
| Dayton Audio iMM-6C | USB-C | Für einen Computer mit USB-C-Anschluss. Klein und leicht mitzunehmen. |
| Dayton Audio iMM-6 | 3,5-mm-Klinke (vierpolig) | Für einen Computer mit kombinierter Kopfhörer- und Mikrofonbuchse (Headset). |

Für jedes dieser Modelle gibt es auf der Website des Herstellers eine Kalibrierungsdatei nach Seriennummer. Beim iMM-6C
wählen Sie auf der Download-Seite des Herstellers den Typ iMM-6.

Das sind nur Beispiele. Jedes andere Messmikrofon ist genauso geeignet, wenn der Hersteller jedes einzelne Exemplar
kalibriert.

## Wohin sollte das Mikrofon zeigen?
- **90°-Datei:** richten Sie das Mikrofon nach oben, zur Decke. Wenn Sie eine solche Datei haben, nutzen Sie diese.
- **0°-Datei:** richten Sie das Mikrofon auf die Lautsprecher.
- **Nicht sicher, welche Sie haben?** Die Produktseiten und Anleitungen von Dayton Audio nennen nicht, für welche Richtung
  die Datei gilt. Fragen Sie beim Hersteller nach, bevor Sie die Höhen anhand der Messung korrigieren.

Die Richtung zählt vor allem in den Höhen. Datei und Ausrichtung des Mikrofons müssen immer zusammenpassen.

## Für Computer oder Telefon?
Für eine Korrektur schließen Sie das Mikrofon an den Computer an. Das Messen mit dem Telefon ist experimentell: Sie können
sich nur das Ergebnis ansehen, daraus entsteht keine Korrektur. Manche Telefone schneiden tiefe Töne sogar bei einem
USB-Mikrofon ab.

## Schritte, sobald Sie das Mikrofon haben
1. Notieren Sie seine Seriennummer und laden Sie die Datei von der Website des Herstellers herunter.
2. Schließen Sie es an den Computer an und drücken Sie auf der Seite [Werkzeuge](ui:nav.tools) auf
   [Messung öffnen](ui:meas.cardOpen).
3. Starten Sie eine neue Messung. Im ersten Schritt wählen Sie das Mikrofon und laden die Datei.

## Häufige Fehler
- **Sie kaufen ein gewöhnliches Sprachmikrofon.** Es färbt den Klang absichtlich, und es gibt keine Kalibrierungsdatei dafür.
- **Sie laden die Datei eines anderen Exemplars.** Prüfen Sie, ob die Seriennummer übereinstimmt.
- **Sie stecken das Klinkenmikrofon in einen Kopfhörerausgang.** Unterstützt die Buchse kein Mikrofon, bekommt das Programm
  keinen Ton.
- **Sie wählen ein Bluetooth-Mikrofon.** Zum Messen lässt es sich nicht verwenden.
