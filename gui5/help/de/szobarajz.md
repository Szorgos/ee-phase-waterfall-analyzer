---
id: szobarajz
title: "Raumplan: Lautsprecherpositionen und der Bass"
lang: de
group: meres
order: 7.5
platforms: [linux, pi, windows, macos]
keywords: [Raumplan, Grundriss, Lautsprecherposition, Ecke, Öffnung, Durchgang, Symmetrie, Paneel, Absorber, Reflexion, 3D, Dachgeschoss, Dachschräge, L-förmiger Raum, Möbel, Absorption, Steinwolle, Fenster]
phrases: [wo soll ich meine Lautsprecher hinstellen, Lautsprecher in der Ecke, offener Durchgang in der Wand, Dachgeschossraum, L-förmiger Raum, wo ein Absorberpaneel anbringen, wie dick soll ein Paneel sein, wo soll ich im Raum sitzen, Raumabmessungen]
related: [elso-szobameres, eredmeny-oldal, gorbek-olvasasa, lecsenges-ajanlas]
checked: 2b20168
source: 09f2bc43bfbe
---

**Kurz gesagt:** Sie zeichnen Ihren Raum, und das Programm berechnet, wie der Bass an Ihrem Sitzplatz klingen könnte. Sie
brauchen kein Mikrofon. **Das dient nur zur Orientierung: es ersetzt keine Messung mit einem Messmikrofon.**

## Wofür ist das gut?
Tiefe Töne prallen von den Wänden ab, wodurch sie an manchen Stellen im Raum stärker und an anderen schwächer werden. Im Plan
können Sie Lautsprecher und Hörer verschieben und sehen sofort, wie sich die Kurve bewegt. Das erspart Ihnen unnötiges
Möbelrücken.

## Schritte
1. Drücken Sie auf der Seite [Werkzeuge](ui:nav.tools) auf [Messung öffnen](ui:meas.cardOpen) und wählen Sie oben die Seite
   [Raumplan](ui:meas.page.plan).
2. Geben Sie die [Abmessungen](ui:roomplan.sizes) des Raums ein: Breite, Tiefe, Höhe.
3. Ziehen Sie Lautsprecher und Hörer an ihre Plätze oder tippen Sie die Abstände in die Tabelle
   [Positionen (m)](ui:roomplan.places) ein.
4. Wählen Sie über der Kurve, ob der linke, der rechte oder beide Lautsprecher spielen.
5. Probieren Sie einen anderen Platz und vergleichen Sie die Kurve.

## Dachgeschoss, L-Form, Nische
Ist Ihr Raum kein Rechteck, wählen Sie oben [Beliebige Form · 3D](ui:shape.modeShape). Dieser Modus ist experimentell.

- **Form.** Ziehen Sie die Ecken in der [Draufsicht](ui:shape.viewPlan). Das + auf der gewählten Wand fügt eine Ecke hinzu,
  ein Doppelklick entfernt sie. Sie können auch mit einer L-Form starten.
- **Winkel und Bögen.** Wände können in jedem Winkel aufeinandertreffen: ziehen Sie die Ecke oder geben Sie den Winkel ein.
  [Gebogene Wand](ui:shape.arc) macht die Wand zum Bogen; Sie können den Radius einstellen und ob sie sich nach außen oder
  innen wölbt.
- **Dachschräge.** Wählen Sie eine Wand und haken Sie [Dachschräge über dieser Wand](ui:shape.slope) an. Sie legen fest, wie
  hoch die niedrige Seite und wie breit die Schräge ist. Jede Wand kann eine Schräge haben, auch mehrere.
- **3D.** Ziehen Sie, um den Raum zu drehen, scrollen Sie zum Zoomen. Lautsprecher, Hörer und Möbel lassen sich greifen und
  verschieben.
- **Genaue Position.** Auf der Karte [Positionen (m)](ui:roomplan.places) geben Sie ein, wie weit jeder Lautsprecher und der
  Hörer von den beiden nächsten Wänden und vom Boden entfernt sind. Die Wandnummern stehen in der Draufsicht. Die Pfeiltasten
  bewegen in 5-cm-Schritten, mit Umschalt in 1-cm-Schritten.
- **Durchgänge und Fenster.** Wählen Sie eine gerade Wand und fügen Sie einen [Durchgang](ui:shape.addDoor) oder ein
  [Fenster](ui:shape.window) hinzu. Durch einen Durchgang verlässt der Schall den Raum; den Raum dahinter kennt das Programm
  nicht.
