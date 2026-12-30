---
id: listak-okos-listak
title: "Playlists und intelligente Playlists"
lang: de
group: zene
order: 2
platforms: [linux, pi, windows, macos]
keywords: [Playlist, intelligente Playlist, Regel, Favoriten, zufällig]
phrases: [meine Favoriten sammeln, Playlist erstellen, automatische Playlist, Titel die ich lange nicht gehört habe]
related: [zenetar, zenelejatszas]
checked: 15b7bf5
source: 49feb7375ac9
---

**Kurz gesagt:** Eine normale Playlist füllen Sie selbst; eine intelligente Playlist füllt das Programm nach Ihren Regeln.

## Wofür ist das gut?
Eine normale Playlist ist wie ein Mixtape. Eine **intelligente Playlist** ist stattdessen eine Regel: zum Beispiel „Jazz, den
ich ein halbes Jahr nicht gehört habe“. Kommt neue Musik in die Bibliothek, die zur Regel passt, erscheint sie von selbst.

## Wann sollten Sie es nutzen?
Normale Playlists für Anlässe, wie ein Abendessen. Intelligente Playlists für eine große Sammlung, wenn das Programm
auswählen soll.

## Eine normale Playlist
1. Öffnen Sie die Seite [Bibliothek](ui:view.library) und dann den Reiter [Playlists](ui:lib.lists).
2. Drücken Sie unten auf [Neue Playlist](ui:lib.newList) und geben Sie einen Namen ein.
3. Klicken Sie mit der rechten Maustaste auf einen Ordner, ein Album, einen Titel oder einen Film, wählen Sie
   [Zu Playlist hinzufügen](ui:lib.addTo) und dort die Playlist.
4. Klicken Sie auf die Playlist: sie öffnet sich rechts. Mit [Hinzufügen…](ui:lib.addItems) können Sie auch hier aus Ihren Ordnern
   auswählen.

## Eine Playlist bearbeiten
- **Reihenfolge:** Fassen Sie die Punkte am Zeilenanfang an und ziehen Sie die Zeile an ihren Platz. Mit der Tastatur: Alt und
  Pfeil nach oben oder unten.
- **Entfernen:** mit der Entf-Taste oder mit [Aus Playlist entfernen](ui:lib.removeFromList) im Menü der Zeile. Die Datei bleibt erhalten.
- **Rückgängig:** nach dem Entfernen mit [Rückgängig](ui:ui5.undo) in der Meldung oder jederzeit mit Strg+Z.
- **Mehrere auf einmal:** Strg oder Umschalt + Klick, danach gemeinsam ziehen oder entfernen.

## Eine intelligente Playlist
1. Drücken Sie unten auf [Neue intelligente Playlist](ui:lib.newSmart) und geben Sie einen Namen ein.
2. Fügen Sie mit [+ Bedingung](ui:lib.addCondition) eine Regel hinzu. Sie können zum Beispiel Künstler, Genre, Jahr oder
   Wiedergabezahl wählen.
3. Entscheiden Sie, wie die Bedingungen gelten: [alle müssen zutreffen](ui:lib.matchAll) oder
   [mindestens eine muss zutreffen](ui:lib.matchAny).
4. Legen Sie Sortierung und Höchstzahl der Titel fest. 0 bedeutet alle.
5. Drücken Sie [Speichern](ui:lib.save).

## Ein paar Ideen
- **Meine neue Musik:** [Hinzugefügt](ui:lib.f_added) – [in den letzten … Tagen](ui:lib.o_inLast), 30 Tage.
- **Vergessene Titel:** [Zuletzt gespielt](ui:lib.f_lastPlayed) – [nicht in den letzten … Tagen](ui:lib.o_notInLast), 180
  Tage.
- **Überraschung:** ein Genre, sortiert nach [Zufällig](ui:lib.s_random).

## Häufige Fehler
- **Sie können einer intelligenten Playlist keinen Titel hinzufügen.** Nur die Regeln füllen sie. Über
  [Regeln](ui:lib.editRules) können Sie sie ändern.
- **Es heißt, die Datei wurde nicht gefunden.** Die Datei wurde verschoben, oder ihr Laufwerk ist nicht verbunden. Beim
  Abspielen wird sie übersprungen, bleibt aber in der Playlist. Brauchen Sie sie nicht mehr, nimmt [Fehlende entfernen](ui:lib.missingRemove)
  sie heraus.
- **Die intelligente Playlist ist leer.** Die Bedingungen sind zu streng, oder den Dateien fehlt diese Angabe, etwa das Genre.
- **Es sind wenige Titel darin.** Eine neue Playlist hat ein Limit von 50. Geben Sie eine größere Zahl oder 0 ein.

## Grenzen
- Die Regeln schauen auf die in den Dateien gespeicherten Angaben. Stimmen diese nicht, stimmt auch die Playlist nicht.
- Playlists entstehen aus Titeln und Filmen in der Bibliothek, nicht aus Radio.
- Rückgängig machen geht, bis das Programm neu gestartet wird.
