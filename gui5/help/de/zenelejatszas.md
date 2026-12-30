---
id: zenelejatszas
title: "Musik aus eigenen Ordnern abspielen"
lang: de
group: kezdo
order: 4
platforms: [linux, pi, windows, macos]
keywords: [Bibliothek, Ordner, Album, NAS, FLAC, MP3, Warteschlange]
phrases: [wo füge ich meine Musik hinzu, eigene Musik abspielen, Ordner hinzufügen, MP3 abspielen, Musik auf externer Festplatte]
related: [internetradio, nem-szol-semmi, mashogy-szol]
checked: 15b7bf5
source: c6caec9890a0
---

**Kurz gesagt:** Sagen Sie dem Programm, wo Ihre Musik liegt, und es spielt sie nach Alben geordnet ab.

## Wofür ist das gut?
Aqulify hat einen eigenen Player. Sie brauchen kein anderes Programm, und Ihre Klangeinstellungen wirken auch hier.

## Wann sollten Sie es nutzen?
Wenn Ihre Musik als Dateien auf dem Computer, einer externen Festplatte oder im Netzwerkspeicher liegt. Hören Sie im
Browser oder in einer Musik-App, brauchen Sie das nicht: das Programm verarbeitet deren Ton ohne weiteren Schritt.

## Schritte
1. Öffnen Sie den Reiter [Bibliothek](ui:view.library) und drücken Sie [Musik- & Filmordner](ui:lib.roots).
2. Drücken Sie [Ordner auf diesem Computer…](ui:library.btnBrowseFolder) und wählen Sie den Ordner. Sehen Sie diese Schaltfläche
   nicht, nutzen Sie [Ordner auf dem Wiedergabegerät…](ui:library.browseBtn).
3. Drücken Sie [Speichern](ui:library.btnSave). Das Programm geht den Ordner durch; bei einer großen Sammlung dauert das
   etwas.
4. Klicken Sie auf dem Reiter [Alben](ui:lib.albums) ein Album an und dann [Wiedergabe](ui:lib.play) daneben. Wenn Sie
   lieber nach Ordnern suchen, wählen Sie den Reiter [Ordner](ui:lib.folders).
5. Nutzen Sie die Leiste unten im Fenster zum Pausieren, Überspringen und Regeln der Lautstärke.

Wenn Sie nach einem Album etwas anderes hören möchten, klicken Sie das nächste an und drücken
[Ans Ende der Warteschlange](ui:lib.playLast). Die **Warteschlange** ist die Liste der nächsten Titel.

## Was werden Sie hören?
Ihre eigene Musik mit den von Ihnen eingeschalteten Klangeinstellungen.

## Häufige Fehler
- **Die Bibliothek ist leer.** Haben Sie keinen Ordner hinzugefügt, sucht das Programm im Musik-Ordner des Systems. Liegt
  Ihre Musik woanders, fügen Sie diesen Ordner hinzu.
- **Sie haben ein neues Album kopiert und es erscheint nicht.** Drücken Sie im Fenster [Musik- & Filmordner](ui:lib.roots) auf
  [Neu einlesen](ui:library.btnRescan).
- **Unter macOS lässt sich der Ordner nicht lesen.** Erlauben Sie es hier: Systemeinstellungen → Datenschutz & Sicherheit →
  Dateien und Ordner.
- **Der Netzwerkspeicher (NAS) erscheint nicht.** Verbinden Sie ihn zuerst im System: als Netzlaufwerk unter Windows oder
  eingebunden im Dateisystem unter Linux und Raspberry Pi.
- **Die externe Festplatte schläft ein oder das Netzwerk ist langsam, und die Musik stockt.** Schalten Sie
  auf dem Reiter [Einstellungen](ui:nav.settings) → [Player](ui:dev.tabPlayer) die Option
  [Titel in den Arbeitsspeicher laden](ui:ao.preload) (unter [Weitere Einstellungen](ui:set.more)) ein. Der aktuelle Titel
  wird während der Wiedergabe in den Arbeitsspeicher geladen, danach der nächste in der Warteschlange. Zusammen belegen sie
  höchstens ein Achtel des Arbeitsspeichers und nie mehr als 2 GB. Was nicht hineinpasst, spielt vom ursprünglichen Ort.

## Grenzen
- Unterstützte Formate: FLAC, WAV, AIFF, ALAC, MP3, AAC, Ogg Vorbis, Opus, WavPack und DSD.
- Kopiergeschützte Dateien aus einem Store werden nicht abgespielt.