- **Möbel und Materialien.** Sie können Größe und Farbe der Möbel sowie das Material der Flächen einstellen. Bei den tiefsten
  Tönen helfen Möbel wenig, daher geht die Basskurve weiterhin von einem leeren Raum aus.
- **Speichern.** Behalten Sie den fertigen Raum mit [In Datei speichern](ui:shape.save) und öffnen Sie ihn jederzeit wieder.

Die Grafikkarte übernimmt die Berechnung, wenn sie kann; sonst rechnet der Prozessor langsamer.

## Wo könnte Absorption helfen?
Wählen Sie neben 3D die Ansicht [Absorption](ui:shape.viewHeat). Das Programm schickt Millionen Schallstrahlen los und
berechnet, welcher Teil von Wänden, Decke oder Boden am meisten frühen reflektierten Schall zu Ihnen schickt. Das kann bis zu
einer halben Minute dauern.

Beim ersten Mal fragt es, wie warm der Raum ist: in warmer Luft bewegt sich Schall schneller. Sie können den Wert in °C, °F
oder Kelvin eingeben.

1. **Schauen Sie die Flecken an.** Ein röterer Fleck schickt mehr Schall an Ihren Sitzplatz. Die nummerierte Liste sortiert
   die Stellen nach Stärke. Die bewegten Linien zeigen den Weg des Schalls in Zeitlupe: blau ist
   [Direktschall](ui:shape.direct), gelb ist [Reflektierter Schall](ui:shape.reflected). Die Schaltfläche
   [Pause](ui:shape.pause) hält die Bewegung an.
2. **Wählen Sie eine Nummer,** und darunter sehen Sie, wie stark jedes Material den Schall von dort abschwächen könnte.
3. **Klicken Sie ein Material an,** und das Programm bringt es probeweise an: es berechnet die Flecken und die Nachhallzeit
   des Raums neu. Mit dem Regler [Vorher](ui:shape.before) – [Nachher](ui:shape.after) vergleichen Sie beides.
4. **Bauen Sie ein eigenes Paneel** unter [Eigenes Paneel](ui:shape.own): Material, Dicke, Luftspalt und Dichte. Ein dickeres
   Paneel und ein größerer Luftspalt können auch tiefere Töne erreichen.

Das Programm berechnet Stellen und Wirkung; was am Ende wohin kommt, entscheiden Sie. Unter etwa 250 Hz breitet sich Schall
nicht mehr wie ein Strahl aus; dort sind Basskurve und Raummessung Ihr Wegweiser. Die Materialwerte stammen aus Tabellen oder
Schätzungen, sodass ein gekauftes Paneel abweichen kann.

## Lautsprecher in den Ecken
Die Schaltfläche [Lautsprecher in die Ecken](ui:roomplan.corners) stellt beide Lautsprecher nahe an die vorderen Ecken. Eine
Ecke macht die tiefsten Töne meist stärker. Das kann gut sein, aber auch zu Dröhnen führen: prüfen Sie die Kurve, bevor Sie
umräumen.

## Eine Öffnung in der Wand
Hat eine Wand einen Durchgang ohne Tür oder fehlt ein Stück Wand, drücken Sie [Öffnung hinzufügen](ui:roomplan.openingAdd).
Geben Sie an, in welcher Wand sie liegt, wo sie beginnt und wie breit und hoch sie ist. Sie können sie auch im Plan
verschieben. Sie können höchstens zwei Öffnungen hinzufügen.

Das Programm rechnet so, als verlasse der Schall den Raum durch die Öffnung und komme nicht zurück. Hat nur eine Seitenwand
eine Öffnung, kann sich der Bass beider Lautsprecher unterscheiden; das lesen Sie unter der Anzeige
[Nicht symmetrisch](ui:roomplan.symOff).

## Wohin könnte ein Paneel?
Schalten Sie über dem Plan den Schalter [Panelpositionen](ui:roomplan.panels) ein. Das Programm berechnet, von welcher Stelle
der Wände, der Decke und des Bodens der Schall beider Lautsprecher zuerst zu Ihrem Platz reflektiert wird. Ein
Absorberpaneel könnte an diesen Stellen am meisten helfen, und auf dem Boden ein Teppich.

