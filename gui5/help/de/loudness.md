---
id: loudness
title: "Loudness: voller Klang bei kleiner Lautstärke"
lang: de
group: hangzas
order: 6
platforms: [linux, pi, windows, macos]
keywords: [Loudness, leise, nachts, Bass, Gehör, Lautstärke]
phrases: [kein Bass bei kleiner Lautstärke, abends leise Musik hören, klingt leise dünn, spätabends hören]
related: [bass-enhancer, preamp-tulvezerles, autogain]
checked: 15b7bf5
source: 8cada9618b14
---

**Kurz gesagt:** Wenn Sie leise hören, holt es den Bass und die Höhen zurück, die Ihre Ohren dann schwächer wahrnehmen.

## Wofür ist das gut?
Bei geringer Lautstärke hören unsere Ohren nicht alles gleich stark: die tiefsten und höchsten Töne treten stärker zurück
als die Mitten. Deshalb klingt Musik dünn, wenn man sie abends leiser dreht. Loudness senkt die Lautstärke ab, nimmt aber
weniger von Bass und Höhen weg.

## Wann sollten Sie es nutzen?
- Abends oder im Büro, wenn Sie leise hören.
- Wenn die Musik laut gut klingt, aber leise flach wirkt.

Zum lauten Hören schalten Sie es aus, denn dann gibt es nichts auszugleichen.

## Schritte
1. Spielen Sie bekannte Musik und stellen Sie die Lautstärke so ein, wie Sie sie beim **lauten** Hören mögen.
2. Öffnen Sie die Seite [Klang](ui:view.sound), wählen Sie das Modul [Loudness](ui:mod.loudness) und schalten Sie es ein.
3. Drehen Sie die Musik nun hier leiser, nicht am Verstärker: ziehen Sie den Regler [Lautstärkepegel (Volume)](ui:ctl.loudVolume)
   herunter. Abends können −20 dB ein guter Anfang sein, aber kein Wert ist Pflicht: entscheiden Sie nach Gehör.
4. Wechseln Sie zwischen [Verarbeitet](ui:ab.processed) und [Original](ui:ab.original). Beide spielen gleich laut, Sie
   vergleichen also nur die Klangfarbe.

## Weitere Einstellungen
- [Standard (Standard)](ui:ctl.loudStd) – welche Hörstudie für die Berechnung genutzt wird. Sie können den Standard behalten.
- [Betriebsmodus (Mode)](ui:ctl.loudMode) – FFT ist genauer, verzögert aber den Ton. Für Videos nutzen Sie
  [IIR (ohne Latenz)](ui:loud.modeIir).
- [Clipping-Schutz (Hard-clipping)](ui:ctl.loudHclip) – kappt zu große Spitzen. Nur nötig, wenn Sie Verzerrungen hören.

## Was werden Sie hören?
Volleren Bass und klarere Höhen, auch bei niedriger Lautstärke. Je weiter Sie den Regler herunterziehen, desto stärker ist
die Wirkung.

## Häufige Fehler
- **Sie haben es eingeschaltet und nichts änderte sich.** [Lautstärkepegel (Volume)](ui:ctl.loudVolume) steht wahrscheinlich
  noch auf 0 dB.
- **Es dröhnt.** Sie haben in Loudness leiser gestellt, aber am Verstärker lauter gedreht. Stellen Sie den Verstärker zurück.
- **Etwas anderes hebt den Bass ebenfalls an.** Schalten Sie die „Loudness“-Taste am Verstärker und das Modul
  [Bass Enhancer](ui:mod.bass) aus.

## Grenzen
- Das Programm weiß nicht, wie laut der Ton wirklich in Ihrem Raum ist. Deshalb ist Schritt 1 wichtig.
- Es folgt nicht der Systemlautstärke. Drehen Sie diese herunter, wird die Wirkung nicht stärker.
