---
id: nem-szol-semmi
title: "Es kommt kein Ton"
lang: de
group: kezdo
order: 8
platforms: [linux, pi, windows, macos]
keywords: [kein Ton, stumm, Ausgang, Engine, Berechtigung]
phrases: [kein Ton, Kopfhörer funktionieren nicht, ich höre nichts, stumm, Ton ist weg, nichts spielt]
related: [torz-vagy-recseg, elso-inditas, frissites-hibabejelentes]
checked: 8362dfa
source: a24b5fc3d1aa
---

**Kurz gesagt:** Gehen Sie diese Schritte der Reihe nach durch. Die ersten sind die häufigsten Ursachen.

## Wann sollten Sie das lesen?
Wenn kein Ton kommt oder Ton da ist, Ihre Einstellungen aber keine Wirkung haben.

## Schritte
1. **Lautstärke.** Prüfen Sie die Leiste unten im Fenster, die Systemlautstärke und den Verstärker. Eines davon ist
   vielleicht stummgeschaltet.
2. **Geht der Ton an die richtige Stelle?** Öffnen Sie den Reiter [Einstellungen](ui:nav.settings) →
   [Gerät](ui:dev.tabDevice) und wählen Sie in der Liste [Ausgabegerät (DAC)](ui:sink.label) das Gerät, über das Sie hören
   möchten. Der **DAC** ist das Bauteil oder externe Gerät, das den Ton an Kopfhörer oder Verstärker weitergibt.
3. **Läuft die Engine?** Schauen Sie oben rechts. Steht dort [Engine getrennt](ui:engine.offline), schließen Sie Aqulify
   vollständig und starten Sie es neu.
4. **Läuft die Wiedergabe auf einem Netzwerkplayer?** Zeigt die untere Leiste den Namen eines anderen Geräts, wählen Sie
   wieder diesen Computer.
5. **Belegt ein anderes Programm die Soundkarte?** Schließen Sie andere Musikplayer.

## Wenn Sie Linux nutzen (auch Raspberry Pi)
- In den Toneinstellungen des Systems sollte **Aqulify** der Ausgang sein. Ist etwas anderes gewählt, gibt es zwar Ton, aber
  Ihre Einstellungen wirken nicht.

## Wenn Sie Windows nutzen
- Die Anzeige [Bereitschaft – Keine Wiedergabe](ui:engine.idle) ist kein Fehler. Sie verschwindet, sobald Musik startet.
- Meldet eine gelbe Warnung oben, dass auf diesem Gerät keine Tonverarbeitung läuft, drücken Sie auf die Schaltfläche darin.
  Haken Sie das Gerät in der sich öffnenden Liste an und starten Sie den Computer neu. Neue oder neu gekoppelte Geräte
  brauchen das manchmal.

- Einstellungen wirken nach einem Update nicht? Starten Sie den Computer neu: eventuell ist noch das alte Plugin geladen.

## Wenn Sie macOS nutzen
- Sehen Sie [Berechtigung erforderlich](ui:engine.macPermission), öffnen Sie Systemeinstellungen → Datenschutz & Sicherheit
  → Bildschirm- und Systemaudioaufnahme. Erlauben Sie Aqulify und starten Sie es neu, falls weiterhin kein Ton kommt. Hat
  Ihr Ausgang auch ein Mikrofon (wie ein USB-Headset), ist auch die Mikrofon-Berechtigung nötig; Aqulify nimmt dafür nichts
  vom Mikrofon auf.
- macOS-Versionen älter als 14.2 brauchen außerdem ein kostenloses virtuelles Audiogerät. Das Programm zeigt seinen Namen,
  wenn Sie auf die Statusanzeige oben zeigen.

## Häufige Fehler
- **Nur die anderen Programme sind stumm.** Sie haben den Exklusivmodus eingeschaltet. Die Soundkarte wird dann nur vom
  Aqulify-Player genutzt. Schalten Sie ihn auf dem Reiter [Einstellungen](ui:nav.settings) → [Player](ui:dev.tabPlayer) aus.
- **Sie haben die Kopfhörer abgesteckt.** Stecken Sie sie wieder an oder wählen Sie wie in Schritt 2 einen anderen Ausgang.

## Wenn nichts davon hilft
Öffnen Sie die drei Punkte oben in der Leiste ([Weitere Aktionen](ui:ui5.moreMenu)) und wählen Sie
[Problem melden](ui:er.reportBtn). Wählen Sie dort [Kein Ton](ui:er.sym_noSound).
