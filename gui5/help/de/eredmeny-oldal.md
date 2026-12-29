---
id: eredmeny-oldal
title: "Die Ergebnisseite: Was bewirkt die Korrektur?"
lang: de
group: meres
order: 1.5
platforms: [linux, pi, windows, macos]
keywords: [Ergebnis, mittlere Abweichung, berechnet, vorher, nachher, Lautstärke]
phrases: [was bedeutet mittlere Abweichung, wie viel hilft die Korrektur, was ist eine berechnete Kurve, warum ist es nach der Korrektur leiser]
related: [korrekcio-beallitasai, ellenorzo-meres, gorbek-olvasasa, elso-szobameres]
checked: 2b20168
source: 566c9b241a6b
---

**Kurz gesagt:** Hier sehen Sie nebeneinander, was Sie gemessen haben und was von den vorgeschlagenen Filtern zu erwarten
ist. Das Zweite ist berechnet, nicht gemessen.

## Wofür ist das gut?
Nach einer Messung hilft Ihnen diese Seite zu entscheiden, ob Sie die Korrektur möchten. Das Programm führt Sie hierher, wenn
Sie die Messung auf der Seite [Werkzeuge](ui:nav.tools) öffnen.

## Was sehen Sie?
- [Messschritte](ui:res.steps) in der Seitenleiste: wie weit Sie mit der Messung sind. Ein Klick auf einen Schritt öffnet
  diesen Teil des Messfensters.
- [Mittlere Abweichung von der Zielkurve](ui:res.dev): zwei Zahlen in dB, vorher und nachher. Unten steht, was sie bedeuten.
- [Lautstärkeverlust durch die Korrektur:](ui:res.cost) wie viel leiser die Musik wird, damit Anhebungen nicht verzerren.
  Mit dem Regler [Aussteuerungsreserve (Headroom)](ui:rw.headroom) können Sie das ändern.
- [Vorher](ui:res.before): was das Mikrofon gemessen hat.
- [Nachher (berechnet)](ui:res.after): dieselbe Kurve, berechnet mit den eingeschalteten Vorschlagfiltern.
- **Vorschlagskarten:** [Einfach](ui:res.card.simple) schreibt Filter in den EQ, [Detailliert](ui:res.card.detailed) lädt
  eine Filterdatei in den Convolver. Kennt Ihre Engine nur eine der beiden Arten, sehen Sie eine Karte. Die vom Programm
  empfohlene Karte kann die Markierung [Empfohlen](ui:res.card.recommended) tragen.

## Was bedeutet die mittlere Abweichung?
Sie gibt an, wie viele dB die Kurve im Durchschnitt von der Zielkurve entfernt ist. Abweichungen nach oben und unten zählen
gleich. Tiefe und hohe Oktaven haben ebenfalls dasselbe Gewicht. Die Berechnung reicht bis 16 kHz; die Zeile unter der Zahl
zeigt, wo sie beginnt.

Je kleiner sie ist, desto näher liegt der Klang am Ziel. **Null ist nicht das Ziel:** das Programm lässt tiefe Einbrüche
absichtlich ungefüllt und verändert die hohen Töne nur leicht.

## Was ist gemessen und was ist berechnet?
Die Vorher-Kurve und ihre Zahl stammen aus der Messung. Die Nachher-Kurve und ihre Zahl sind **berechnet**: das Programm
rechnet die Wirkung der Filter zur gemessenen Kurve hinzu. Die Wirklichkeit kann abweichen. Eine
[Prüfmessung…](ui:verify.openBtn) zeigt, was tatsächlich passiert ist.

## Schritte
1. Schauen Sie die beiden Zahlen und Kurven an. Wenn Sie beide Lautsprecher gemessen haben, können Sie jede Seite getrennt
   betrachten.
2. Wenn Sie zwei Karten sehen, wählen Sie eine mit [Diese wählen](ui:res.card.pick). Wenn Sie unsicher sind, bleiben Sie bei
   der empfohlenen.
3. Drücken Sie [Details und anwenden](ui:res.simple.details). Die Seitenleiste öffnet sich, dort liegt die Anwenden-Taste.
   [Korrektur anwenden](ui:room.applyBtn) gibt es auch auf der Karte [Anhören](ui:res.listen.title).
4. Hören Sie unter [Anhören](ui:res.listen.title) den Unterschied an.

## Häufige Fehler
- **Sie schauen nur auf die Zahl.** Sehr unterschiedliche Kurven können dieselbe Zahl ergeben. Breite Buckel fallen am
  meisten ins Gewicht.
- **Das Lautere wirkt besser.** Haben beide unterschiedliche Lautstärke, weist das Programm darauf hin. Gleichen Sie die
  Lautstärke an.
- **Sie können nicht zwischen beiden Klängen umschalten.** Klappt das Umschalten nicht, wenden Sie zuerst die Korrektur an.

## Grenzen
- Aus einer Telefonmessung wird keine Korrektur erstellt.
- Die Zahl stammt aus den Messungen an einem Hörplatz. Für andere Bereiche des Raums gilt sie nicht.
