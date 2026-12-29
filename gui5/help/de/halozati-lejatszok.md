---
id: halozati-lejatszok
title: "Musik an einen Netzwerkplayer senden"
lang: de
group: zene
order: 4
platforms: [linux, pi, windows, macos]
keywords: [Netzwerkplayer, Streamer, DLNA, UPnP, Verstärker]
phrases: [Musik an meinen Verstärker senden, auf WLAN Lautsprecher abspielen, Netzwerkverstärker, im Wohnzimmer abspielen]
related: [zenetar, halozati-vevo-upnp, nem-szol-semmi]
checked: 15b7bf5
source: 32105a4725e8
---

**Kurz gesagt:** Ihre Bibliothek kann auch auf einem anderen Gerät spielen, zum Beispiel auf einem Netzwerkverstärker. Diese
Funktion ist experimentell.

## Wofür ist das gut?
Viele Verstärker und Netzwerkplayer können Musik aus dem Heimnetz empfangen. Hier ist Aqulify eine Fernbedienung: es sagt
dem Gerät, was es spielen soll, und das Gerät holt sich die **Originaldatei** von Ihrem Computer.

## Wann sollten Sie es nutzen?
Wenn Ihre bessere Anlage an einem Netzwerkplayer hängt, Ihre Musik aber auf dem Computer liegt.

## Schritte
1. Schalten Sie den Player ein und achten Sie darauf, dass er im selben Netzwerk wie Ihr Computer ist.
2. Öffnen Sie unten im Fenster in der Player-Leiste [Wo abspielen?](ui:streamer.where).
3. Drücken Sie [Suchen](ui:ao.streamersSearch).
4. Wählen Sie das Gerät aus der Liste.
5. Starten Sie ein Album auf der Seite [Bibliothek](ui:view.library).
6. Um zurückzukehren, wählen Sie an derselben Stelle [Dieser Computer](ui:streamer.thisDevice).

## Was werden Sie hören?
Die Musik auf dem anderen Gerät, mit dem eigenen Klang dieses Geräts.

## Häufige Fehler
- **Die Musik startet nicht.** Meist blockiert die Firewall des Computers. Erlauben Sie den TCP-Port 47825 für das Heimnetz.
- **Der EQ hat keine Wirkung.** Das Gerät erhält die Originaldatei, sodass die Klangeinstellungen von Aqulify dort nicht
  wirken.
- **Ein Titel wird übersprungen.** Das Gerät kennt dieses Format nicht. Das Programm zeigt an, welcher übersprungen wurde.
- **Eine andere App hat das Gerät übernommen.** Mit der Wiedergabetaste holen Sie es zurück.

## Grenzen
- Nur die Warteschlange der Bibliothek lässt sich senden. Radio und der Ton anderer Programme nicht.
- Manche Geräte sieht das Programm, kann sie aber nicht steuern. Dort steht der Hinweis
  [nur Erkennung](ui:streamer.discoveryOnly).
- Die Übertragung im Heimnetz ist nicht verschlüsselt. Nutzen Sie sie nicht in einem öffentlichen Netzwerk.
