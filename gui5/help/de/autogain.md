---
id: autogain
title: "Autogain: gleichmäßige Lautstärke"
lang: de
group: hangzas
order: 12
platforms: [linux, pi, windows, macos]
keywords: [Lautstärke, Ausgleich, LUFS, Film, Werbung, ReplayGain]
phrases: [Lautstärke schwankt stark, Werbung viel zu laut, alles gleich laut machen, Dialoge zu leise Explosionen zu laut]
related: [loudness, limiter, preamp-tulvezerles]
checked: 15b7bf5
source: f50d833245c7
---

**Kurz gesagt:** Leise Stellen werden langsam lauter und laute Stellen langsam leiser gemacht, damit Sie nicht ständig zur
Lautstärke greifen müssen.

## Wofür ist das gut?
Ein Titel ist kaum zu hören, der nächste brüllt los. Autogain prüft laufend, wie laut der Ton wirkt, und führt ihn zu einem
von Ihnen gewählten Wert. Das geschieht langsam, sodass man keinen Sprung hört.

## Wann sollten Sie es nutzen?
- Bei gemischten Wiedergabelisten, Radio und Videos.
- Bei Hintergrundmusik, wenn Sie sich nicht um die Lautstärke kümmern wollen.

**Schalten Sie es bei klassischer Musik und ganzen Alben aus.** Dort gehört der Unterschied zwischen leise und laut zur
Musik.

## Schritte
1. Öffnen Sie die Seite [Klang](ui:view.sound), wählen Sie das Modul [Autogain](ui:mod.autogain) und schalten Sie es ein.
2. Der Standardwert von [Ziel-Lautheit](ui:agc.target) ist −18; das kann ein guter Anfang sein. Die Einheit ist **LUFS**:
   Sie zeigt, wie laut etwas für das Ohr wirkt. Ein Wert näher an Null ist lauter.
3. [Maximale Korrektur](ui:agc.maxGain) legt fest, wie stark das Programm den Pegel höchstens ändern darf. Standard ist 6 dB.
4. Spielen Sie erst einen leisen und dann einen lauten Titel. Ist der Unterschied noch groß, erhöhen Sie die maximale
   Korrektur.

## Was werden Sie hören?
Die Lautstärke der Titel nähert sich einander an. Die Änderung dauert einige Sekunden; sie passiert nicht sofort.

## Häufige Fehler
- **In leisen Stellen wird Rauschen lauter.** Das Programm hebt auch leise Stellen an. Verringern Sie die maximale Korrektur.
- **Alles wurde leiser.** Die meiste moderne Musik ist lauter als das Ziel, deshalb regelt das Programm sie herunter. Drehen
  Sie die Lautstärke höher.
- **Für plötzliche Werbung zu langsam.** Dafür ist es nicht gedacht: Es ändert den Pegel um etwa 1 dB pro Sekunde.

## Grenzen
- Vollständige Stille wird nicht verstärkt.
- Für eigene Musik kann [ReplayGain](ui:ao.replayGain) besser sein; es befindet sich unter [Einstellungen](ui:nav.settings) →
  [Player](ui:dev.tabPlayer). Es setzt den Pegel einmal pro Titel oder Album und verändert ihn während des Titels nicht.
  Nutzen Sie nicht beides gleichzeitig.
