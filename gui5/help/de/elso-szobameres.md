---
id: elso-szobameres
title: "Ihre erste Raummessung"
lang: de
group: kezdo
order: 3
platforms: [linux, pi, windows, macos]
keywords: [Raum, Mikrofon, Kalibrierung, Bass, Lautsprecher, Korrektur]
phrases: [mein Raum dröhnt, dröhnender Bass im Raum, Lautsprecher an den Raum anpassen, wie messe ich]
related: [melyik-mikrofon, korrekcio-beallitasai, telefon-mikrofon, brumm-zaj, profil-mentese]
checked: 8362dfa
source: fe18b12e6415
---

**Kurz gesagt:** Das Programm spielt einen Testton ab, nimmt ihn mit einem Mikrofon auf und zeigt, was Ihr Raum mit dem Klang
macht.

## Wofür ist das gut?
Ein Raum macht manche tiefen Töne lauter und andere schwächer. Deshalb kann der Bass an einer Stelle dröhnen und an einer
anderen verschwinden. Die Messung zeigt das als Kurve, und das Programm schlägt eine Korrektur vor.

## Wann sollten Sie es nutzen?
Bei Lautsprechern, wenn Sie meist am selben Platz sitzen. Messen Sie nach dem Umstellen des Raums oder der Lautsprecher neu.
Für Kopfhörer ist es nicht gedacht.

## Was brauchen Sie?
- Ein Messmikrofon, idealerweise mit eigener **Kalibrierungsdatei**. Diese Datei beschreibt die eigenen Fehler des Mikrofons.
- Ein Mikrofonstativ, Ruhe und etwa eine Viertelstunde.

Ein Bluetooth-Mikrofon kann nicht genutzt werden. Das eingebaute Mikrofon eines Laptops liefert nur ein grobes Bild.

## Schritte
1. Schalten Sie die Klangverbesserungen des Systems für das Mikrofon aus (Rauschunterdrückung, automatische Verstärkung).
2. Stellen Sie das Mikrofon an Ihren Hörplatz, auf Ohrhöhe, nach oben zeigend. Dafür brauchen Sie die 90°-Kalibrierungsdatei.
3. Drücken Sie auf dem Reiter [Werkzeuge](ui:nav.tools) auf [Messung öffnen](ui:meas.cardOpen) und dann auf
   [Erste Messung starten…](ui:meas.emptyStart).
4. **Erster Schritt:** Wählen Sie das Mikrofon und laden Sie die Kalibrierungsdatei. Drücken Sie dann [Weiter](ui:rw.navNext).
5. **Zweiter Schritt:** Drücken Sie [Testton starten](ui:rw.levelStart). Beginnen Sie leise und erhöhen Sie die Lautstärke,
   bis das Programm [guter Pegel](ui:rw.levelOk) anzeigt.
6. **Dritter Schritt:** Drücken Sie [Messung starten](ui:rw.startSweep) und bleiben Sie ruhig. Sie hören zuerst ein leises
   Rauschen und einen sanften Pfeifton, dann den Ton von tief nach hoch und schließlich noch einen sanften Pfeifton.
7. Messen Sie an 2–4 weiteren Punkten und versetzen Sie das Mikrofon dabei leicht rund um den Hörplatz.
8. Schauen Sie den Vorschlag im Ergebnis an und drücken Sie dann [Korrektur anwenden](ui:room.applyBtn). Wenn Sie ohne
   Kalibrierungsdatei gemessen haben, drücken Sie zuerst [Klangbewahrende Zielkurve (empfohlen)](ui:rw.preserveRecBtn): sie
   korrigiert die starken Spitzen und den Unterschied zwischen beiden Lautsprechern, ohne die Klangfarbe vorzugeben.
9. Spielen Sie bekannte Musik und wechseln Sie auf der Seite [Ergebnis](ui:meas.page.result) mit den Schaltflächen
   [Original](ui:res.listen.original) und [Korrigiert](ui:res.listen.corrected). Wenn es Ihnen nicht gefällt:
   [Rückgängig](ui:room.undoBtn).

Ist der Testton zu laut, stoppt die Schaltfläche [Sofort stoppen](ui:rw.emergencyStop) ihn.

**Wenn Sie schon früher gemessen haben:** Die Messung bleibt erhalten, auch nach dem Schließen des Programms. Bei
[Neue Messung…](ui:meas.new) fragt das Programm [Wohin soll die neue Messung?](ui:meas.appendLegend) Sie können sie zu den
vorhandenen hinzufügen oder eine [Neue Messreihe](ui:meas.appendNo) starten. Die Auswahl zeigt auch an, wie viele Punkte
gelöscht werden. Die alten Punkte werden erst gelöscht, wenn die neue Messung erfolgreich abgeschlossen ist. Vor Messungen,
die älter als 30 Tage sind, warnt das Programm.

Das Messen mit dem Telefon ist **experimentell**: Sie können sich nur das Ergebnis ansehen, es entsteht keine Korrektur, und
die zugehörige Telefon-App ist noch nicht erschienen. Siehe den Artikel über das Telefon als Mikrofon.

## Was werden Sie hören?
Meist dröhnt der Bass weniger und klingt gleichmäßiger. Der Unterschied hängt vom Raum ab. Anfangs wirkt es vielleicht nach
zu wenig Bass, weil Sie an die Überhöhung gewöhnt sind.

## Häufige Fehler
- **Nur einen Punkt messen.** Das Ergebnis gilt dann nur für genau diese Stelle. 3–5 Punkte sind besser.
- **Die falsche Kalibrierungsdatei.** Zeigt das Mikrofon nach oben, liefert die 0°-Datei ein falsches Ergebnis.
- **Ihre eigenen EQ-Einstellungen sind weg.** Die Korrektur ersetzt den aktuellen Equalizer. Speichern Sie ihn vorher in
  einem Profil.

## Grenzen
- Das Programm senkt vor allem Spitzen unter 500 Hz ab, also im Bass. Es hebt höchstens um 3 dB an und greift über 500 Hz
  nur sanft ein. (dB misst einen Lautstärkeunterschied; 3 dB sind gut hörbar.)
- Verschwindet ein tiefer Ton im Raum fast ganz, bringt Anheben ihn nicht zurück. Dort hilft das Verschieben von Lautsprecher
  oder Hörplatz.
- An den beiden Pfeiftönen erkennt das Programm, ob die Wiedergabe stockte, und gleicht kleine Taktunterschiede zwischen
  Mikrofon und Soundkarte aus. Ein Stocken von wenigen Millisekunden bemerkt es nicht. Ist ein Pfeifton nicht zu hören (zum
  Beispiel wenn nur ein Subwoofer spielt), läuft die Messung ohne diese Prüfung weiter.
- Nachhall entfernt es nicht; dafür braucht es Teppiche, Vorhänge, Möbel oder Absorber.
- Die Raummessung ist experimentell: Prüfen Sie den Vorschlag auch mit Ihren eigenen Ohren.
