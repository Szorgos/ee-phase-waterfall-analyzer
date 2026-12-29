---
id: vezerles-telefonrol
title: "Steuerung vom Telefon oder einem anderen Computer"
lang: de
group: kezdo
order: 6
platforms: [linux, pi, windows, macos]
keywords: [Fernbedienung, Telefon, QR-Code, Koppeln, WLAN, Bluetooth]
phrases: [mein Handy findet den Computer nicht, vom Telefon aus steuern, Fernbedienung, mobile App, anderen Computer steuern]
related: [elso-inditas, zenelejatszas]
checked: 15b7bf5
source: b92884e2348c
---

**Kurz gesagt:** Sie können Musik und Klangeinstellungen von einem Android-Telefon oder einem anderen Computer aus steuern.

## Wofür ist das gut?
Sie können vom Sofa aus Titel überspringen, die Lautstärke regeln und den Klang anpassen. Praktisch auch, wenn die Musik auf
einem Computer ohne Bildschirm läuft.

## Wann sollten Sie es nutzen?
Wenn Telefon und Computer im selben Heimnetz sind. Schalten Sie es nicht in öffentlichem WLAN ein, weil die Verbindung
nicht verschlüsselt ist.

## Ein Telefon koppeln
1. Installieren Sie die App **Aqulify Remote** von der Aqulify-Website auf dem Telefon.
2. Drücken Sie am Computer auf dem Reiter [Werkzeuge](ui:nav.tools) auf [Telefon koppeln](ui:tools.btnRemote).
3. Schalten Sie [Netzwerkzugriff für die Handy-Fernbedienung](ui:remote.enable) ein. Ein QR-Code erscheint.
4. Wählen Sie am Telefon das Koppeln eines neuen Computers und scannen Sie den QR-Code.

**Koppeln** bedeutet, dass sich der Computer Ihr Telefon merkt. Ohne Koppeln kann niemand den Computer steuern.

## Einen anderen Computer steuern
1. Öffnen Sie auf dem anderen Computer ebenfalls das Fernbedienungs-Fenster, schalten Sie den Netzwerkzugriff ein und lassen
   Sie es offen. Es zeigt die Adresse und den 6-stelligen Code.
2. Wählen Sie auf diesem Computer auf dem Reiter [Werkzeuge](ui:nav.tools) [+ Gerät hinzufügen…](ui:target.addMachine).
3. Geben Sie Adresse und Code ein und drücken Sie [Koppeln und steuern](ui:target.btnPair).
4. Oben im Fenster steht, welchen Computer Sie gerade steuern. Zum Zurückkehren drücken Sie
   [Zurück zum lokalen Gerät](ui:target.switchBack).

## Was werden Sie hören?
Der Klang ändert sich nicht. Die Musik spielt weiterhin auf dem Computer, den Sie steuern.

## Häufige Fehler
- **Der Code ist abgelaufen.** Ein Code gilt nur kurze Zeit. Drücken Sie [Neuer Code](ui:remote.newCode).
- **Das Telefon sieht den Computer, verbindet aber nicht.** Vielleicht blockiert die Firewall des Computers. Zeigt das
  Fenster einen Befehl dafür an, können Sie ihn mit [Kopieren](ui:remote.firewallCopy) kopieren.
- **Es ist nicht dasselbe Netzwerk.** Aus einem Gast-WLAN oder über mobile Daten sieht das Telefon den Computer nicht.
- **Sie können die Musikordner vom Telefon aus nicht ändern.** Dafür braucht es eine eigene Berechtigung, die Sie am
  Computer in der Liste der gekoppelten Geräte erteilen: setzen Sie den Haken bei **Admin** neben dem Telefon.

## Grenzen
- Die Telefon-App ist für Android gemacht.
- Als Ausweichlösung funktioniert es auch über Bluetooth, wenn der Computer unter Windows oder Linux läuft. Unter macOS gibt
  es das nicht.
- Geht ein Telefon verloren, können Sie es in der Liste der gekoppelten Geräte mit [Entfernen](ui:remote.revoke) sperren.
