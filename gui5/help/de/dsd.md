---
id: dsd
title: "DSD-Dateien abspielen"
lang: de
group: beallitasok
order: 3
platforms: [linux, pi, windows, macos]
keywords: [DSD, DoP, DSF, DFF, SACD, DAC]
phrases: [DSD Datei spielt nicht, SACD Image abspielen, DAC zeigt kein DSD]
related: [kizarolagos-mod-asio, felmintavetelezes, zenelejatszas]
checked: 15b7bf5
source: c9c898682624
---

**Kurz gesagt:** DSD-Dateien spielen ohne Einrichtung; unterstützt Ihr DAC DSD, kann er sie auch ohne Umwandlung empfangen.

## Wofür ist das gut?
**DSD** ist ein Audioformat, das sich vom üblichen (**PCM**) unterscheidet. Auch die Super Audio CD nutzt es. Standardmäßig
wandelt das Programm es in PCM um, sodass es auf jedem Gerät läuft und der EQ darauf wirkt.

## Wann sollten Sie es nutzen?
Nutzen Sie die direkte, sogenannte native Wiedergabe, wenn Sie DSD-Dateien (.dsf oder .dff) haben und die Beschreibung Ihres
DAC DSD erwähnt.

## Schritte
1. Schalten Sie auf dem Reiter [Einstellungen](ui:nav.settings) → [Player](ui:dev.tabPlayer) den Exklusivmodus ein. Unter
   Windows funktioniert auch ASIO.
2. **Drehen Sie die Lautstärke** am Verstärker herunter.
3. Schalten Sie [Natives DSD (DoP)](ui:ao.dsdDop) ein (unter [Weitere Einstellungen](ui:set.more)) und lesen Sie die Warnung.
4. Starten Sie eine DSD-Datei. Wenn Sie Musik hören, ist alles in Ordnung.
5. Hören Sie lautes Rauschen, stoppen Sie sofort und schalten Sie die Option aus. Der DAC kennt dieses Format nicht.

## Was werden Sie hören?
Zwischen beiden Wegen werden Sie wahrscheinlich keinen Unterschied hören. Auf der Anzeige des DAC erscheint aber eventuell
DSD.

## Häufige Fehler
- **Der EQ hat keine Wirkung.** Bei nativem DSD werden der EQ und alle Module übersprungen. Wenn Sie den EQ nutzen möchten,
  schalten Sie diese Option aus.
- **Die Lautstärke hat keine Wirkung.** Nutzen Sie stattdessen die Lautstärke des DAC oder des Verstärkers.
- **Der Schalter ist ausgegraut.** Er funktioniert nur im Exklusivmodus oder mit ASIO.

## Grenzen
- Unter macOS wird DSD immer in PCM umgewandelt; native Wiedergabe gibt es dort nicht.
- Die größte Variante, DSD1024, wird in PCM umgewandelt abgespielt.
- Nimmt der DAC die Rate der Datei nicht an, wandelt das Programm in PCM um und zeigt den Grund an.
