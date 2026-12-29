---
id: fejhallgatok-osszevetese
title: "Kopfhörer vergleichen"
lang: de
group: eszkozok
order: 2
platforms: [linux, pi, windows, macos]
keywords: [Vergleich, Kopfhörer, In-Ear, Messung, Kauf]
phrases: [welchen Kopfhörer soll ich kaufen, zwei Kopfhörer vergleichen, Unterschied zwischen zwei Ohrhörern]
related: [kesz-profil-fejhallgatohoz, celgorbe-illesztes]
checked: 15b7bf5
source: 4f05e8fabc81
---

**Kurz gesagt:** Zeichnet die gemessenen Kurven von bis zu drei Kopfhörern übereinander, damit Sie sehen, wie sie sich
unterscheiden.

## Wofür ist das gut?
Aus einer Beschreibung lässt sich schwer vorstellen, was „warmer“ oder „scharfer“ Klang bedeutet. Die Kurven zeigen, welcher
Kopfhörer mehr Bass liefert und welcher betonte Höhen hat.

## Wann sollten Sie es nutzen?
Vor dem Kauf oder wenn Sie verstehen möchten, warum Ihre beiden Kopfhörer unterschiedlich klingen.

## Schritte
1. Drücken Sie auf der Seite [Werkzeuge](ui:nav.tools) unter [Kopfhörervergleich](ui:hpc.cardTitle) auf
   [Vergleich öffnen](ui:hpc.cardOpen).
2. Suchen Sie im Abschnitt [Modellkatalog](ui:hpc.catalogTitle) das erste Modell und klicken Sie es an.
3. Fügen Sie das zweite hinzu, und wenn Sie möchten, auch ein drittes.
4. Schauen Sie die Kurven an. Bass ist links, Höhen sind rechts. Das Band zeigt die Zielkurve, einen ausgewogenen Klang.
5. Mit [Korrektur berechnen](ui:hpc.computeFit) sehen Sie, wie weit ein EQ jedes Modell verbessern könnte.

Die Schaltfläche [Aktiver EQ](ui:hpc.activeEqBtn) zeichnet Ihre aktuelle EQ-Einstellung in die Kurve ein. Sie erscheint nur
für Kopfhörer, für die Sie mit [An eigenes Ziel anpassen](ui:hpc.fitBtn) ein Profil erstellt haben.

## Was werden Sie hören?
Nichts, das ist nur eine Zeichnung. Ihr aktueller Klang ändert sich nicht.

## Häufige Fehler
- **Sie vergleichen Kurven von verschiedenen Messständen.** Ein Messstand ist ein Kunstohr. Mit einem anderen Ohr ergibt
  selbst derselbe Kopfhörer eine andere Kurve. Unter jedem Modell steht, wer gemessen hat, oft auch mit welchem Messstand.
  Wählen Sie passende aus; Sie können den Namen des Messers auch ins Suchfeld tippen.
- **Sie ziehen Schlüsse aus kleinen Zacken.** Über 8 kHz ändert sich die Kurve schon stark dadurch, wie der Kopfhörer sitzt.
- **Sie vergleichen Over-Ear-Kopfhörer mit In-Ears.** Sie haben unterschiedliche Zielkurven, daher lassen sich die Kurven
  nicht direkt vergleichen.

## Grenzen
- Die Kurve zeigt die Klangfarbe. Sie zeigt nicht Tragekomfort, Raumgefühl oder Lautstärke.
- Die Messungen stammen von anderen Personen, jeweils an einem Exemplar. Das Programm lädt sie herunter, daher brauchen Sie
  Internet.
- Mit [Eigene Datei…](ui:hpc.uploadOwn) können Sie eine eigene Messung aus einer .txt- oder .csv-Datei laden.
