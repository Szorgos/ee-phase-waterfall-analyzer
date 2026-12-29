---
id: celgorbe-illesztes
title: "Zielkurve und eigene Anpassung"
lang: de
group: eszkozok
order: 3
platforms: [linux, pi, windows, macos]
keywords: [Zielkurve, Anpassung, Neigung, eigener Geschmack, Kopfhörer]
phrases: [nach meinem Geschmack anpassen, wärmerer Kopfhörerklang, eigene Zielkurve erstellen, aus eigener Messung anpassen]
related: [kesz-profil-fejhallgatohoz, fejhallgatok-osszevetese, parametrikus-eq]
checked: 15b7bf5
source: a055cb469621
---

**Kurz gesagt:** Sie sagen, welchen Klang Sie sich wünschen, und das Programm berechnet den passenden EQ für Ihre Kopfhörer.

## Wofür ist das gut?
Fertige Profile sind für einen durchschnittlichen Geschmack gedacht. Die **Zielkurve** beschreibt, wohin Sie den Klang
bringen möchten. Wenn Sie mehr Bass mögen, ändern Sie das Ziel, nicht die EQ-Bänder einzeln.

## Wann sollten Sie es nutzen?
Wenn das fertige Profil nahe an dem ist, was Sie mögen, aber noch nicht ganz passt. Für Einsteiger reicht das fertige Profil.

## Schritte
1. Drücken Sie auf der Seite [Werkzeuge](ui:nav.tools) auf [Suchen & importieren](ui:tools.btnAutoEq) und suchen Sie Ihre
   Kopfhörer.
2. Drücken Sie neben dem Treffer auf [An eigenes Ziel anpassen](ui:hpc.fitBtn).
3. Wählen Sie ein Ziel aus der Liste [Zielkurve](ui:hpc.target). Das empfohlene kann ein guter Anfang sein.
4. Passen Sie es an. [Neigung](ui:hpc.tilt) macht den gesamten Klang wärmer oder heller. Die beiden Regler heben nur den Bass
   oder nur die Höhen an.
5. Schauen Sie die Vorschau an und drücken Sie [Anwenden und speichern](ui:hpc.apply). Es entsteht ein neues Profil.

Mit [Zielkurven-Editor](ui:tgt.openEditor) können Sie eine eigene Zielkurve zeichnen. Ziehen Sie die Punkte mit der Maus und
behalten Sie die fertige Kurve mit [In der Bibliothek speichern](ui:tgt.save).

## Was werden Sie hören?
Den Klang, den Sie mit der Zielkurve gewählt haben. Schon eine Änderung von 1–2 dB kann auffallen, wenn sie einen breiten
Bereich betrifft.

## Häufige Fehler
- **Sie nutzen ein Raumziel für Kopfhörer.** Das sind zwei getrennte Dinge. Deshalb bietet das Programm das eine nicht statt
  des anderen an.
- **Sie wählen ein Over-Ear-Ziel für In-Ears.** Stellen Sie [Art der Zielkurve](ui:tgt.kindLabel) passend zu Ihrem Gerät ein.
- **Die beiden Seiten klingen seltsam.** Wenn sich linke und rechte Messung stark unterscheiden, probieren Sie den Modus
  [Gemeinsame Korrektur](ui:rw.modeCommon) statt [Pro Kanal](ui:hpc.modeSplit).

## Grenzen
- Wo der Kopfhörer sehr wenig Pegel liefert, hebt das Programm nicht grenzenlos an. Es sagt Bescheid, wenn es das Ziel nicht
  erreicht hat.
- Sie können bis zu 200 eigene Zielkurven speichern.
- Für manche Modelle gibt es nur einen fertigen EQ und keine Messung. Dort ist keine Anpassung möglich.
