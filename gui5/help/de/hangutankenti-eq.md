---
id: hangutankenti-eq
title: "EQ pro Weg"
lang: de
group: hangzas
order: 16
platforms: [linux, pi, macos]
keywords: [Frequenzweiche, Weg, EQ, Subwoofer, Band, Lautsprecher]
phrases: [eigener Klang für den Subwoofer, getrennte Einstellungen pro Treiber, Hochtöner eigener EQ]
related: [tobb-kimenet-keresztvalto, parametrikus-eq, preamp-tulvezerles]
checked: cad1727
source: 30cb2ac8c4f3
---

**Kurz gesagt:** Bei einer aktiven Frequenzweiche kann jeder Lautsprecher seinen eigenen kleinen Equalizer (EQ) bekommen.

## Wofür ist das gut?
Der gemeinsame EQ wirkt auf jeden Lautsprecher. Der EQ pro Weg wirkt nur auf den einen, für den Sie ihn einstellen. Ein
„Weg“ ist ein Band der Frequenzweiche: Tief, Mittel oder Hoch. So können Sie hier zum Beispiel einen dröhnenden Subwoofer
bändigen.

## Wann sollten Sie es nutzen?
Wenn [Aktive Frequenzweiche](ui:mo.modeXover) bereits läuft und nur ein einzelner Lautsprecher seltsam klingt.

## Was brauchen Sie?
Linux, Raspberry Pi oder macOS mit mehreren Ausgängen. Siehe Mehrere Ausgänge und Frequenzweiche.

## Schritte
1. Stellen Sie im Modul [Ausgänge](ui:mo.tab) unter [Modus](ui:mo.mode) die Option
   [Aktive Frequenzweiche](ui:mo.modeXover) ein.
2. Drücken Sie beim gewünschten Ausgang auf [EQ](ui:way.editBtn).
3. Drücken Sie [+ Band hinzufügen](ui:way.addBand).
4. Wählen Sie einen Typ: [Glocke (Bell)](ui:way.typeBell) für einen schmaleren Bereich,
   [Tiefpass-Kuhschwanz (Low shelf)](ui:way.typeLowShelf) für den Bass,
   [Höhen-Kuhschwanz (High shelf)](ui:way.typeHighShelf) für die Höhen.
5. Stellen Sie Frequenz (Tonhöhe), Verstärkung (Lautstärke, dB) und Q (wie breit die Änderung ist) ein.
6. Vergleichen Sie mit dem Schalter [Aktiv (A/B)](ui:way.enable).
7. Zum Neustarten: [Zurücksetzen](ui:way.reset).

## Was werden Sie hören?
Nur der Klang dieses einen Lautsprechers ändert sich. Die Grafik zeigt die Kurven [Aktueller Weg](ui:way.legendWay) und
[Gesamtsumme](ui:way.legendSum).

## Häufige Fehler
- **Alles hier statt im gemeinsamen EQ einstellen.** Was den gesamten Klang betrifft, gehört in den gemeinsamen EQ.
- **Stark anheben.** Bei ausgeschaltetem Limiter (der Limiter fängt zu laute Spitzen ab) kann der Ausgang verzerren. Senken
  Sie lieber ab.

## Grenzen
- Höchstens 10 Bänder pro Weg, mit Anhebung bis +6 dB.
- Frequenz 20–20000 Hz, Verstärkung −18 bis +6 dB, Q 0,3–10.
- Änderungen wirken sofort; es gibt keine eigene Anwenden-Taste.
- Im Modus unabhängige Zonen ist dieser EQ ausgeblendet, die Einstellung bleibt aber erhalten.
