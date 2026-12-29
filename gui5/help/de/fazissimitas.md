---
id: fazissimitas
title: "Phasenglättung (Fortgeschritten)"
lang: de
group: meres
order: 6
platforms: [linux, pi, windows, macos]
keywords: [Phase, Verzögerung, Bass, experimentell]
phrases: [Verzögerung tiefer Töne, Phase korrigieren, Bass kommt zu spät]
related: [gorbek-olvasasa, basszus-osszhang, ellenorzo-meres]
checked: 8362dfa
source: cf26f47e315b
---

**Kurz gesagt:** Kann die zeitliche Verzögerung von Basstönen zueinander ausgleichen. Das ist experimentell und für
Fortgeschrittene; die meisten Räume brauchen es nicht.

## Wofür ist das gut?
Ein Lautsprecher gibt nicht jeden Basston genau im selben Augenblick wieder. Die Ansicht **Gemeinsame Phase** zeigt die
Verzögerung, die an jedem Messpunkt gleich ist. Sie können diese von Hand glätten.

## Wann sollten Sie es nutzen?
Wenn Ihre Raumkorrektur fertig ist und Sie experimentieren möchten. Wenn der Bass einfach nur dröhnt, hilft das nicht:
nutzen Sie dafür den EQ.

## Schritte
1. Messen Sie mindestens 3, besser 4–5 Punkte im Abstand von 30–50 cm.
2. Wählen Sie die Ansicht [Gemeinsame Phase](ui:meas.view.excess_common).
3. Schauen Sie auf den Streifen unter der Grafik. Nur die als [Korrigierbar](ui:phase.common.state.correctable) markierten
   Bereiche lohnen die Arbeit.
4. Drücken Sie unter [Phasenglättung](ui:phase.smooth.title) auf [Abschnitt hinzufügen](ui:phase.smooth.add).
5. Setzen Sie die Mitte des Abschnitts auf ein gemessenes Tal. Die Vorschau zeigt die Wirkung sofort.
6. Schalten Sie [Gemeinsame Phasenglättung](ui:phase.smooth.enable) ein. Bis dahin ändert sich der Klang nicht.

## Was werden Sie hören?
Vielleicht nichts. Wenn es einen Unterschied gibt, können Bassschläge straffer wirken. Hören Sie mit und ohne; wenn Sie
nichts hören, lassen Sie es aus.

## Häufige Fehler
- **Die Punkte lagen zu nah beieinander.** Wurde das Mikrofon kaum bewegt, wirkt ein lokaler Fehler wie ein gemeinsamer.
- **Sie setzen einen Abschnitt dort, wo kein Tal ist.** Dort fügt das Filter nur Verzögerung hinzu. Das Programm warnt Sie
  davor.
- **Es hat keine Wirkung.** Die Phasenglättung arbeitet nicht im Zonenmodus mit mehreren Ausgängen.

## Grenzen
- Enthält die Messreihe einen Telefon-Messpunkt, lässt sie sich nicht einschalten oder ändern. Eine bereits aktive Glättung
  kann ausgeschaltet werden.
- Sie kann Verzögerung nur **hinzufügen**, nicht entfernen. Sie holt den Bass nicht nach vorn.
- Abschnitte lassen sich zwischen 30 und 300 Hz platzieren.
- Das Programm füllt die Werte nicht für Sie aus und sagt nicht, welcher am besten passt.
