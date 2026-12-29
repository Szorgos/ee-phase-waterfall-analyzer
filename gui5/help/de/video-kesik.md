---
id: video-kesik
title: "Der Ton hinkt hinter dem Video her"
lang: de
group: kezdo
order: 7
platforms: [linux, pi, windows, macos]
keywords: [Verzögerung, Latenz, Video, Synchron, Lippensynchron, Browser]
phrases: [Video nicht synchron, Ton kommt später als das Bild, Lippen passen nicht, Verzögerung in Spielen, Audio Latenz]
related: [torz-vagy-recseg, mashogy-szol]
checked: 15b7bf5
source: fc4191ec5dc8
---

**Kurz gesagt:** Genauere Klangverarbeitung braucht Zeit. Schalten Sie zum Videoschauen auf geringe Latenz um.

## Warum passiert das?
Manche Einstellungen schauen im Ton „voraus“, um genauer arbeiten zu können. Dafür müssen sie kurz warten. Bei Musik spielt
das keine Rolle, weil nichts hinterherhinken kann. Bei Videos kann der Ton jedoch hinter den Lippen zurückbleiben.

## Wann sollten Sie das lesen?
Wenn der Ton in Filmen, Spielen oder Gesprächen später kommt als das Bild.

## Schritte
1. Öffnen Sie den Reiter [Werkzeuge](ui:nav.tools) und drücken Sie neben [Klangqualität](ui:sq.title) auf
   [Öffnen](ui:sq.openBtn).
2. **Unter Windows und macOS:** In der Zeile [Live-Latenzbegrenzung](ui:sq.cap.title) schaltet der Modus
   [Automatisch](ui:sq.cap.mode.auto) bei Browsern und bekannten Videoplayern von selbst auf geringe Latenz um. Für andere
   Programme wählen Sie [Immer kurz](ui:sq.cap.mode.short).
3. **Unter Linux und Raspberry Pi:** Kommt der Ton im Browser zu spät, wählen Sie „Immer kurz“.
4. Prüfen Sie weiter unten unter [Latenz](ui:sq.latencySection) den Wert von [Live-Pfad](ui:sq.liveMs). Er zeigt, wie stark
   der Ton anderer Programme verzögert ist. **ms** sind Tausendstelsekunden.
5. Starten Sie das Video neu und achten Sie auf ein sprechendes Gesicht.

Zum Musikhören können Sie hier jederzeit zurückschalten.

## Was werden Sie hören?
Der Ton rückt näher ans Bild. Währenddessen arbeiten kürzere Filter statt der langen, linearphasigen. Sie formen den Klang
genauso, ihr Zeitverhalten unterscheidet sich aber, sodass sich der Klang leicht ändern kann. Beim Umschalten kann der Ton
kurz leiser werden.

## Häufige Fehler
- **Sie hören Musik im Browser (Windows, macOS).** Das Programm erkennt nicht, ob Video oder Musik läuft. Drücken Sie unter
  der Zeile „Live-Latenzbegrenzung“ neben dem Browser auf die entsprechende Option für Musik. Die Wahl wird gemerkt.
- **Unter Linux im Browser auf Automatisch verlassen.** Dort erkennt es nur bekannte Videoplayer.
- **Sie nutzen Bluetooth-Kopfhörer.** Bluetooth hat eine eigene Verzögerung. Probieren Sie ein Kabel; passt es dort, liegt
  es nicht am Programm.
- **Der Puffer ist groß.** Der **Puffer** ist eine kleine Tonreserve, die der Computer vorab vorbereitet. Stellen Sie unter
  Linux und macOS auf dem Reiter [Einstellungen](ui:nav.settings) → [Audioausgabe](ui:dev.tabOutput) die
  [Puffergröße](ui:ao.buffer) auf [Automatisch](ui:ao.auto).

## Grenzen
- Kein Klangprozessor arbeitet völlig ohne Verzögerung, aber wenige Tausendstelsekunden sind nicht wahrnehmbar.
- Etwa 10 Sekunden nach dem Video, in einem ruhigen Moment, kehrt Ihre gewählte Qualität zurück.
- Der Modus „Gesamter Ton“ hat wegen des virtuellen Kabels eine eigene Verzögerung. Ein Unterschied kann dort auch mit
  kurzen Filtern bleiben.
- Unter macOS braucht das Erkennen der Tonquelle mindestens Version 14.2.
