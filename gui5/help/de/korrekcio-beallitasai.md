---
id: korrekcio-beallitasai
title: "Korrektureinstellungen"
lang: de
group: meres
order: 3
platforms: [linux, pi, windows, macos]
keywords: [Korrektur, Zielkurve, Bass, Höhen, Headroom, A/B]
phrases: [zu viel oder zu wenig Korrektur, Einstellungen der Raumkorrektur, wie viel Bass behalten]
related: [eredmeny-oldal, elso-szobameres, ellenorzo-meres, profil-mentese, preamp-tulvezerles]
checked: 8362dfa
source: b9dd38186db1
---

**Kurz gesagt:** Nach dem Messen legen Sie hier fest, wie die Korrektur aussehen soll, bevor Sie sie anwenden.

## Wofür ist das gut?
Die Messung zeigt, was der Raum tut. Mit den Einstellungen sagen Sie, wie es klingen soll, und das Programm berechnet dafür
Korrekturfilter (EQ- oder Equalizer-Bänder). Das ist der Abschnitt [Raumkorrektur (EQ)](ui:meas.eqTitle) in der
Seitenleiste.

## Wann sollten Sie es nutzen?
Nach einer Messung, wenn der Vorschlag zu dick, zu dünn klingt oder Ihnen nicht gefällt.

## Schritte
1. Wenn Sie beide Kanäle gemessen haben, stellen Sie [Korrekturmodus:](ui:rw.modeLabel) auf
   [Pro Kanal (empfohlen)](ui:rw.modeSplit) oder [Gemeinsame Korrektur](ui:rw.modeCommon).
2. Formen Sie die Zielkurve (den gewünschten Klang) mit den Reglern [Bass](ui:rw.bass) und [Höhen](ui:rw.treble).
3. [Aussteuerungsreserve (Headroom)](ui:rw.headroom) ist der Spielraum, den das Programm für Anhebungen lässt.
4. In der Liste [Vorgeschlagene Filter](ui:rw.filtersTitle) können Sie Bänder einzeln ein- und ausschalten.
5. Drücken Sie [Korrektur anwenden](ui:room.applyBtn); diese Taste steht auch auf der Karte [Anhören](ui:res.listen.title).
6. Vergleichen Sie auf der Seite [Ergebnis](ui:meas.page.result) mit den Schaltflächen [Original](ui:res.listen.original)
   und [Korrigiert](ui:res.listen.corrected). Wenn es Ihnen nicht gefällt: [Rückgängig](ui:room.undoBtn).
7. Wenn es gut passt: [Als Profil speichern](ui:room.saveProfileBtn).

Unter [Erweiterte Details ▼](ui:rw.advancedToggle) können Sie auch eine andere Zielkurve, Glättung und Übergangsfrequenz
(die Grenze zwischen Bass und Höhen) wählen.

## Was werden Sie hören?
Weniger Dröhnen und gleichmäßigeren Bass. Unter [Anhören](ui:res.listen.title) können Sie den Unterschied direkt hören.

## Häufige Fehler
- **Ihre eigenen EQ-Bänder verschwinden.** Das Anwenden ersetzt sie; speichern Sie sie vorher in einem Profil.
- **Die Schalter wirken nicht sofort.** Sie gelten erst nach „Korrektur anwenden“.
- **Ein Lautsprecher ist lauter.** Das Programm weist darauf hin, korrigiert es aber nicht; nutzen Sie die Balance.

## Grenzen
- Aus einer mit einem Telefonmikrofon gemessenen Reihe wird keine Korrektur erstellt.
- Das Programm senkt vor allem Spitzen unter 500 Hz ab. Insgesamt hebt es höchstens um 3 dB an.
- Bei der Zielkurve [Klang bewahren (nur Raumprobleme) – auch mit einfachem Mikrofon](ui:rw.targetPreserve) lassen sich Bass, Höhen und Übergang nicht
  ändern.
- Wenn die Korrektur eine Preamp-Absenkung (Leiserstellen des gesamten Tons) braucht, schaltet das Programm auch den Limiter
  ein, um Verzerrungen zu vermeiden.
- Der Vorschlag [Subsonic-Filter](ui:subrec.title) schaltet sich nie von selbst ein.
