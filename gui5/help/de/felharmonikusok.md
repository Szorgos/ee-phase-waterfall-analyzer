---
id: felharmonikusok
title: "Obertöne: farbigerer Klang durch Harmonische"
lang: de
group: hangzas
order: 11
platforms: [linux, pi, windows, macos]
keywords: [Harmonische, Obertöne, Wärme, Röhrenmodell, Band, gerade, ungerade]
phrases: [ich möchte einen wärmeren Klang, was sind gerade Obertöne, Röhrenverstärker Modell, der Klang ist zu steril]
related: [bass-enhancer, eredeti-feldolgozott, limiter]
checked: 8fa287e5
source: 34253b6e3e14
---
**Kurz gesagt:** Fügt der Musik leise Obertöne hinzu, getrennt nach Bändern einstellbar. Das ist Geschmackssache, keine
Korrektur.

## Wofür ist das gut?
Jeder Ton hat Obertöne: das Zwei-, Drei-, Vier- und Fünffache seiner Frequenz. Sie geben dem Klang seine Farbe. Das Modul
fügt etwas davon hinzu. **Gerade** Obertöne fügen sich sanft ein, **ungerade** treten deutlicher hervor.

## Schritte
1. Öffnen Sie die Seite [Klang](ui:view.sound) und wählen Sie das Modul [Obertöne](ui:mod.harmonics).
2. Wählen Sie eine Stimmung. Damit schaltet sich das Modul zugleich ein.
3. Stellen Sie den Regler [Wie viel?](ui:harm.amount) ein oder tippen Sie die Zahl daneben ein. Ein Doppelklick setzt ihn
   auf 100 % zurück.
4. Wechseln Sie zwischen [Verarbeitet](ui:ab.processed) und [Original](ui:ab.original).

## Weitere Einstellungen
- **Bänder:** Tiefen, Mitten und Höhen werden getrennt eingestellt. Die Grenzen können Sie im Bild verschieben. Ein
  Doppelklick auf den Regler eines Bands setzt ihn auf den Wert der gewählten Stimmung zurück.
- [Nur dieses Band](ui:harm.solo) – die Musik bleibt vollständig; nur die Wirkung der anderen Bänder verstummt.
- [Bei gleicher Lautstärke](ui:harm.match) – lassen Sie es eingeschaltet, sonst wirkt das Lautere besser.
- [Wächst mit Pegel](ui:harm.dynLoud) – leise Stellen bleiben sauber, laute bekommen mehr Farbe.

## Röhrenmodell
Ein berechnetes Modell zweier Röhrenschaltungen, nicht der Klang eines bestimmten Verstärkers. [Eintakt](ui:harm.single)
erzeugt vor allem den 2. Oberton, [Gegentakt](ui:harm.pp) vor allem den 3. Berechnet wird eine Endstufe ohne Gegenkopplung.
Die meisten echten Gegentaktverstärker nutzen Gegenkopplung und verzerren daher weniger. Bei langen lauten Stellen
komprimiert die Gegentaktstufe leicht, wie es der sich selbst anpassende Arbeitspunkt von Röhren tut. Bei realistischen
Einstellungen ist die Wirkung dezent, oft kaum hörbar.

Die Balken sind Werte des Modells beim aktuellen Signalpegel, keine an der Musik gemessene Verzerrung.

[Lautsprecher-Rückwirkung](ui:harm.load) zeigt, was der Ausgangswiderstand eines Röhrenverstärkers an einem
durchschnittlichen Zweiwege-Lautsprecher bewirken würde. Lassen Sie es bei einem echten Röhrenverstärker, bei Raumkorrektur
oder Kopfhörern aus.

## Häufige Fehler
- **Verwaschener, rauer Klang.** Zu viel eingestellt. Bei vielen Instrumenten reicht weniger.
- **Es verzerrt an lauten Stellen.** Schalten Sie das Modul [Limiter](ui:mod.limiter) ein.
- **Ich höre kaum einen Unterschied.** Bei einer sanften Stimmung oder realistischer Röhreneinstellung ist das normal.

## Grenzen
- Das ist absichtliche Klangfärbung: Es wird etwas hinzugefügt, das nicht auf der Aufnahme ist.
- Das Bild der Stimmungen ist berechnet und zeigt den hinzugefügten Anteil vergrößert.
- Das Röhrenmodell enthält keinen Ausgangsübertrager, kein Netzteil und keine Treiberstufe.
- Über 384 kHz läuft es nicht.
