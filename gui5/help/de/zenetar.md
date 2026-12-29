---
id: zenetar
title: "Die Bibliothek: Alben, Ordner, Warteschlange"
lang: de
group: zene
order: 1
platforms: [linux, pi, windows, macos]
keywords: [Bibliothek, Album, Ordner, Warteschlange, NAS, neu einlesen]
phrases: [neues Album wird nicht angezeigt, Titel fehlen, meine Alben durchsuchen, Alben in falscher Reihenfolge, Album ist geteilt]
related: [zenelejatszas, listak-okos-listak, most-szol-jelut]
checked: 15b7bf5
source: 5abb3a05dda1
---

**Kurz gesagt:** Hier finden Sie Ihre eigene Musik nach Album und Ordner und stellen zusammen, was als Nächstes spielt.

## Wofür ist das gut?
Das Programm geht die angegebenen Ordner durch und ordnet die Dateien nach den darin gespeicherten Angaben (Künstler, Album,
Titel). Ihre Dateien werden weder verschoben noch verändert.

## Wann sollten Sie es nutzen?
Wenn Sie Musik als Dateien auf dem Computer, einer externen Festplatte oder im Netzwerkspeicher haben.

## Die Reiter
- [Alben](ui:lib.albums) – mit Covern. So lässt sich am einfachsten stöbern.
- [Ordner](ui:lib.folders) – so, wie sie auf dem Laufwerk liegen. Gut, wenn Dateien wenige Angaben enthalten. Klicken Sie
  auf einen Ordner, öffnet er sich; rechts sehen Sie Name und Pfad. [Zurück](ui:lib.back) geht eine Ebene nach oben.
- [Playlists](ui:lib.lists) – Ihre eigenen Wiedergabelisten. Intelligente Playlists stehen oben, Ihre eigenen darunter. Die
  angeklickte öffnet sich rechts.
- [Warteschlange](ui:lib.queue) – die nächsten Titel. Ein Balken über der Liste zeigt die gesamte Schlange.
- [Radio](ui:lib.radio) – Internetsender, jeweils als eigene Kachel.

## Schritte
1. Öffnen Sie die Seite [Bibliothek](ui:view.library).
2. Klicken Sie ein Album an. Seine Titel erscheinen daneben. [Wiedergabe](ui:lib.play) startet es und ersetzt die aktuelle
   Warteschlange.
3. Möchten Sie die Musik nicht unterbrechen, drücken Sie [Ans Ende der Warteschlange](ui:lib.playLast). Darunter gibt es auch
   [Als nächstes](ui:lib.playNext): das spielt nach dem laufenden Titel.
4. Auf dem Reiter [Warteschlange](ui:lib.queue) können Sie die Reihenfolge ändern oder die Schlange leeren. Die
   Sortiertasten erscheinen, wenn Sie mit der Maus auf einen Titel zeigen oder per Tastatur dorthin wechseln.
5. Gefällt Ihnen die Auswahl, drücken Sie [Als Playlist speichern](ui:lib.saveAsList).

Einen neuen Ordner fügen Sie im Fenster [Musikordner](ui:lib.roots) hinzu.

## Was werden Sie hören?
Ihre Musik in der richtigen Reihenfolge. Innerhalb eines Albums folgen Titel mit gleicher Abtastrate ohne Pause aufeinander.

## Häufige Fehler
- **Ein neues Album taucht nicht auf.** Drücken Sie im Fenster [Musikordner](ui:lib.roots) auf
  [Neu einlesen](ui:library.btnRescan).
- **Ein Album erscheint in mehreren Teilen.** Album- oder Künstlername unterscheiden sich zwischen den Dateien. Ein
  Tag-Editor kann das beheben.
- **Einige Titel fehlen.** Das Programm überspringt beschädigte oder unlesbare Dateien und zeigt, wie viele es waren.

## Grenzen
- Ein Netzwerkspeicher (NAS) muss zuerst im Betriebssystem verbunden werden.
- Geben Sie keinen Ordner an, sucht das Programm im Musik-Ordner des Systems.
- Die Bibliothek gehört zu dem Computer, auf dem Aqulify läuft. Vom Telefon aus sehen Sie dieselbe.
