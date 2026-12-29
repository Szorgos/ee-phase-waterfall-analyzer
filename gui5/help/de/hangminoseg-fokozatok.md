---
id: hangminoseg-fokozatok
title: "Klangqualitätsstufen"
lang: de
group: hangzas
order: 17
platforms: [linux, pi, windows, macos]
keywords: [Qualität, Stufe, Latenz, Prozessorlast, Video, Live-Begrenzung]
phrases: [beste Qualität, welche Qualitätsstufe soll ich wählen, besserer Klang oder weniger Verzögerung]
related: [video-kesik, terhelesjelzo, parametrikus-eq]
checked: cad1727
source: 2ecb46aa9222
---

**Kurz gesagt:** Eine Schaltfläche entscheidet, was wichtiger ist: geringe Verzögerung oder genauere Berechnung.

## Wofür ist das gut?
EQ, Limiter und einige andere Module können mit unterschiedlicher Genauigkeit rechnen. Die Stufe stellt sie gemeinsam ein.
Sie ändert keine Pegel, Kurven oder welche Module eingeschaltet sind (außer Beste, siehe unten).

## Wann sollten Sie es nutzen?
- [Geringe Last](ui:sq.tierLow): für Videos, Gespräche und schwache Computer.
- [Ausgewogen](ui:sq.tierBalanced): für den Alltag, mit längeren Filtern.
- [Beste](ui:sq.tierBest): zum Musikhören, wenn Ihr Computer es gut schafft.

## Schritte
1. Drücken Sie auf dem Reiter [Werkzeuge](ui:nav.tools) neben [Klangqualität](ui:sq.title) auf [Öffnen](ui:sq.openBtn).
2. Wählen Sie in der Zeile [Stufe](ui:sq.tierLabel) die passende aus.
3. Schauen Sie sich den Abschnitt [Latenz](ui:sq.latencySection) an.
4. Wenn es nicht passt: [Zur vorherigen Stufe](ui:sq.undoBtn).

Hier wird auch [Live-Latenzbegrenzung](ui:sq.cap.title) eingestellt. Sie begrenzt die Verzögerung für den Ton anderer
Programme. Im Modus [Automatisch](ui:sq.cap.mode.auto) ist sie bei bekannten Videoplayern kurz und bei Musik lang. Unter
Windows und macOS ist sie auch für Browser kurz. Unter Linux wird der Browser nicht erkannt: wählen Sie dort für Videos
[Immer kurz](ui:sq.cap.mode.short). Bei geringer Latenz arbeiten kürzere Filter statt der linearphasigen, sodass sich der
Klang leicht ändern kann.

## Was werden Sie hören?
Auf den meisten Computern und bei der meisten Musik ist der Unterschied gering. Die Verzögerung der höheren Stufe zeigt sich
bei Videos: Lippen und Ton können auseinanderlaufen.

## Häufige Fehler
- **Stufe Beste bei Videos.** Wählen Sie eine niedrigere Stufe oder Immer kurz.
- **Die Anzeige [Benutzerdefiniert](ui:sq.badgeCustom).** Sie bedeutet, dass Sie auch ein Modul von Hand geändert haben. Die
  Wahl einer Stufe überschreibt das.

## Grenzen
- Beste schaltet das Modul Kanäle nur ein, wenn dort kein Pegel, keine Polarität und keine Verzögerung eingestellt ist. Es
  fügt dann rauschgeformtes Dither am Ausgang hinzu (sehr leises Rauschen, das Rundungsfehler glättet).
- Beim Upsampling stellt die Stufe nur die Filterqualität ein, nicht die Zielrate.
- Unter Windows und macOS erkennt das Programm nicht, ob im Browser Musik oder Video läuft. Sie können ihn dort auf Musik
  stellen.
