---
id: mono-melyvagas
title: "Mono-Bass"
lang: de
group: hangzas
order: 11
platforms: [linux, pi, windows, macos]
keywords: [Mono, Bass, Subwoofer, Schallplatte]
phrases: [Mono Subwoofer, gleicher Bass auf beiden Seiten]
related: [melyvagas, elso-szobameres, bass-enhancer, video-kesik]
checked: d8a8008b
source: 6b16feea1520
---

**Kurz gesagt:** Die Mono-Mischung macht den Bass auf beiden Seiten gleich.

## Wofür ist das gut?
Ihre Ohren können kaum orten, woher die tiefsten Töne kommen. Unterscheidet sich der Bass zwischen beiden Seiten, löschen
sich die beiden Lautsprecher teilweise aus. Die Mono-Mischung gibt beiden Seiten denselben Bass.

Das Entfernen unhörbar tiefer Töne ist eine eigene Zeile in der Liste: [Subsonic-Filter](ui:ctl.monoSubsonic).

## Wann sollten Sie es nutzen?
Nutzen Sie es, wenn der Bass an Ihrem Sitzplatz schwach oder unklar wirkt.

## Schritt für Schritt
1. Öffnen Sie die Seite [Klang](ui:view.sound) und schalten Sie das Modul [Mono](ui:mod.mono) ein.
2. Wählen Sie aus den Voreinstellungen [Musik hören](ui:mono.presetMusic) oder [Schallplatte](ui:mono.presetVinyl).
3. Wechseln Sie zwischen [Verarbeitet](ui:ab.processed) und [Original](ui:ab.original). Während Original läuft, wird auch
   der Subsonic-Filter übersprungen.

Für einen eigenen Wert legt [Mono-Grenzfrequenz](ui:ctl.monoFreq) fest, bis zu welcher Höhe der Ton zusammengeführt wird.
80–120 Hz sind üblich.

## Was werden Sie hören?
Der Bass kann straffer wirken. Liegt der Bass auf der Aufnahme bereits in der Mitte, gibt es keinen Unterschied.

## Häufige Fehler
- **Der Raum wurde schmaler.** Die Mono-Grenzfrequenz ist zu hoch. Stellen Sie sie unter 100 Hz ein.
- **Der Ton hinkt hinter dem Video her.** Sie haben [Linearphasig (FIR)](ui:mono.modeFir) gewählt. Nutzen Sie für Videos
  [IIR](ui:mono.modeIir), das keine Verzögerung hat.
