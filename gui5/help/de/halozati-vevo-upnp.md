---
id: halozati-vevo-upnp
title: "Netzwerkempfänger und UPnP: Musik vom Telefon"
lang: de
group: beallitasok
order: 6
platforms: [linux, pi, windows, macos]
keywords: [UPnP, DLNA, Netzwerkempfänger, Telefon, NAS, Fernbedienung]
phrases: [Musik vom Handy an den Computer senden, Computer als Netzwerklautsprecher nutzen, Musik von anderem Gerät empfangen]
related: [vezerles-telefonrol, halozati-lejatszok, internetradio]
checked: 15b7bf5
source: 4e6ba64b7182
---

**Kurz gesagt:** Andere Geräte können über das Heimnetz Musik an Aqulify senden, und sie spielt über die Lautsprecher dieses
Computers.

## Wofür ist das gut?
Ihr Computer wird zum Netzwerkplayer. Sie wählen die Musik am Telefon, und sie läuft über Ihre gute Anlage, mit Ihren
Klangeinstellungen.

## Wann sollten Sie es nutzen?
Es gibt zwei Arten, beide sind standardmäßig aus:
- [UPnP-/DLNA-Player](ui:ao.upnp) – für eine App, die an einen UPnP- oder DLNA-Player senden kann. Es spielt die
  Originaldatei. Funktioniert auf jedem System.
- [Netzwerkempfänger](ui:ao.netRecv) – wenn Ihr Telefon oder Computer unter seinen eigenen Audioausgängen nach einem
  Netzwerklautsprecher sucht. Etwa CD-Qualität. Nur unter Linux und Raspberry Pi.

## Schritte
1. Öffnen Sie den Reiter [Einstellungen](ui:nav.settings) → [Audioausgabe](ui:dev.tabOutput).
2. Schalten Sie die gewünschte Funktion ein.
3. Geben Sie bei Bedarf einen Namen ein. Dieser erscheint dann auf dem Telefon.
4. Warten Sie, bis die Statuszeile meldet, dass es läuft.
5. Wählen Sie auf dem Telefon diesen Namen als Player und starten Sie die Musik.

## Was werden Sie hören?
Die am Telefon gewählte Musik über die Lautsprecher des Computers. Beide Geräte müssen im selben Netzwerk sein.

## Häufige Fehler
- **Sie sehen es am Telefon nicht.** Sie sind in einem Gastnetz oder die Firewall des Computers blockiert es. UPnP braucht
  UDP-Port 1900 und TCP-Port 49494.
- **[Netzwerkempfänger](ui:ao.netRecv) startet nicht.** Es wird ein separates Programm gebraucht. Die App zeigt, was Sie mit
  dem Paketmanager installieren müssen.
- **Die Lautstärke ändert sich vom Telefon aus nicht.** [Feste Lautstärke (bitgenau)](ui:ao.upnpFixed) ist eingeschaltet.

## Grenzen
- UPnP hat kein Passwort: jeder im Heimnetz kann es steuern. Unter [Nur von diesen Adressen](ui:ao.upnpAllow) können Sie
  festlegen, welche Geräte angenommen werden.
- [Netzwerkempfänger](ui:ao.netRecv) ist nicht bitgenau und überträgt keine hochauflösende Musik.