- **Farbe und Nummer.** Die Farbe des Streifens zeigt, wie stark der reflektierte Schall sein kann: stark, mittel oder
  schwach. Die Liste rechts sortiert die Stellen nach Stärke.
- **Das Paneel.** Unter dem Plan wählen Sie Material, Dicke und Luftspalt zur Wand. Die Kurve zeigt, wie viel von jedem Ton
  es schlucken könnte. Ein dickeres Paneel und ein Luftspalt können auch tiefere Töne erreichen.
- **Ziehen.** Sie können Sitzplatz und Lautsprecher auch hier verschieben, alles folgt sofort.
- **Zurück zu den Maßen.** Raumabmessungen, Öffnungen und Basskurve erscheinen wieder, wenn Sie den Schalter ausschalten.

Auch das ist eine Berechnung, keine Messung. Sie kennt weder Möbel noch Vorhänge noch die Ausrichtung der Lautsprecher. Sie
nutzt typische Materialwerte, nicht die Daten eines bestimmten Produkts, und unter etwa 120 Hz ist die Absorption nur eine
Schätzung. Bei den tiefsten Tönen hilft eine Bassfalle in der Ecke eher.

## Wenn Sie schon gemessen haben
Die gemessene Kurve wird über die berechnete gezeichnet. Das Programm passt ihren Pegel an die berechnete Kurve an;
vergleichen Sie also ihre Form, nicht ihre Höhe. Eine Telefonmessung wird nicht eingezeichnet, weil ein Telefon tiefe Töne
abschneiden kann.

## Warum weicht die Berechnung von der Messung ab?
Das Programm rechnet mit einem leeren Raum, dessen Wände überall gleich hart sind. Ihr Raum ist anders:

- **Möbel.** Ein Sofa, ein Bett und ein volles Bücherregal können ebenfalls etwas Bass schlucken. Das Programm nutzt für
  jeden Raum dieselbe Dämpfung, daher können Spitzen in Wirklichkeit höher oder flacher sein.
- **Türen, Fenster, leichte Wände.** Sie lassen einen Teil des Basses durch. Es macht auch einen Unterschied, ob die Tür bei
  der Messung offen war.
- **Schräge Wände, Nischen, Balken.** Sie reflektieren den Schall von anderswo, sodass eine Spitze auf einen anderen Ton
  wandern kann. Schräge Wände und Nischen können Sie im Modus [Beliebige Form · 3D](ui:shape.modeShape) eingeben.
- **Die Ausrichtung des Lautsprechers.** In der Berechnung strahlt der Lautsprecher in alle Richtungen gleich. Ein echter
  kommt dem bei den tiefsten Tönen nahe, weiter oben strahlt er aber immer mehr nach vorn, sodass dort zählt, wohin er zeigt.
  Das Programm kennt auch den Eigenklang Ihres Lautsprechers nicht.
- **Ungenaue Maße.** Schon zehn Zentimeter können Täler verschieben.

Liegen die Spitzen ungefähr bei denselben Tönen, beschreibt der Plan Ihren Raum gut. Wenn nicht, prüfen Sie Maße, Positionen
und Öffnungen. Widersprechen sich beide, vertrauen Sie der Messung.

## Wofür ist es nicht gedacht?
- **Es ist keine Messung.** Die Kurve ist [Berechnet, nicht gemessen](ui:roomplan.notMeasured). Daraus entsteht keine
  Korrektur.
- **Es sucht keinen Platz für Sie.** Es berechnet nur das, was Sie hinstellen.
- **Es deckt nur den Bass ab,** zwischen 20 und 300 Hz. Über Klangfarbe oder Stereobild sagt es nichts.
- **Die Basskurve kennt keine Möbel** und nicht den Klang Ihrer Lautsprecher. Die Absorptionsansicht kennt die Möbel, aber
  nicht die Ausrichtung der Lautsprecher.

## Häufige Fehler
- **Sie nehmen die Kurve als exakt.** Sie zeigt die Richtung, nicht die dB-Werte. Prüfen Sie Ihre Entscheidung mit einer
  Messung.
- **Beim Verschieben eines Lautsprechers bewegt sich der andere mit.** Dann ist
  [Beide Lautsprecher gespiegelt zusammen bewegen](ui:roomplan.mirror) angehakt. Entfernen Sie den Haken, um sie getrennt zu
  verschieben.
- **Der Hörer ist zu nah.** Die Berechnung braucht mindestens einen halben Meter Abstand zum Lautsprecher.
