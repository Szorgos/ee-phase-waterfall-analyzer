---
id: dalszoveg
title: "Liedtexte zur Musik"
lang: de
group: zene
order: 6
platforms: [linux, pi, windows, macos]
keywords: [Liedtext, Lyrics, Text, LRC, Karaoke, Vollbild]
phrases: [wie sehe ich den Liedtext, Songtext anzeigen, lrc Datei, Text neben der Musik, mitsingen, Liedtext wird nicht angezeigt]
related: [most-szol-jelut, zenelejatszas]
checked: f57a8158
source: 573708865922
---

**Kurz gesagt:** Liegt der Liedtext neben Ihrer Musik oder in der Audiodatei, zeigt das Programm ihn an, und mit Zeitmarken
scrollt er zur Musik mit.

## Wofür ist das gut?
Auf der Seite [Aktuelle Wiedergabe](ui:nav.cover) können Sie den Text des laufenden Titels neben dem Cover lesen. Die gerade
gesungene Zeile wird hervorgehoben.

## Wann sollten Sie es nutzen?
Wenn Sie Liedtexte für Ihre eigene Musik haben oder Ihre Dateien sie in ihren Tags tragen. Viele Download- und Tag-Programme
schreiben den Text direkt in die Datei.

## Schritte
1. Starten Sie einen Titel auf der Seite [Bibliothek](ui:view.library) und öffnen Sie [Aktuelle Wiedergabe](ui:nav.cover).
2. Hat der Titel einen Text, erscheint unter dem Titel die Schaltfläche [Liedtext](ui:lyrics.title). Drücken Sie darauf.
3. Klicken Sie auf eine Zeile, um die Musik ab dort zu hören.
4. Scrollen Sie, um vor- oder zurückzulesen. Die Schaltfläche [Zurück zur aktuellen Zeile](ui:lyrics.back) richtet den Text
   wieder an der Musik aus.
5. Die Schaltfläche [Vollbild](ui:analog.fullscreen.enter) füllt den gesamten Bildschirm mit dem Text. Mit Esc kommen Sie
   zurück.

## Einem Titel einen Liedtext hinzufügen
Legen Sie die Textdatei in denselben Ordner wie die Audiodatei und geben Sie ihr denselben Namen mit der Endung .lrc. Neben
„Morgenzug.flac“ gehört also „Morgenzug.lrc“. Beim nächsten Start des Titels erkennt das Programm die neue Datei.

LRC ist eine einfache Textdatei. Jede Zeile beginnt mit dem Zeitpunkt in eckigen Klammern (Minuten, Sekunden, Hundertstel, zum
Beispiel **00:12.50**), gefolgt vom Text.

Das Programm zeigt auch unzeitierte Texte aus einer .txt-Datei an, wenn deren Name zur Audiodatei passt. Dann wird keine
Zeile hervorgehoben.

## Häufige Probleme
- **Die Schaltfläche fehlt.** Das Programm hat keinen Liedtext für diesen Titel gefunden. Prüfen Sie, ob der Name der
  Textdatei exakt zur Audiodatei passt, einschließlich Groß- und Kleinschreibung sowie Umlauten.
- **Umlaute und Sonderzeichen sind fehlerhaft.** Speichern Sie die Textdatei mit UTF-8-Kodierung.
- **Der Text kommt zu früh oder zu spät.** Fügen Sie ganz oben in der Datei eine neue Zeile mit **offset:500** in eckigen
  Klammern hinzu. Der Text erscheint dann um so viele Millisekunden früher, bei einer negativen Zahl später.

## Grenzen
- Das Programm lädt keine Liedtexte aus dem Internet herunter.
- Bei Musik aus anderen Programmen oder bei Internetradio gibt es keine Liedtexte, weil der Computer nicht weiß, welche Datei
  gerade läuft.
- Titel in einer SACD-ISO haben keinen Liedtext. Bei WAV- und AIFF-Dateien funktioniert nur eine Textdatei daneben, kein Tag
  in der Datei.
- Bluetooth-Geräte können den Ton verzögern, sodass der Text etwas vorausläuft.
