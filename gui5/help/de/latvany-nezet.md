---
id: latvany-nezet
title: "Lichtspiel: fünf 3D-Visualisierungen für Ihre Musik"
lang: de
group: hangzas
order: 21
platforms: [linux, pi, windows, macos]
keywords: [Lichtspiel, Visualisierung, 3D, Zeitrohr, Tunnel, Trichter, Perlen, Perlenrohr, Stereo, Palette]
phrases: [3D Musikvisualisierung, was bedeuten die Achsen, ruhige Tunnelbewegung, reduzierte Bewegung]
related: [vizeses, analog-nezet, grafikon-kezelese]
checked: be48442d
source: caf4f6aeaa56
---

**Kurz gesagt:** Fünf 3D-Visualisierungen aus dem echten Audiospektrum; den Klang verändern sie nicht.

## Was bedeuten die Richtungen?
- **Tonhöhe:** Bei [Zeitrohr](ui:vis.kind.tube), [Perlen](ui:vis.kind.pearls) und [Perlenrohr](ui:vis.kind.pearltube)
  läuft die Tonhöhe von links (Bass) nach rechts (Höhen). Bei [Tunnel](ui:vis.kind.tunnel) und
  [Trichter](ui:vis.kind.funnel) ist der Bass unten und die Höhen sind oben.
- **Lautstärke:** Der Abstand zur Mittelachse (oder die Höhe bei den Perlen) zeigt, wie laut jede Frequenz ist.
- **Zahlen:** Die Rohre zeigen unten die Frequenz; Perlen zeigen Frequenz, Pegel (dB, bezogen auf die aktuelle Spitze der
  Musik) und verstrichene Zeit (s).
- **Zeit:** Zeitrohr und Perlenrohr wickeln die letzten Sekunden um den Zylinder; Tunnel und Trichter stapeln Ringe in der
  Zeit; Perlen treiben mit der Zeit nach hinten.
- **Linker und rechter Kanal:** Bei [Tunnel](ui:vis.kind.tunnel) und [Trichter](ui:vis.kind.funnel) ist die linke Hälfte
  der linke Kanal und die rechte Hälfte der rechte Kanal. Sendet eine ältere Engine keine getrennten Stereospektren, zeigen
  beide Seiten das gemeinsame Spektrum und es erscheint ein kleiner Hinweis.

## Schritte
1. Öffnen Sie die Seite [Klang](ui:view.sound) und wählen Sie oben [Lichtspiel](ui:vis.tab).
2. Wählen Sie eine der fünf Visualisierungen und eine Farbpalette (jede merkt sich ihre eigene Palette).
   [Regenbogen](ui:vis.pal.szivarvany) färbt nach Tonhöhe, die anderen Paletten nach Lautstärke; die Perlen sind immer nach
   Tonhöhe gefärbt.
3. **Drehen:** Ziehen Sie mit der Maus und zoomen Sie mit dem Mausrad. Mit der Tastatur nutzen Sie die Pfeile, + und −; Pos1
   setzt die Ansicht zurück. Keine Visualisierung dreht sich von selbst.
4. Unter [Einstellungen](ui:nav.settings) haben die Rohre die Einstellungen [Durchmesser](ui:vis.diameter) und
   [Drehung](ui:vis.turnMode): das Rohr dreht sich im Takt oder in der von Ihnen gewählten Zeit. Die anderen Visualisierungen
   haben eine Geschwindigkeit, und Tunnel hat eine Richtung ([Kommt entgegen](ui:vis.tunnel.toward) /
   [Entfernt sich](ui:vis.tunnel.away)) sowie eine Bewegung ([Ruhig](ui:vis.tunnel.calm) /
   [Lebhaft](ui:vis.tunnel.lively)).
   Dort finden Sie auch die [Qualitätsstufe](ui:vis.level): eine höhere Stufe sieht besser aus, belastet aber die
   Grafikkarte stärker. Die Einstellung gilt auch für den 3D-Wasserfall. Ist das Zeichnen für den Rechner dauerhaft zu viel,
   wird es von selbst sparsamer.
5. Klicken Sie auf [Vollbild](ui:analog.fullscreen.enter) oder doppelklicken Sie auf die Fläche zum Vergrößern.

## Komfort und reduzierte Bewegung
- Lassen Sie Tunnel auf [Ruhig](ui:vis.tunnel.calm), wenn Sie Bewegung stört: es schwankt nicht und die Mitte bleibt ruhig.
- Ist in Ihrem System reduzierte Bewegung aktiviert, dreht oder schwankt keine Visualisierung – nur die Form folgt der Musik.

## Was werden Sie hören?
Nichts. Die Ansicht zeichnet nur das ausgehende Audiosignal.
