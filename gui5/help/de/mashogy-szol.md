---
id: mashogy-szol
title: "Der Klang unterscheidet sich zwischen zwei Modi"
lang: de
group: kezdo
order: 10
platforms: [linux, pi, windows, macos]
keywords: [Exklusivmodus, Klangverbesserungen, Klangfarbe, Laptop, Unterschied]
phrases: [klingt anders als vorher, im Player besser als im Browser, unterschiedlicher Klang in beiden Modi, seltsamer Laptop Klang]
related: [torz-vagy-recseg, kesz-profil-fejhallgatohoz]
checked: 15b7bf5
source: e3877481092b
---

**Kurz gesagt:** Wenn dieselbe Musik in zwei Fällen unterschiedlich klingt, nimmt sie meist zwei verschiedene Wege, und auf
einem davon verändert noch etwas anderes den Ton.

## Wann sollten Sie das lesen?
Wenn sich der Klang ändert, sobald Sie den Exklusivmodus ein- oder ausschalten, obwohl Sie sonst nichts geändert haben. Oder
wenn der Player von Aqulify anders klingt als ein anderes Programm.

## Warum passiert das?
Normalerweise läuft der Ton über den Mixer des Systems. Der **Exklusivmodus** überspringt ihn: der Player schickt die Musik
direkt an die Soundkarte. Auf vielen Laptops fügt der Hersteller auf dem Systemweg eine eigene Abstimmung hinzu, etwa eine
Bassanhebung für kleine Lautsprecher. Der Exklusivmodus lässt diese weg, deshalb klingt es anders.

## Schritte unter Windows
1. Öffnen Sie die Windows-Einstellungen: System → Sound.
2. Wählen Sie das Ausgabegerät, über das Sie hören.
3. In den erweiterten Einstellungen sollten **Audioverbesserungen** aus sein.
4. **Raumklang** sollte ebenfalls aus sein.
5. Hören Sie beide Modi noch einmal an. Jetzt sollten sie gleich klingen.

Gefällt Ihnen die werkseitige Abstimmung besser, lassen Sie sie ruhig an. Das ist Geschmackssache, kein Fehler.

## Schritte unter Linux, Raspberry Pi und macOS
1. Prüfen Sie die Toneinstellungen des Systems und Ihre anderen Programme auf einen zweiten Equalizer. Gibt es einen,
   schalten Sie ihn aus.
2. Unter Linux sollte **Aqulify** der Systemausgang sein; sonst umgeht der Ton anderer Programme Ihre Einstellungen.
3. Unter macOS probieren Sie die Musik auch im Exklusivmodus: [Einstellungen](ui:nav.settings) →
   [Player](ui:dev.tabPlayer) → [Exklusiver Modus (hog mode)](ui:ao.exclusiveHog). Er wirkt ab dem nächsten Titel.

## Was werden Sie hören?
Beide Wege klingen einander viel ähnlicher. Bleibt ein Unterschied, prüfen Sie die Lautstärke: lauter wirkt fast immer
besser.

## Häufige Fehler
- **Zwei Korrekturen gleichzeitig.** Die eigene App des Kopfhörers und ein Aqulify-Profil zusammen sind zu viel.
- **Andere Programme sind im Exklusivmodus stumm.** Das ist kein Fehler: nur der Player nutzt dann die Soundkarte.

## Grenzen
- Bluetooth komprimiert den Ton und kann daher immer anders klingen als ein Kabel.
- Externe USB-Soundkarten haben selten eine Werksabstimmung, dort tritt das meist nicht auf.
