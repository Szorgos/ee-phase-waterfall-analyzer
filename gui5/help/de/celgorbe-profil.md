---
id: celgorbe-profil
title: "Eine Zielkurve pro Profil und Wechsel zwischen Lautsprechern und Kopfhörern"
lang: de
group: hangzas
order: 4.5
platforms: [linux, pi, windows, macos]
keywords: [Zielkurve, Profil, Schnellwechsel, Lautsprecher, Kopfhörer, Zielbereich]
phrases: [schnell zwischen Lautsprechern und Kopfhörern wechseln, meine Zielkurve ist verschwunden, dieses Profil hat keine Zielkurve, eine Taste für ein anderes Profil]
related: [profil-mentese, varhato-gorbe, celgorbe-illesztes, auto-profil]
checked: 2b20168
source: 032c885d5b57
---

**Kurz gesagt:** Jedes Profil merkt sich seine eigene Zielkurve, und mit zwei Schaltflächen wechseln Sie zwischen Ihrem
Lautsprecher- und Ihrem Kopfhörerprofil.

## Was ist eine Zielkurve?
Die **Zielkurve** zeigt in der Grafik, welchem Klang Sie nahekommen möchten. Sie ist nur eine Zeichnung und verändert den
Klang nicht. Lautsprecher, Kopfhörer und In-Ears brauchen unterschiedliche Zielkurven, weil sie unterschiedlich gemessen
werden.

## Das Ziel wechselt mit dem Profil
1. Öffnen Sie die Seite [Klang](ui:view.sound), wählen Sie das Profil und das Modul [Equalizer](ui:mod.eq).
2. Klicken Sie in der Zeile über der Grafik auf den Namen neben [Ziel](ui:eqTarget.btn) und wählen Sie aus der Liste. Die
   übrigen Einstellungen (mehrere Ziele, Toleranz, Neigung) liegen im Menü [Ansicht](ui:eq.viewMenu) unter
   [Ziel](ui:eqTarget.btn).
3. Fertig: Das Ziel gehört zu diesem Profil. Bei einem anderen Profil sehen Sie dessen Zielkurve.

Die Liste beginnt mit Zielen, die zu Ihrem Profil passen. Setzen Sie den Haken bei [Alle Ziele](ui:eqTarget.showAll), um auch
die anderen zu sehen.

Der Bereich [Zielkurve](ui:st.target) in der Statuszeile zeigt immer, welche Zielkurve eingeblendet ist und wofür sie gilt.
Steht dort [dieses Profil hat keine Zielkurve](ui:st.targetNone), ist das kein Fehler: der Klang bleibt gleich.

## Die Schaltflächen Lautsprecher und Kopfhörer
1. Wählen Sie das Profil, das Sie für Ihre Lautsprecher nutzen.
2. Drücken Sie auf die drei Punkte neben dem Profilnamen ([Weitere Profilaktionen](ui:preset.moreTitle)) und legen Sie es
   als Profil [Lautsprecher](ui:quick.speaker) fest.
3. Machen Sie dasselbe mit dem anderen Profil als Profil [Kopfhörer](ui:quick.headphone).

Ab jetzt stehen zwei Schaltflächen neben der Profilliste, und ein Klick lädt das andere Profil. Sie sehen nur eine
Schaltfläche, der bereits ein Profil zugewiesen ist. Im selben Menü können Sie die Zuordnung wieder löschen.

## Was werden Sie hören?
Durch das Wählen einer Zielkurve nichts. Der Schnellwechsel ist anders: Er lädt das andere Profil, also ändert sich auch der
Klang.

## Häufige Fehler
- **Sie erwarten, dass auch der Ausgang wechselt.** Die Schaltfläche wechselt nur das Profil. Wählen Sie das Ausgabegerät
  getrennt. Wie Sie ein Profil an ein Gerät binden, steht im Artikel über das Speichern von Einstellungen und Binden an ein
  Gerät.
- **Ein importiertes Profil hat keine Zielkurve.** Profile aus einer eigenen Datei oder aus OPRA starten ohne Ziel. Wählen
  Sie eines aus.
- **Die Zielkurve ist nicht auf diesem Computer.** Eine selbst gezeichnete Zielkurve bleibt auf dem Computer, auf dem Sie sie
  erstellt haben. Eine Forschungs-Zielkurve erhalten Sie über die Schaltfläche [Herunterladen](ui:tdl.btn) unter der Grafik.

## Grenzen
- Die Belegung der beiden Schaltflächen gehört zum Fenster auf diesem Computer und wandert nicht mit den Profilen mit.
- Wenn Sie das Profil einer Schaltfläche löschen, lässt sich die Schaltfläche erst wieder drücken, wenn Sie ein anderes
  festlegen.
