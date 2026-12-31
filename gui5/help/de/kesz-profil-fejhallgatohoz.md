---
id: kesz-profil-fejhallgatohoz
title: "Ein fertiges Profil für Ihre Kopfhörer"
lang: de
group: kezdo
order: 2
platforms: [linux, pi, windows, macos]
keywords: [Kopfhörer, Ohrhörer, AutoEq, OPRA, EQ, importieren]
phrases: [meine Kopfhörer einstellen, besserer Klang mit Kopfhörern, fertige Einstellungen für Ohrhörer, mein Kopfhörermodell finden]
related: [profil-mentese, video-kesik, torz-vagy-recseg]
checked: be48442d
source: b223542f1c7c
---

**Kurz gesagt:** Suchen Sie Ihr Kopfhörermodell und laden Sie eine fertige Klangeinstellung dafür.

## Wofür ist das gut?
Jeder Kopfhörer klingt etwas anders: einer hat viel Bass, ein anderer scharfe Höhen. Andere haben die meisten bekannten
Modelle bereits gemessen und daraus eine Korrektur berechnet. Wir nennen diese Korrektur ein **Profil**. Es stellt den
Equalizer (den **EQ**) für Sie ein.

## Wann sollten Sie es nutzen?
Für Kopfhörer und Ohrhörer. Für Lautsprecher ist es nicht gedacht, denn dort zählt auch der Raum: dafür braucht es eine
Raummessung.

## Schritte
1. Öffnen Sie den Reiter [Werkzeuge](ui:nav.tools) und drücken Sie unter [AutoEq & Profil-Importer](ui:imp.title) auf
   [Suchen & importieren](ui:tools.btnAutoEq).
2. Bleiben Sie auf dem Reiter [AutoEq Kopfhörer-Suche (8.850+ Modelle)](ui:imp.tabOnline).
3. Tippen Sie das Modell ein, zum Beispiel nur die Nummer oder einen Teil des Namens.
4. Für ein Modell kann es mehrere Treffer geben, weil mehrere Personen es gemessen haben. Unter jeder Zeile steht, wer es
   war. Wenn Sie unsicher sind, beginnen Sie mit dem ersten.
5. Drücken Sie daneben auf [Laden](ui:imp.load). Das Profil wirkt sofort und landet in Ihrer Liste. Messung und Zielkurve
   werden mit heruntergeladen, falls vorhanden; Sie sehen sie in der Grafik auf der Seite Klang.
6. Schließen Sie das Fenster und öffnen Sie den Reiter [Klang](ui:view.sound). Wechseln Sie während laufender Musik zwischen
   [Verarbeitet](ui:ab.processed) und [Original](ui:ab.original).

Ist Ihr Modell nicht dabei, probieren Sie den Reiter [OPRA-EQ-Datenbank](ui:imp.tabOpra). Diese Datenbank muss einmalig
heruntergeladen werden, etwa 12,6 MB.
Auch zu einer hier geladenen Einstellung erscheint eine Messkurve, wenn ein Kopfhörer gleichen Namens gemessen wurde;
andernfalls sagt das Programm es.
In der Liste der Varianten steht auch, für welches Ziel sie erstellt wurden, wenn die Datenbank es nennt.

Geladene Profile erscheinen auch in einer Liste auf der Seite [Werkzeuge](ui:nav.tools). Filtern Sie sie mit
[Profil suchen…](ui:preset.searchPh) und wechseln Sie mit [Anwenden](ui:bj.apply) zu einem früheren zurück.

## Was werden Sie hören?
Einen ausgewogeneren Klang: zu starke Bereiche treten zurück, schwache kommen nach vorn. Anfangs wirkt das vielleicht
ungewohnt. Hören Sie eine halbe Stunde lang, bevor Sie entscheiden. Beim Vergleichen gleicht das Programm beide Lautstärken
an, damit das Lautere nicht einfach besser wirkt.

## Häufige Fehler
- **Die Musik wurde leiser.** Das ist Absicht. Das Profil senkt den Gesamtpegel, damit angehobene Töne nicht verzerren.
  Drehen Sie die Lautstärke höher.
- **Sie haben das falsche Profil geladen.** Ähnlich benannte Modelle können sich stark unterscheiden. Prüfen Sie die genaue
  Bezeichnung am Kopfhörer.
- **Zwei Korrekturen gleichzeitig.** Schalten Sie den Equalizer in der eigenen App des Kopfhörers oder in Ihrem Musikplayer
  aus.

## Grenzen
- Die Suche funktioniert allein im Programm; das Herunterladen eines Profils braucht Internet.
- Ein Profil wurde für ein einzelnes gemessenes Exemplar erstellt. Ihres kann leicht abweichen, ebenso abgenutzte Polster
  oder die Art, wie Sie ihn tragen.
