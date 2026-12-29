---
id: zaj-zenges
title: "Spektrogramm: Was ist Rauschen und was ist Nachschwingen?"
lang: de
group: meres
order: 1.6
platforms: [linux, pi, windows, macos]
keywords: [Spektrogramm, Rauschen, Nachschwingen, Streifen, Brummen, Abklingen]
phrases: [ein Streifen im Spektrogramm, ist das Rauschen oder schwingt mein Raum nach, farbiges Bild der Messung, ein tiefer Ton brummt weiter]
related: [lecsenges-ajanlas, meres-vizeses, brumm-zaj, grafikon-tartomany]
checked: b7e9c07
source: 61e15beb2484
---

**Kurz gesagt:** Was die ganze Zeit bleibt, ist Rauschen. Was nach dem Ton langsam abklingt, ist das Nachschwingen Ihres
Raums. Beides braucht andere Maßnahmen.

## Was zeigt es?
In der Ansicht [Spektrogramm](ui:meas.view.spectrogram) laufen die Töne von tief links nach hoch rechts, und **die Zeit
vergeht von oben nach unten**. Es sieht aus, als würde der Ton das Bild hinunterrinnen.

Die Farbe zeigt, wie stark der Ton dort ist. Standardmäßig sehen Sie Schattierungen eines einzigen Brauns. Im hellen Design
bedeutet dunkler lauter, im dunklen Design heller lauter. Der Farbbalken neben dem Bild sagt, welcher Tonwert wie vielen dB
entspricht. Wenn mehrere Farben leichter zu lesen sind, wählen Sie unter [Farben](ui:spec.scale) die Option
[Farbig](ui:spec.scale.multi).

## Wie Sie beides unterscheiden
- **Ein senkrechter Streifen, der nie endet: gleichmäßiges Rauschen.** Er läuft von oben bis unten durch das Bild, und sein
  Farbton ändert sich kaum. Er ist schon vor dem Testton da. Steht er bei 50 oder 60 Hz oder einem Vielfachen davon, ist es
  wahrscheinlich Netzbrummen.
- **Eine Zunge, die nach unten reicht und verblasst: Nachschwingen.** Sie beginnt mit dem Ton und läuft langsam aus. Je
  länger die Zunge, desto länger bleibt dieser Ton im Raum.
- **Schraffierter Bereich:** dort kann das Programm keine Aussage treffen. Es erfindet kein Ergebnis.

Der Schalter [Wo es am lautesten ist](ui:spec.peaks) zeichnet eine Linie ins Bild: für jeden Ton zeigt sie den Zeitpunkt, zu
dem er am stärksten war.

Das kleinere Bild der Ansicht [Rauschen oder Nachschwingen](ui:meas.view.noise) wird genauso gelesen.

## Schritte
1. Drücken Sie auf der Seite [Werkzeuge](ui:nav.tools) auf [Messung öffnen](ui:meas.cardOpen).
2. Wählen Sie oben die Seite [Abklingen](ui:meas.page.decay) und dann die Ansicht [Spektrogramm](ui:meas.view.spectrogram).
3. Drücken Sie die Schaltfläche [Bass (10–200 Hz)](ui:spec.band.low). Die meisten Probleme liegen in diesem Bereich.
4. Bewegen Sie den Zeiger auf einen Streifen oder eine Zunge: das Programm zeigt Frequenz, Zeit und Pegel.
5. Die Liste in der Ansicht [Rauschen oder Nachschwingen](ui:meas.view.noise) nennt Ihnen auch in Zahlen, welcher Ton was
   ist.

## Wenn es Rauschen ist
- Suchen Sie die Quelle: Lüfter, Kühlschrank, Computer, Netzteil. Schalten Sie sie nacheinander aus und messen Sie erneut.
- Netzbrummen kommt oft über das Kabel, nicht durch die Luft. Der Artikel **Brummen und Rauschen** nennt die Schritte.
- Korrigieren Sie es nicht mit dem EQ. Das Rauschen gehört nicht zur Musik, das Filter würde aber auch von der Musik etwas
  wegnehmen.

## Wenn es Nachschwingen ist
- Der Raum fügt es der Musik hinzu. Vorhänge und Teppiche bewirken bei tiefen Tönen wenig; dicke Absorber können dort mehr
  helfen.
- Ein EQ macht das Nachschwingen nicht kürzer. Wenn er aber einen zu stark gewordenen Ton leiser dreht, wird auch das
  Nachschwingen leiser und stört weniger.
- Auch Lautsprecher und Hörplatz spielen eine Rolle: anderswo werden andere Töne stärker. Das Programm sucht keinen Platz
  für Sie aus, aber auf der Seite [Raumplan](ui:meas.page.plan) berechnet es, was Sie ausprobieren möchten.

## Häufige Fehler
- **Sie wollen jede Zunge beseitigen.** In jedem Raum schwingt etwas nach. Wichtig ist, was sowohl lang als auch stark ist.
- **Sie halten den breiteren Streifen für den stärkeren.** Der Pegel steckt in der Farbe, nicht in der Breite.

## Grenzen
- Bei den tiefsten Tönen ist die Zeit im Bild unscharf. Selbst ein kurzer Ton wirkt dort länger.
- Fehlt die Stille vor der Messung in der Aufnahme, lässt sich Rauschen schwerer erkennen. Eine neue Messung zeigt es.
