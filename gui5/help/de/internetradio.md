---
id: internetradio
title: "Internetradio"
lang: de
group: kezdo
order: 5
platforms: [linux, pi, windows, macos]
keywords: [Radio, Sender, Stream, Sendung, Genre, empfohlen]
phrases: [Radio hören, wie füge ich einen Radiosender hinzu, das Radio spielt nicht, Online Sender]
related: [zenelejatszas, nem-szol-semmi]
checked: 15b7bf5
source: f2aec3d0da3c
---

**Kurz gesagt:** Wählen Sie einen der empfohlenen Sender, suchen Sie nach Genre, Land oder Name oder fügen Sie Ihren eigenen
Sender hinzu.

## Wofür ist das gut?
Radio läuft mit denselben Klangeinstellungen wie Ihre eigene Musik. Einen Browser brauchen Sie dafür nicht.

## Wann sollten Sie es nutzen?
Wenn Sie einen Lieblingssender haben, der auch im Internet sendet.

## Schritte
**Aus den empfohlenen Sendern:**
1. Öffnen Sie auf dem Reiter [Bibliothek](ui:view.library) den Bereich [Radio](ui:lib.radio) und wählen Sie
   [Entdecken](ui:radio.discover).
2. Drücken Sie auf das Wiedergabe-Symbol im Senderbild: es startet sofort.
3. Wenn er Ihnen gefällt, fügt das Pluszeichen ihn zu [Meine Sender](ui:radio.own) hinzu.

**Aus dem gesamten Angebot:**
1. Wählen Sie ein Genre und drücken Sie [Sendersuche einschalten](ui:lib.radioCatalogOn). Lesen Sie den Hinweis, und wenn
   Sie ihn annehmen, drücken Sie [Einschalten](ui:lib.radioCatalogOk).
2. Drücken Sie auf den Namen Ihres Landes, um dessen Sender zu sehen, auch lokale. Das Programm kennt das Land anhand der
   Zeitzone des Computers.
3. Sie können die Liste nach Land und Qualität eingrenzen und unten weiterblättern.
4. Tippen Sie den Anfang eines Namens ins Suchfeld: ab zwei Buchstaben sucht es von selbst.

**Mit einer Adresse:**
1. Suchen Sie auf der Website des Senders die Höradresse. Meist heißt sie „Hören“ oder „Stream“.
2. Drücken Sie oben auf [Neuer Sender](ui:lib.radioAdd), geben Sie Name und Adresse ein und drücken Sie
   [Speichern](ui:lib.save).

Zum Ausschalten drücken Sie oben auf [Stopp](ui:lib.radioStop) oder auf die Kachel des laufenden Senders.

Auf einer Senderkachel können Sie über das Menü [Mehr](ui:lib.more) (⋯) die Reihenfolge ändern
([Nach oben](ui:lib.moveUp), [Nach unten](ui:lib.moveDown)), die Adresse ändern ([Adresse ändern](ui:lib.radioEditUrl))
oder den Sender löschen ([Löschen](ui:lib.delete)).

## Was werden Sie hören?
Die Live-Sendung des Senders. Die Qualität hängt vom Sender ab; ein schlechter Stream wird durch das Programm nicht gut.

## Häufige Fehler
- **„Diese Adresse ist eine Webseite, kein Audiostream.“** Sie haben die Adresse der Sender-Website eingegeben, nicht die
  des Streams. Sie brauchen die Höradresse.
- **„Dieser Stream ist verschlüsselt und kann nicht abgespielt werden.“** Ein solcher Stream ist geschützt und lässt sich
  nicht abspielen. Prüfen Sie, ob der Sender eine andere Adresse hat.
- **„Dieser segmentierte (HLS-)Stream nutzt ein Format, das das Programm nicht kennt.“** Die meisten Adressen auf .m3u8
  laufen, aber es gibt einige seltene Audioformate, die das Programm nicht kennt. Auch hier kann eine andere Adresse helfen.
- **Unter Linux oder Raspberry Pi fragt das Programm nach „curl“.** Das ist ein kleines Download-Werkzeug; installieren Sie
  es über den Paketmanager des Systems.
- **Es startet nicht, weil Sie auf einem Netzwerkplayer spielen.** Radio läuft nur auf diesem Computer. Wählen Sie in der
  Ausgangsauswahl in der unteren Leiste wieder diesen Computer.

## Grenzen
- Die empfohlenen Sender haben wir ausgesucht, aber eine Senderadresse kann sich ändern. Startet einer nicht, suchen Sie ihn
  in der vollständigen Liste.
- Bei der Suche sehen die Server des Senderkatalogs die Internetadresse Ihres Computers und wonach Sie suchen. Sie können
  die Suche jederzeit ausschalten ([Suche ausschalten](ui:lib.radioCatalogOff) ganz unten in der Ansicht); Ihre hinzugefügten
  Sender bleiben.
- Die Sendung ist live: nach einer Pause läuft sie dort weiter, wo der Sender jetzt ist, oder höchstens etwa 10 Sekunden
  davor.
- Ein segmentierter (HLS-, Endung .m3u8) Stream startet langsamer und kann etwa eine halbe Minute hinter der Live-Sendung
  liegen.
