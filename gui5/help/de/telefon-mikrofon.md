---
id: telefon-mikrofon
title: "Ihr Telefon als Mikrofon"
lang: de
group: meres
order: 9
platforms: [linux, pi, windows, macos]
keywords: [Telefon, Mikrofon, Messung, Pfadtest, Kalibrierung, Android]
phrases: [mit dem Handy messen, Smartphone als Mikrofon nutzen, ich habe kein Messmikrofon]
related: [elso-szobameres, mikrofon-kalibracio, vezerles-telefonrol]
checked: 8362dfa
source: f0a677a03111
---

**Kurz gesagt:** Das Messen mit dem Telefon ist **experimentell**. Sie können sich nur das Ergebnis ansehen: es entsteht
keine Korrektur daraus. Die zugehörige Telefon-App ist noch nicht erschienen.

## Wofür ist das gut?
Kein langes Kabel: Sie legen das Telefon an den Hörplatz, und die Aufnahme gelangt per WLAN an den Computer.

Das Telefon kann Tiefen und Höhen abschneiden, und der Test kann das nicht aufdecken. Deshalb schlägt das Programm aus einer
Telefonmessung keine Filter vor, und deshalb steht [Experimentell](ui:rmic.experimental) neben
[Smartphone-Messmikrofon](ui:rmic.title) auf dem Computer.

## Wann sollten Sie es nutzen?
Wenn Sie nur eine grobe Vorstellung davon möchten, wie die Kurve aussieht. Für eine Korrektur messen Sie mit einem am
Computer angeschlossenen Mikrofon.

## Was brauchen Sie?
- Ein Telefon mit Android 10 oder neuer, mit Ihrem Computer gekoppelt.
- Administratorrechte für das Telefon (am Computer unter [Handy-Fernbedienung](ui:remote.title) einstellbar).
- Eine WLAN-Verbindung und die Mikrofon-Berechtigung auf dem Telefon.
- Eine Kalibrierungsdatei, falls Sie eine haben.

## Schritte
1. Öffnen Sie in der Telefon-App [Messmikrofon und Kalibrierung](ui:ph.mic.open).
2. Wählen Sie das Mikrofon; haben Sie eine Kalibrierungsdatei, fügen Sie sie über [Kalibrierung…](ui:ph.mic.chooseCal) hinzu.
3. Drücken Sie [Für 10 Minuten scharfschalten](ui:ph.mic.arm).
4. Drücken Sie am Computer in Schritt 1 der Raummessung unter [Smartphone-Messmikrofon](ui:rmic.title) auf
   [Jetzt prüfen](ui:rmic.testNow) (etwa 25 Sekunden, am Ausgang läuft Rauschen). Bewegen Sie das Telefon nicht.
5. Ist der Pfad geprüft, legen Sie das Telefon an den Hörplatz und starten Sie die Messung am Computer oder am Telefon mit
   [Messung starten](ui:ph.mic.measureStart).

Sie können das Ergebnis in der Messansicht des Computers betrachten. Es gibt keine korrigierte Kurve und keine vorgeschlagenen
Filter, und [Korrektur anwenden](ui:room.applyBtn) lässt sich nicht drücken.

## Was werden Sie hören?
Während der Messung spielt der Computer ein Testsignal über die Lautsprecher ab.

## Häufige Fehler
- **Den Pfadtest überspringen.** Mit dem Telefon können Sie nur über einen geprüften Pfad messen.
- **Ein Bluetooth-Mikrofon.** Es lässt sich nicht verwenden, weil es den Ton komprimiert.
- **Der Test sperrt das Telefon.** Das bedeutet, dass das Telefon die Aufnahme verändert oder Rauschen, Pegel oder Taktfehler
  im Weg waren. Versuchen Sie es erneut.

## Grenzen
- Aus einer Telefonmessung entstehen weder Korrektur noch Verfeinerung, Bassvorschlag oder Subsonic-Filter-Vorschlag, und
  die Phasenglättung lässt sich ebenfalls nicht einschalten.
- Enthält die Reihe auch Punkte von einem am Computer angeschlossenen Mikrofon, löschen Sie die Telefonpunkte: die Korrektur
  ist dann wieder verfügbar.
- Die Markierung „Empfohlen“ hilft nur bei der Wahl zwischen den Mikrofonen des Telefons.
- Ein eingebautes Mikrofon hat meist keine Kalibrierungsdatei, das Ergebnis ist also ungenauer.
- Die Aufnahme wird unverschlüsselt über das lokale Netzwerk an den Computer gesendet.
- Der Test findet nicht jede Art von Klangbearbeitung.
- Die Aufnahme wird nicht in einer Datei gespeichert.
