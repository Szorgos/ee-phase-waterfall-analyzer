---
id: basszus-osszhang
title: "Bassharmonie: beide Lautsprecher zusammen"
lang: de
group: meres
order: 5
platforms: [linux, pi, windows, macos]
keywords: [Bass, zwei Lautsprecher, Stereo, Raumkorrektur]
phrases: [zwei Lautsprecher löschen sich aus, schwacher Bass wenn beide spielen, linken und rechten Bass angleichen]
related: [elso-szobameres, ellenorzo-meres, bal-jobb-bekotes]
checked: 8362dfa
source: eaf0c92622bc
---

**Kurz gesagt:** Stellt den Bass beider Lautsprecher gemeinsam ein, weil sie im Raum auch gemeinsam spielen.

## Wofür ist das gut?
Der linke und der rechte Lautsprecher können einzeln gut sein, aber im Raum kann sich ihr Bass gegenseitig verstärken oder
auslöschen. Diese Funktion betrachtet das gemeinsame Ergebnis und berechnet dafür Filter.

## Wann sollten Sie es nutzen?
Bei zwei Lautsprechern, wenn der Bass nach der normalen Raumkorrektur noch ungleichmäßig ist. Bei Kopfhörern oder einem
einzelnen Lautsprecher hat es keine Funktion.

## Schritte
1. Machen Sie eine neue Messung mit der Einstellung [Beide Kanäle (Stereo)](ui:rw.chBoth). Sie brauchen mindestens 2 Punkte an
   und um Ihren Sitzplatz.
2. Öffnen Sie in der Messansicht den Abschnitt [Bassharmonie](ui:bj.title).
3. Lassen Sie den Bereich und die übrigen Werte beim ersten Mal auf den Standardwerten.
4. Drücken Sie [Berechnen](ui:bj.run). Das kann einige Sekunden dauern.
5. Schauen Sie in der Tabelle die Abweichung vorher und nachher an. Lesen Sie auch die Prüfung an den ausgelassenen Punkten.
6. Wenn es gut aussieht, drücken Sie [Anwenden](ui:bj.apply). Die Schaltfläche [Rückgängig](ui:bj.undo) holt den früheren EQ
   zurück.
7. Mit [Prüfmessung (gemeinsam)](ui:bj.sum.run) können Sie auch messen, wie beide Lautsprecher gleichzeitig klingen.

## Was werden Sie hören?
Gleichmäßigeren Bass: einzelne Töne stechen weniger hervor. Mitten und Höhen ändern sich nicht, es sei denn, der EQ-Modus
wechselt. Wurde der Vorschlag im FFT-Modus erstellt, wechselt der EQ dorthin und [Bassbänder:](ui:eq.lowBands) wird zu
[Vollständig linear](ui:eq.lowBandsLinear). Die Schaltfläche [Rückgängig](ui:bj.undo) stellt beides wieder her.

## Häufige Fehler
- **Sie haben weit auseinanderliegende Punkte gemessen.** Die Berechnung gilt für einen Sitzplatz. Bleiben Sie nahe am Stuhl.
- **Das Programm sagt, der Vorschlag hält nicht.** Messen Sie mehr Punkte oder machen Sie den Bereich schmaler.
- **Der Ton hinkt hinter einem Video her.** Ein linearphasiges Filter erzeugt Verzögerung. Wählen Sie den Modus
  [Minimalphasig](ui:bj.mode.min).

## Grenzen
- Enthält die Serie einen Telefon-Messpunkt, wird kein Vorschlag erstellt. Löschen Sie die Telefonpunkte oder messen Sie eine
  neue Serie.
- Es wirkt nur im Bass, bis 250 Hz.
- Beim Anwenden werden Ihre bisherigen Bass-EQ-Bänder ersetzt. Speichern Sie vorher Ihr Profil.
- Für mehrere Sitzplätze gleichzeitig liefert es kein gutes Ergebnis.
