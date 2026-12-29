---
id: analog-nezet
title: "Analog-Ansicht: Bandmaschine, Plattenspieler und Zeigerinstrumente"
lang: de
group: hangzas
order: 20
platforms: [linux, pi, windows, macos]
keywords: [analog, VU, Zeiger, Bandmaschine, Plattenspieler, LED, Pegel, Peak]
phrases: [alter Hi-Fi-Look, Tonbandspulen, Zeigeranzeige, Plattenspieler-Bild]
related: [vizeses, limiter, preamp-tulvezerles]
checked: 15b7bf5
source: 51788813f3d4
---

**Kurz gesagt:** Bilder alter Hi-Fi-Geräte, die sich passend zur echten Musik bewegen.

## Wofür ist das gut?
Es ist vor allem fürs Auge gedacht, aber die Anzeigen zeigen einen echten Wert: den Pegel der beiden Seiten. Ein **VU-Meter**
ist das Zeigerinstrument alter Verstärker; es zeigt den mittleren Pegel so, wie Ihre Ohren ihn hören, nicht die kurzzeitige
Spitze.

## Wann sollten Sie es nutzen?
Wenn Sie beim Hören ein schönes Bild möchten oder schnell sehen wollen, ob beide Seiten spielen.

## Schritte
1. Öffnen Sie die Seite [Klang](ui:view.sound) und wählen Sie oben die Ansicht [Analog](ui:analog.tab).
2. Wählen Sie ein Gerät: [Bandmaschine](ui:analog.machine.reel), [Plattenspieler](ui:analog.machine.tt),
   [VU-Meter](ui:analog.machine.vu) oder [LED-Balken](ui:analog.machine.led).
3. Wählen Sie ein Aussehen, zum Beispiel [Metall](ui:analog.style.metal), [Holz](ui:analog.style.wood) oder
   [Foto – live](ui:analog.style.photo). Der LED-Balken hat nur ein Aussehen.
4. Starten Sie Musik.

## Was bedeuten die Anzeigen?
- **Der Zeiger ist im roten Bereich:** die Musik ist im Durchschnitt laut. Das ist kein Fehler und keine Verzerrung.
- **[Peak](ui:analog.peak)-Lampe:** das Signal kam der Obergrenze für einen Moment nahe. Wenn sie oft aufleuchtet, verringern
  Sie die Anhebungen im EQ.
- **[CLIP](ui:analog.clipOn) am LED-Balken:** das Signal hat die Grenze erreicht, es kann also zu Verzerrungen kommen. Die
  Schaltfläche [Peak löschen](ui:analog.resetPeak) löscht die Anzeige.
- **–18, –14, –12:** die Empfindlichkeit des VU-Meters. Wenn der Zeiger ständig im Roten ist, wählen Sie –12. Wenn er sich
  kaum bewegt, –18.

## Was werden Sie hören?
Nichts. Die Ansicht greift nicht in den Klang ein und fügt keinen „analogen“ Klang hinzu.

## Häufige Fehler
- **Beide Spulen sind gleich groß, oder der Tonarm bleibt in der Mitte.** Das Programm weiß nicht, wie weit der Titel ist.
  Bei Radio ist das immer so.
- **Der Zeiger folgt dem Lautstärkeregler nicht.** Das soll er auch nicht: Er misst das Musiksignal ohne die Lautstärke des
  Systems oder des Verstärkers.
- **Nichts dreht sich.** Es läuft keine Musik, oder Sie haben im System weniger Bewegung eingestellt.

## Grenzen
- Zeiger und Lampe zeigen das ausgehende Signal, nicht wie laut es im Raum ist.
- Es ist kein kalibriertes Messgerät zum Aussteuern von Aufnahmen.
