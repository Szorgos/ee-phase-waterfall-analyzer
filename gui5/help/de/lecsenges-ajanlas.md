---
id: lecsenges-ajanlas
title: "Wie viel Nachhall ist gut?"
lang: de
group: meres
order: 1.8
platforms: [linux, pi, windows, macos]
keywords: [Abklingen, Nachhall, Echo, empfohlen, trocken, Studio]
phrases: [mein Raum hallt, der Raum ist zu dumpf, wie viel Nachhall ist gut für Musik, ist meine Raumakustik gut, brauche ich Teppich oder Vorhänge]
related: [zaj-zenges, meres-vizeses, gorbek-olvasasa, szobarajz]
checked: b7e9c07
source: b7841fe0d34c
---

**Kurz gesagt:** Zum Musikhören zu Hause ist eine Nachhallzeit zwischen 0,2 und 0,5 Sekunden ein guter Ausgangspunkt. Das ist
**eine Empfehlung, keine Regel**: wenn Sie es anders mögen, ist das kein Fehler.

## Was ist Nachhall?
Es ist die Zeit, die der Ton im Raum bleibt, nachdem die Musik aufgehört hat. Genauer: die Zeit, bis er um 60 dB leiser
geworden ist. Das Programm betrachtet den Durchschnitt der Töne zwischen 200 Hz und 4 kHz.

## Wo sehen Sie ihn?
1. Drücken Sie auf der Seite [Werkzeuge](ui:nav.tools) auf [Messung öffnen](ui:meas.cardOpen) und wählen Sie oben die Seite
   [Abklingen](ui:meas.page.decay).
2. Öffnen Sie die Ansicht [Nachhallzeiten](ui:meas.view.acoustics).
3. Wählen Sie den Vergleich: [Zuhause hören](ui:decay.home) oder [Studio (EBU / ITU)](ui:decay.studio).
4. Schauen Sie, wo die gemessene Kurve im Vergleich zum [empfohlener Bereich](ui:decay.band) verläuft, und lesen Sie den Satz
   darunter.

Der Studio-Vergleich braucht außerdem das Raumvolumen. Das Programm berechnet es aus den Maßen im
[Raumplan](ui:meas.page.plan), oder Sie tippen es in das Feld [Raumvolumen (m³)](ui:decay.volume) ein.

## Die vier Stufen
| Mittlere Nachhallzeit | Was bedeutet das? |
| --- | --- |
| unter 0,2 s | Sehr trocken. Musik kann leblos wirken. |
| 0,2–0,4 s | Angenehm. Liegt im empfohlenen Bereich für Studios. |
| 0,4–0,5 s | Gut für zu Hause, etwas lebendig. |
| über 0,5 s | Hallig. Teppich, Vorhänge, Bücherregal oder Absorber können viel helfen. |

## Warum ist ein zu trockener Raum nicht gut?
Ein Teil der Reflexionen gehört zur Musik: sie lassen sie räumlich und lebendig wirken. Schluckt man alle, rückt der Klang
nahe heran und wird trocken. Außerdem fangen dünne Absorber vor allem hohe Töne ab. Der Bass schwingt weiter nach, sodass der
Klang zugleich dumpf und dröhnend wirken kann.

## Warum ist der Bass anders?
In einem kleinen Raum klingt unter 200 Hz nicht alles gleichmäßig ab; einzelne Töne schwingen für sich nach. Der Durchschnitt
sagt darüber nichts, deshalb betrachtet das Programm dort jeden Ton einzeln.

Je tiefer ein Ton ist, desto länger darf er dauern, bevor er stört. Laut Forschung liegt diese Grenze bei Musik etwa bei 0,5 s
bei 63 Hz und etwa 0,12 s bei 250 Hz. Das Programm prüft das nicht. Die Ansicht
[Rauschen oder Nachschwingen](ui:meas.view.noise) zeigt aber, wie lange jeder tiefe Ton abklingt, damit Sie es selbst
vergleichen können.

## Wenn der Nachhall lang ist
- Große, weiche Flächen wirken auf Mitten und Höhen: Teppich, Vorhänge, Polstermöbel, Bücherregal.
- Bei tiefen Tönen helfen eher dicke Absorber.
- Ein EQ verkürzt den Nachhall des Raums nicht. Schwingt ein tiefer Ton nach, kann es helfen, den zu starken Anteil leiser zu
  machen.

## Woher stammen die Zahlen?
- **EBU Tech 3276** (1998): 0,2–0,4 s für Studios. Ein größerer Raum geht mit einer längeren Zeit einher, etwa 0,25 s bei
  100 m³.
- **ITU-R BS.1116-3** (2015): dieselbe Formel für Räume bei Hörtests.
- **F. Toole**, Acoustics Today (2013): höchstens etwa 0,5 s für einen Wohnraum, damit Sprache klar bleibt.
- **Fazenda, Stephenson und Goldberg**, Journal of the Acoustical Society of America (2015): wie lange ein tiefer Ton
  nachschwingen darf, bevor man ihn hört.

## Häufige Fehler
- **Sie jagen einer Zahl hinterher.** Zwischen 0,35 und 0,45 s ist kaum ein Unterschied. Suchen Sie zuerst nach Tönen, die
  herausstechen.
- **Sie messen einen leeren Raum.** Messen Sie so, wie Sie normalerweise hören: möbliert, mit geschlossener Tür.

## Grenzen
- Aus einer verrauschten Messung lässt sich der Nachhall nicht immer berechnen. Dann gibt das Programm kein Urteil ab.
- Die Empfehlung gilt für das Hören mit Lautsprechern. Bei Kopfhörern spielt der Raum keine Rolle.
