---
id: melynyomo-illesztese
title: "Subwoofer-Anpassung (2.1)"
lang: de
group: meres
order: 7.8
platforms: [linux, pi, windows, macos]
keywords: [Sub, Subwoofer, Frequenzweiche, Phase, Dröhnen, Trennfrequenz, 2.1, Flankensteilheit, Anpassung]
phrases: [wie stelle ich meinen Subwoofer ein, dröhnender Bass, wo Trennfrequenz einstellen, 0 oder 180 Grad Phase, Subwoofer an Lautsprecher anpassen]
related: [elso-szobameres, eredmeny-oldal, szobarajz, gorbek-olvasasa]
checked: f5511150
source: 6a25106c9f20
---

**Kurz gesagt:** In fünf Schritten messen Sie Ihre Lautsprecher und Ihren Subwoofer getrennt, dann zeigt das Programm, wie
Sie die Regler am Subwoofer einstellen (Trennfrequenz, Lautstärke und falls vorhanden Flankensteilheit), und vergleicht 0°
und 180° Phase mit zwei kurzen Messungen. **Diese Funktion ist experimentell; das Programm verändert nichts in Ihrer
Audiokette und nichts am Subwoofer.**

## Wofür ist das gut?
Wenn ein Subwoofer und die Hauptlautsprecher zusammen spielen, kann die Überlappung leicht zu dröhnenden Spitzen oder
Auslöschungen führen. Der Reiter [Subwoofer](ui:meas.page.subalign) hilft, den glattesten Übergang zu finden, ohne dass der
Subwoofer ortbar wird.

## Schritte
1. **[1. Vorbereitung](ui:subalign.step.1):** Beantworten Sie, ob die Lautsprecher über den Hochpassausgang des Subwoofers
   versorgt werden, ob der Subwoofer einen Schalter für die Flankensteilheit hat, und legen Sie fest, wie hoch der Subwoofer
   spielen darf (Standard: 70 Hz). Stellen Sie das Messmikrofon an den Hörplatz und starten Sie
   [Pegeltest starten](ui:subalign.s1.levelStart).
2. **[2. Lautsprecher](ui:subalign.step.2):** Schalten Sie den Subwoofer aus oder drehen Sie ihn herunter und messen Sie nur
   die Lautsprecher. Das Programm schätzt die untere Grenzfrequenz der Lautsprecher.
3. **[3. Subwoofer](ui:subalign.step.3):** Schalten Sie die Lautsprecher stumm, schalten Sie den Subwoofer wieder ein und
   messen Sie. Das Programm prüft, ob wirklich nur der Subwoofer gespielt hat; liefen die Lautsprecher noch mit oder lief der
   Subwoofer schon in Schritt 2, sagt es genau, was schiefging, und lässt Sie es wiederholen.
4. **[4. Vorschlag](ui:subalign.step.4):** Das Diagramm zeigt das erwartete grüne Band, die Zielkurve, die untere Grenze der
   Lautsprecher und die vorgeschlagene Trennfrequenz. Beim Verschieben des Obergrenzen-Reglers wird sofort neu gerechnet.
   Stellen Sie die Regler am Subwoofer entsprechend ein.
5. **[5. Prüfung](ui:subalign.step.5):** Schalten Sie die Lautsprecher wieder ein und führen Sie zwei gemeinsame Messungen
   bei 0° und 180° Phase durch. Das Programm sagt Ihnen, welche Einstellung besser funktioniert. Drücken Sie danach
   [Weiter zur Raumkorrektur](ui:subalign.goToRoom), um die vollständige Raumkorrektur auszuführen.

## Gut zu wissen
- **Ihre Lautsprecher sind nicht geschützt**, wenn sie nicht über den Hochpassausgang des Subwoofers angeschlossen sind: sie
  erhalten weiterhin alle tiefen Frequenzen. Hat Ihr Subwoofer einen gefilterten Ausgang, empfiehlt sich dessen Nutzung.
- **Die Phase wird nie aus der Berechnung geraten**, da getrennte Messungen keine gemeinsame Phasenreferenz haben. Erst die
  beiden gemeinsamen Messungen entscheiden zwischen 0° und 180°.
- **Telefonmikrofon:** Ein Telefonmikrofon kann Tiefbass abschneiden; ein echtes Messmikrofon wird empfohlen.
- **Mitten in der Messung verlassen:** Wegwechseln oder Schließen bricht einen laufenden Sweep sauber ab und behält
  abgeschlossene Schritte innerhalb der Sitzung.
