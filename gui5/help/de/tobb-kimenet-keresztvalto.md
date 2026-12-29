---
id: tobb-kimenet-keresztvalto
title: "Mehrere Ausgänge und Frequenzweiche"
lang: de
group: hangzas
order: 15
platforms: [linux, pi, macos]
keywords: [mehrere Soundkarten, Zone, Frequenzweiche, Subwoofer, Hochtöner, Verzögerung]
phrases: [zwei Soundkarten gleichzeitig, Subwoofer an eigenem Ausgang, in mehreren Räumen abspielen, Aktivlautsprecher]
related: [hangutankenti-eq, mono-melyvagas, kizarolagos-mod-asio]
checked: 8362dfa
source: f3aa53f90a83
---

**Kurz gesagt:** Sie können Ton gleichzeitig an 2–4 Soundkarten senden. Entweder spielt jede mit eigenen Einstellungen, oder
jede erhält einen Teil des Tons.

## Wofür ist das gut?
- **Unabhängige Zonen:** jeder Ausgang hat seine eigenen vollständigen Klangeinstellungen. Zum Beispiel Kopfhörer mit eigenem
  Profil und Lautsprecher mit Raumkorrektur.
- **Aktive Frequenzweiche:** das Programm teilt den Ton in Tiefen und Höhen (oder mehr Bänder) und schickt jedes Band an
  einen anderen Ausgang. Zum Beispiel Subwoofer und kleine Lautsprecher.

## Wann sollten Sie es nutzen?
Wenn Sie mehrere Soundkarten oder DACs haben (ein DAC wandelt das digitale Signal in analogen Ton) und alle gleichzeitig
nutzen möchten.

## Was brauchen Sie?
Linux, Raspberry Pi oder macOS und mindestens zwei Ausgabegeräte. Unter Windows gibt es diese Funktion nicht.

## Schritte
1. Öffnen Sie auf dem Reiter [Klang](ui:view.sound) in der Modulliste das Modul [Ausgänge](ui:mo.tab).
2. Wählen Sie den [Modus](ui:mo.mode): [Unabhängige Zonen](ui:mo.modeZones) oder
   [Aktive Frequenzweiche](ui:mo.modeXover).
3. Stellen Sie [Anzahl der Ausgänge](ui:mo.count) ein. Ausgang 1 ist das Gerät, das Sie unter
   [Einstellungen](ui:nav.settings) → [Gerät](ui:dev.tabDevice) gewählt haben.
4. Wählen Sie für die übrigen Ausgänge ein Gerät in der Liste [Soundkarte](ui:mo.device) und schalten Sie es ein.
5. **Frequenzweiche:** wählen Sie die [Flankensteilheit](ui:mo.slope) und tragen Sie die
   [Trennfrequenzen (Hz)](ui:mo.xover) ein.
6. Jeden Ausgang können Sie einzeln anpassen: [Verstärkung](ui:mo.gain), [Verzögerung](ui:mo.delay) und
   [Polarität umkehren](ui:mo.invert).
7. **Zonen:** drücken Sie [Bearbeiten](ui:mo.edit), um zu wählen, welchen Ausgang Sie gerade einstellen.

## Was werden Sie hören?
Bei Zonen spielt jeder Ausgang mit eigenen Einstellungen. Bei der Frequenzweiche bekommt jeder Lautsprecher nur den für ihn
gedachten Bereich.

## Häufige Fehler
- **Ein ungeschützter Hochtöner.** Ihn kann ein Vollbereichssignal erreichen, etwa wenn das Programm beendet wird oder die
  Frequenzweiche aus ist. Unter macOS spielt auch der eingebaute Player im Vollbereich, weil die Frequenzweiche dort nicht
  auf ihn wirkt. Schalten Sie einen Schutzkondensator davor (ein Bauteil, das tiefe Töne sperrt) und testen Sie zuerst leise.
- **Nicht bemerken, dass Sie einen anderen Ausgang bearbeiten.** Die Anzeige [Ausgang bearbeiten:](ui:mo.editing) weist
  darauf hin.

## Grenzen
- Unter Linux sind die Ausgänge 2–4 nicht samplegenau mit dem ersten synchronisiert.
- Ziehen Sie die Soundkarte von Ausgang 2–4 ab, wird dieser Ausgang stumm. Unter Linux und macOS schaltet das Abziehen der
  Hauptkarte bei aktiver Frequenzweiche alle Ausgänge stumm, bis sie zurück ist (unter macOS noch nicht mit echter
  Soundkarte getestet).
- Eine gespeicherte Frequenzweiche wird beim Start wiederhergestellt (wenn Wiederherstellen an ist); unabhängige Zonen
  bleiben bis zur Wiederherstellung aus.
- Unter macOS wirkt dies derzeit nicht auf den eingebauten Player, wohl aber auf den Ton anderer Programme.
