---
id: felmintavetelezes
title: "Upsampling (Hochrechnen der Abtastrate)"
lang: de
group: beallitasok
order: 4
platforms: [linux, pi, windows, macos]
keywords: [Upsampling, Abtastrate, Filter, 96 kHz, DAC]
phrases: [höhere Auflösung, 96 statt 44100, Musik hochrechnen, Hi-Res Ton, Upsampling]
related: [hangeszkoz-puffer, terhelesjelzo, most-szol-jelut]
checked: cad1727
source: bbf411c11e71
---

**Kurz gesagt:** Wandelt die Musik vor der Wiedergabe in eine höhere Abtastrate um. Bei einer Neuinstallation ist es
eingeschaltet. Neue Details fügt es nicht hinzu, und Sie können es jederzeit ausschalten.

## Wofür ist das gut?
DACs führen diese Umwandlung selbst durch, mit einem einfacheren Filter. Hier erledigt der Computer dasselbe genauer.
Sinnvoll kann das vor allem bei älteren DACs und Musik mit 44,1 kHz sein.

## Wann sollten Sie es nutzen?
Lassen Sie es eingeschaltet, wenn Ihr Computer es gut schafft. Wenn die Datei unverändert abgespielt werden soll, schalten
Sie es aus.

## Schritte
1. Öffnen Sie den Reiter [Einstellungen](ui:nav.settings) → [Abtastrate](ui:dev.tabRate).
2. Schauen Sie in der Liste [Regel](ui:ups.rule), was gewählt ist. Bei einer Neuinstallation ist es
   [Synchron: höchste Rate des DAC aus derselben Familie (empfohlen)](ui:ups.ruleSync). Es arbeitet mit ganzzahligen
   Vielfachen, zum Beispiel 44,1 → 88,2 kHz.
3. Lassen Sie die übrigen Werte auf den Standardwerten.
4. Starten Sie einen Titel und schauen Sie unter [Signalweg](ui:ups.chainTitle): dort steht, was woraus wurde.
5. Wenn Sie es nicht brauchen, wählen Sie [Aus](ui:ups.ruleOff).

Für den Ton des Browsers und anderer Programme nutzen Sie den Schalter [Gesamter Ton (auch Systemaudio)](ui:ups.systemAudio).

## Was werden Sie hören?
Mit einem modernen DAC wahrscheinlich nichts. Wenn Sie einen Unterschied hören, ist er sehr fein, in den höchsten Tönen.

## Häufige Fehler
- **Sie erwarten, dass die Datei zu Hi-Res wird.** Es fügt nichts hinzu, was nicht auf der Aufnahme ist.
- **Ihr Computer ist langsam und der Ton stockt.** Wählen Sie ein niedrigeres Ziel oder schalten Sie es aus. Die doppelte
  Rate reicht schon aus.
- **Der Ton hinkt hinter einem Video her.** [Gesamter Ton (auch Systemaudio)](ui:ups.systemAudio) fügt etwa 100–1100 ms
  Verzögerung hinzu. Schalten Sie es für Videos aus.
- **Der DAC zeigt noch die ursprüngliche Rate.** Das System rechnet zurück. Nutzen Sie den Exklusivmodus oder unter Linux
  [Der Quelle folgen](ui:ao.rateFollow).

## Grenzen
- DSD-Dateien und Dateien über 192 kHz werden nicht umgewandelt.
- Unter Windows braucht [Gesamter Ton (auch Systemaudio)](ui:ups.systemAudio) zusätzlich ein separates virtuelles
  Audiokabel (ein Programm, das wie eine Soundkarte aussieht). Der Installer kann es auf Wunsch herunterladen und
  installieren (etwa 1,3 MB, Programm eines anderen Herstellers); es erscheint nach einem Neustart. Beim Deinstallieren von
  Aqulify wird es nicht entfernt. Beim Einschalten stellt Aqulify es selbst als Windows-Ausgang ein und stellt beim
  Ausschalten den vorherigen wieder her.
- Über 384 kHz haben der EQ und die anderen Module keine Wirkung mehr.
