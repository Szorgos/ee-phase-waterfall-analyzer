---
id: mikrofon-kalibracio
title: "Mikrofonkalibrierung"
lang: de
group: meres
order: 2
platforms: [linux, pi, windows, macos]
keywords: [Mikrofon, Kalibrierung, 90 Grad, cal, Seriennummer]
phrases: [Datei die beim Mikrofon dabei war, wo lade ich die Mikrofondatei, fehlende Kalibrierung]
related: [melyik-mikrofon, elso-szobameres, telefon-mikrofon, gorbek-olvasasa]
checked: 8362dfa
source: 074a2ba39be2
---

**Kurz gesagt:** Die Kalibrierungsdatei beschreibt die Fehler Ihres Mikrofons, und das Programm zieht sie von der Messung ab.

## Wofür ist das gut?
Kein Mikrofon ist völlig genau. Hört Ihres die Höhen 3 dB zu leise, hält das Programm ohne Kalibrierung Ihren Lautsprecher in
den Höhen für schwach. Die Datei gleicht das aus.

## Wann sollten Sie es nutzen?
Immer, wenn es eine solche Datei für Ihr Mikrofon gibt. Hersteller von Messmikrofonen bieten sie nach Seriennummer an, meist
auf ihrer Website. Wenn Sie noch kein Mikrofon haben, siehe: Welches Messmikrofon sollten Sie wählen?

## Schritte
1. Holen Sie die Datei beim Hersteller. Gibt es mehrere, wählen Sie die **90°**-Datei: das Mikrofon zeigt beim Messen nach
   oben.
2. Drücken Sie auf der Seite [Werkzeuge](ui:nav.tools) auf [Messung öffnen](ui:meas.cardOpen) und starten Sie eine neue
   Messung.
3. Wählen Sie im ersten Schritt das Mikrofon.
4. Drücken Sie unter [Kalibrierung für dieses Mikrofon](ui:mcal.title) auf [Datei hochladen…](ui:mcal.upload). Akzeptierte
   Endungen sind .cal, .txt, .frd und .csv.
5. Zeigt das Programm eine Seriennummer an, vergleichen Sie sie mit der auf dem Mikrofon.

Sie müssen die Datei nur einmal laden. Beim nächsten Mal nutzt das Programm sie für dieses Mikrofon von selbst, auch wenn
Sie es vom Telefon aus steuern.

Für das eigene Mikrofon des Telefons können Sie auch in der Telefon-App eine Kalibrierung zuordnen. Das Messen mit dem
Telefon ist jedoch experimentell, und es entsteht keine Korrektur daraus; siehe: Ihr Telefon als Mikrofon.

## Was werden Sie hören?
Direkt nichts. Die Korrektur wird genauer, vor allem in den Höhen und im tiefsten Bass.

## Häufige Fehler
- **Eine 0°-Datei für ein nach oben gerichtetes Mikrofon.** Das liefert in den Höhen ein falsches Ergebnis.
- **Die Datei eines anderen Exemplars.** Selbst zwei Mikrofone desselben Typs unterscheiden sich, weshalb die Seriennummer
  zählt.
- **Sie haben das Mikrofon gewechselt.** Jedes Mikrofon braucht seine eigene Datei. Sie können auch eine frühere aus der
  Liste [Kalibrierung aus dem Speicher](ui:mcal.pick) wählen.
- **Kalibrierung mitten in einer Messung ändern.** Der Durchschnitt alter und neuer Punkte ist dann nicht zuverlässig.
  Starten Sie eine neue Reihe.

## Grenzen
- Eine Datei darf bis zu 256 KB groß sein, und der Speicher fasst 64 Dateien.
- Sie können auch ohne Datei messen. Drücken Sie dann im Ergebnis [Klangbewahrende Zielkurve (empfohlen)](ui:rw.preserveRecBtn),
  weil sie die Klangfarbe nicht vorgibt.
