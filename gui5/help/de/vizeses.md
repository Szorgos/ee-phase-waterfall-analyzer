---
id: vizeses
title: "3D-Wasserfall: ein Bild der Musik"
lang: de
group: hangzas
order: 19
platforms: [linux, pi, windows, macos]
keywords: [Wasserfall, Spektrum, 3D, Visualisierung, Grafikkarte]
phrases: [dreidimensionale Ansicht, bewegtes Bild der Musik, bunte Berge]
related: [grafikon-kezelese, analog-nezet, torz-vagy-recseg, meres-vizeses]
checked: 15b7bf5
source: f37460bed102
---

**Kurz gesagt:** Zeigt live, welche tiefen und hohen Töne gerade spielen und was in den letzten Sekunden passiert ist.

## Was zeigt er?
Die Töne laufen von tief links nach hoch rechts. Je höher ein Gipfel, desto lauter ist die Musik dort. Die Reihen des Bildes
zeigen einen Augenblick der Musik nach dem anderen. Mit der Fluss-Taste über dem Bild wählen Sie, ob das Neueste vorn oder
hinten erscheint.

## Wann sollten Sie es nutzen?
- Um zu sehen, was spielt: wo der Bass liegt, wo die Stimme ist, wie hoch die Höhen reichen.
- Wenn Sie einfach ein schönes bewegtes Bild zu Ihrer Musik möchten.

Den Klang verändert es nicht.

## Schritte
1. Öffnen Sie die Seite [Klang](ui:view.sound) und wählen Sie oben die Ansicht [3D-Wasserfall](ui:ui5.stageWaterfall).
2. Starten Sie Musik.
3. Wählen Sie eine Qualitätsstufe. [1 · 2D](ui:wf.lv1) ist ein einfaches, flaches Bild; [4 · 3D Feinste Qualität](ui:wf.lv4)
   ist am detailreichsten.
4. Ändern Sie das Aussehen mit der Schaltfläche [Einstellungen](ui:nav.settings) über dem Bild:
   - [Zeit:](ui:strip.time) – wie weit zurück es zeigt;
   - [Abblenden:](ui:strip.fade) – wie stark das Bild verblasst;
   - Blickpunkt – schräg von vorn, von der Seite oder von oben.

Zum Ausschalten nutzen Sie die Schaltfläche [Visualisierung: EIN](ui:wf.on).

## Worauf Sie achten können
- **Hohe Gipfel links, die langsam abfallen:** starker Bass oder Bass, der lange nachdröhnt.
- **Das Bild bricht an einer Stelle plötzlich ab:** die Aufnahme ist dort abgeschnitten. Häufig bei komprimierter Musik und
  Radio.
- **Eine durchgehende dünne Linie, auch in Stille:** ein Brummen, oft bei 50 Hz aus dem Stromnetz.

## Was werden Sie hören?
Nichts. Es ist nur ein Bild.

## Häufige Fehler
- **Das Bild steht still.** Es läuft keine Musik oder die Engine läuft nicht. Prüfen Sie den Status oben rechts.
- **Es ruckelt oder der Computer wird heiß.** Wählen Sie [2 · 3D Stromsparend](ui:wf.lv2) oder [1 · 2D](ui:wf.lv1).
- **Nur 2D ist wählbar.** Ihr Computer oder sein Grafiktreiber kann die 3D-Ansicht nicht darstellen. Auf den Klang hat das
  keinen Einfluss.

## Grenzen
- Es zeigt nicht den Klang Ihres Raums, sondern nur das, was das Programm verlässt. Dafür brauchen Sie eine Raummessung.
- Es dient zur Orientierung, nicht zur genauen Messung.
