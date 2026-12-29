---
id: elo-spektrogram
title: "Spektrogramm: die Musik von oben gesehen"
lang: de
group: hangzas
order: 22
platforms: [linux, pi, windows, macos]
keywords: [Spektrogramm, Spektrum, Tonhöhe, Draufsicht, Zeit, Heatmap, Bild anhalten]
phrases: [Bild der Musik von oben, was bedeuten die Farben, wo ist der Bass im Bild, versteckte Ansicht einschalten]
related: [vizeses, grafikon-kezelese, latvany-nezet, zaj-zenges]
checked: e0ae9da3
source: 0026e3da8492
---

**Kurz gesagt:** Zeigt die letzten 15 Sekunden der Musik live: wann, wie hoch und wie stark die Töne waren.

## Wie schalten Sie es ein?
Die Ansicht ist standardmäßig ausgeblendet.
1. Öffnen Sie die Seite [Klang](ui:view.sound).
2. Wählen Sie im Menü „…“ neben der Profilauswahl [Spektrogramm-Ansicht](ui:sgram.menu). Die Ansicht öffnet sich, und ihr
   Reiter bleibt neben den anderen stehen.
3. An derselben Stelle können Sie sie wieder ausblenden. Das Programm merkt sich Ihre Wahl.

## Was sehen Sie?
- **Zeit von links nach rechts:** der rechte Rand ist das, was gerade spielt, der linke Rand liegt 15 Sekunden zurück.
- **Tonhöhe von unten nach oben:** Bass unten, Becken und Zischlaute oben.
- **Farbe ist der Pegel:** die Skala steht über dem Bild, zwischen [Leise](ui:sgram.quiet) und [Laut](ui:sgram.loud). Im
  hellen Design sind lautere Stellen dunkler, im dunklen Design heller.

Ein gehaltener Ton ist eine waagerechte Linie, ein Trommelschlag eine senkrechte. Parallele Linien übereinander sind die
Obertöne eines Tons.

## Schritte
1. Starten Sie Musik.
2. Zeigen Sie auf das Bild: Zeit, Tonhöhe und Pegel erscheinen. Mit den Pfeiltasten gehen Sie schrittweise vor, mit Umschalt
   in größeren Schritten.
3. Nutzen Sie [Bild anhalten](ui:sgram.freeze), um Details in Ruhe anzusehen. Die Musik läuft weiter. Nach
   [Bild fortsetzen](ui:sgram.resume) bleibt die übersprungene Zeit leer.
4. Klicken Sie auf [Vollbild](ui:analog.fullscreen.enter) oder doppelklicken Sie auf das Bild zum Vergrößern.

## Was werden Sie hören?
Nichts. Das ist nur ein Bild; es verändert den Klang nicht.

## Häufige Probleme
- **Das Bild ist leer.** Es läuft keine Musik oder es gibt keine Verbindung zur Engine; der Text in der Mitte sagt, was
  zutrifft.
- **Es bewegt sich selten, in Schritten.** In Ihrem System ist reduzierte Bewegung eingeschaltet.

## Grenzen
- Es zeigt den Ton, der das Programm verlässt, links und rechts zusammen. Es zeigt nicht den Klang Ihres Raums.
- Der Pegel ist in dBFS angegeben: 0 dB ist die Obergrenze des digitalen Signals. Das ist ein Richtwert, keine genaue
  Messung.
- Bei sehr tiefen Tönen ist das Bild gröber.
