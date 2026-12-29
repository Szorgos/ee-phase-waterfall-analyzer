---
id: bal-jobb-bekotes
title: "Links-Rechts-Verkabelung: ein vertauschtes Kabel?"
lang: de
group: meres
order: 7
platforms: [linux, pi, windows, macos]
keywords: [Verkabelung, Polarität, Kabel, schwacher Bass, verpolt]
phrases: [Kabel vertauscht, Lautsprecher verpolt angeschlossen, rotes und schwarzes Kabel, phasenverdrehte Lautsprecher]
related: [elso-szobameres, ellenorzo-meres, basszus-osszhang]
checked: 15b7bf5
source: 79c05a75900e
---

**Kurz gesagt:** Anhand der Messung sagt Ihnen das Programm, ob ein Lautsprecher wahrscheinlich verpolt angeschlossen ist.

## Wofür ist das gut?
Sind bei einem Lautsprecher das rote und das schwarze Kabel vertauscht, arbeiten beide Lautsprecher gegeneinander. Der Bass
ist schwach, und Stimmen kommen nicht aus der Mitte.

## Wann sollten Sie es nutzen?
Sie müssen es nicht starten: Nach einer Zweikanal-Messung erscheint der Abschnitt
[Links-Rechts-Verkabelung](ui:lrpol.title) von selbst.

## Was bedeutet das Ergebnis?
- [Kein Hinweis auf Verpolung](ui:lrpol.none.title) – nichts zu tun.
- [Der Bass löscht sich teilweise aus](ui:lrpol.bass_only.title) – eher durch den Raum oder die Aufstellung verursacht.
  Schauen Sie trotzdem kurz nach dem Kabel.
- [Gemischtes Signal, aber der Bass addiert sich sauber](ui:lrpol.broadband_only.title) – auch eine Reflexion oder zwei
  unterschiedliche Lautsprecher können das verursachen.
- [Ein Lautsprecher ist wahrscheinlich verpolt](ui:lrpol.both.title) – beginnen Sie bei den Kabeln.

## Schritte
1. Schalten Sie den Verstärker aus.
2. Prüfen Sie an beiden Lautsprechern, ob die Leitung von der roten Klemme zur roten Klemme geht. Prüfen Sie auch am
   Verstärker.
3. Wenn Sie einen Fehler gefunden haben, korrigieren Sie die Verkabelung und messen Sie erneut.
4. Wenn Sie das Kabel jetzt nicht umstecken können, drücken Sie [Rechten Kanal invertieren](ui:lrpol.invertBtn). Das dreht
   eine Seite per Software um.
5. Mit [Prüfmessung…](ui:verify.openBtn) sehen Sie, ob es geholfen hat.

## Was werden Sie hören?
War das Kabel wirklich vertauscht, wird der Bass voller und Stimmen rücken in die Mitte.

## Häufige Fehler
- **Sie haben das Kabel korrigiert, aber die Software-Invertierung angelassen.** Dann ist es wieder verpolt. Drücken Sie
  [Invertierung aufheben](ui:lrpol.undoBtn).
- **Die Invertierung war nach der Raumkorrektur verschwunden.** Beim Anwenden der Korrektur wird sie zurückgesetzt. Schalten
  Sie sie erneut ein.

## Grenzen
- Es ist eine Wahrscheinlichkeit, kein Beweis. Der Raum kann ein ähnliches Bild erzeugen.
- Bei einer aus einer Datei geladenen Messung lässt sich der Kanal hier nicht invertieren.
