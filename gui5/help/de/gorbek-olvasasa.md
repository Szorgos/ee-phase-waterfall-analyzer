---
id: gorbek-olvasasa
title: "Wie Sie die Messkurven lesen"
lang: de
group: meres
order: 1
platforms: [linux, pi, windows, macos]
keywords: [Messung, Kurve, Frequenzgang, Phase, Wasserfall, Spektrogramm, Nachschwingen, Dröhnen, Abklingen]
phrases: [was bedeutet die Kurve, ich verstehe die Messung nicht, ist mein Ergebnis gut, Grafik nach der Messung lesen]
related: [eredmeny-oldal, elso-szobameres, ellenorzo-meres, mikrofon-kalibracio, zaj-zenges, lecsenges-ajanlas, grafikon-tartomany]
checked: 15b7bf5
source: 541ce1a7ecdd
---

**Kurz gesagt:** Der Frequenzgang beantwortet die meisten Fragen; die anderen Ansichten zeigen, wann ein Ton ankommt und wie
lange er anhält.

## Wofür ist das gut?
Nach einer Messung zeichnet das Programm mehrere Kurven aus derselben Aufnahme. Jede beantwortet eine andere Frage: Welcher
Ton ist stark, welcher kommt zu spät und was schwingt im Raum zu lange nach.

## Wann sollten Sie es nutzen?
Nach einer Raummessung, wenn Sie verstehen möchten, warum Sie diese Korrektur erhalten haben oder wo der Lautsprecher stehen
sollte.

## Die Ansichten
- [Frequenzgang](ui:meas.view.response) – wie laut jeder Ton ist. Bass links, Höhen rechts. Das ist die wichtigste Ansicht.
- [Phase](ui:meas.view.phase) und [Gruppenlaufzeit](ui:meas.view.group_delay) – welcher Ton Ihre Ohren später erreicht.
- [Gefenstert (FDW)](ui:meas.view.fdw) – dasselbe ohne die meisten Reflexionen: zeigt eher den Lautsprecher als den Raum.
- [Energie–Zeit](ui:meas.view.etc) – die Spitzen sind Reflexionen. Je weiter rechts sie liegen, desto später treffen sie ein.
- [Sprungantwort](ui:meas.view.step) – wie der Lautsprecher einem plötzlichen Ton folgt.
- [Spektrogramm](ui:meas.view.spectrogram) – wo die Farbe lange bleibt, dröhnt dieser Ton lange im Raum nach.
- [Wasserfall](ui:meas.view.csd) – wo ein langer Rücken stehen bleibt, dröhnt dieser Ton lange im Raum nach. Ziehen Sie das
  Bild, um es zu drehen.
- [Rauschen oder Nachschwingen](ui:meas.view.noise) – was vom Raum kommt und was gleichmäßiges Rauschen ist, etwa
  Netzbrummen.
- [Spektrogramm](ui:meas.view.spectrogram) – Zeit und Tonhöhe in einem Bild: was lange nachschwingt und was Rauschen ist.
- [Rauschen oder Nachschwingen](ui:meas.view.noise) – eine Liste der nachschwingenden Töne und der gleichmäßigen Geräusche.
- [Nachhallzeiten](ui:meas.view.acoustics) – wie lange der Ton Band für Band abklingt. Darüber sagt
  [Empfohlenes Abklingen](ui:decay.title), ob der Raum trocken, angenehm oder hallig ist.

## Wie viel Nachhall ist gut?
Zu Hause wird ein Durchschnitt zwischen 0,2 und 0,5 Sekunden empfohlen. Ein völlig gedämpfter Raum ist nicht gut, und ein
halliger auch nicht. Der Artikel **Wie viel Nachhall ist gut?** erklärt warum und woher die Zahlen stammen.

## Schritte
1. Drücken Sie auf der Seite [Werkzeuge](ui:nav.tools) auf [Messung öffnen](ui:meas.cardOpen).
2. Wählen Sie oben die Seite [Analyse](ui:meas.page.analysis) und dann eine Ansicht über der Grafik. Beginnen Sie mit
   [Frequenzgang](ui:meas.view.response). [Spektrogramm](ui:meas.view.spectrogram), [Wasserfall](ui:meas.view.csd),
   [Rauschen oder Nachschwingen](ui:meas.view.noise) und [Nachhallzeiten](ui:meas.view.acoustics) finden Sie auf der Seite
   [Abklingen](ui:meas.page.decay).
3. Schauen Sie auf den **Bass**, unter 300 Hz. Ein breiter Buckel dröhnt, ein tiefes Tal fehlt im Klang.
4. Bewegen Sie den Zeiger auf einen Punkt: das Programm zeigt Frequenz und Pegel. Ein Klick sperrt den Zeiger.
5. Ist die Kurve zu unruhig, wählen Sie eine stärkere [Glättung](ui:meas.smooth.label). Das glättet nur das Bild.
6. Der Abschnitt [Hilfe: so lesen Sie es](ui:meas.helpTitle) erklärt immer die gerade geöffnete Ansicht.

## Häufige Fehler
- **Sie wollen jeden kleinen Zacken glattbügeln.** Ihre Ohren bemerken breite Unterschiede, schmale Täler aber kaum.
- **Sie sorgen sich wegen 1–2 dB Unterschied.** In einem Raum sind Schwankungen von 10 dB normal.
- **Sie schauen nur einen Punkt an.** Wenige Zentimeter daneben sieht die Kurve anders aus. Der Durchschnitt mehrerer Punkte
  sagt mehr aus.

## Grenzen
- Ohne Kalibrierungsdatei enthält die Kurve auch die Fehler des Mikrofons.
- Der Bereich unter 20 Hz liegt außerhalb des Testtons und ist daher nicht zuverlässig.
