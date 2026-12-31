---
id: kompresszor
title: "Kompressor: weniger Unterschied zwischen leisen und lauten Stellen"
lang: de
group: hangzas
order: 12
platforms: [linux, pi, windows, macos]
keywords: [Kompressor, Dynamik, leise Dialoge, laute Explosion, Filmabend, Hintergrundmusik, laute Umgebung]
phrases: [ich verstehe die Dialoge im Film nicht, die Explosionen sind zu laut, abends leise Film schauen, ich höre die leisen Stellen nicht]
related: [autogain, limiter, eredeti-feldolgozott]
checked: be48442d
source: 484e97921e76
---
**Kurz gesagt:** Hebt leise Stellen an und dämpft laute. Gedacht für Filmabende und Hintergrundmusik. Zum Musikhören lassen
Sie ihn besser aus, denn Dynamik gehört zur Musik.

## Wofür ist das gut?
Sie schauen abends leise einen Film: Dialoge sind kaum zu verstehen, aber die Explosion ist viel zu laut. Das Modul folgt dem
Durchschnitt der Aufnahme selbst, verhält sich also bei einem leisen Film ähnlich wie bei einer lauten Aufnahme.

## Nach einer langen leisen Szene
Dauert eine leise Stelle lange, passt sich das Modul allmählich daran an. Kehrt die frühere Lautstärke zurück, ist der Ton
in etwa anderthalb Sekunden wieder wie gewohnt. Kurze Pausen im Dialog bringen es nicht aus dem Tritt. Dasselbe gilt für
den Schalter [Nachtmodus](ui:video.night) beim Film.

## Schritte
1. Öffnen Sie die Seite [Klang](ui:view.sound) und wählen Sie das Modul [Kompressor](ui:mod.compressor).
2. Wählen Sie einen Modus: [Filmabend](ui:comp.p.night), [Hintergrundmusik](ui:comp.p.background) oder
   [Laute Umgebung](ui:comp.p.noisy). Damit schaltet sich das Modul zugleich ein.
3. Stellen Sie den Regler [Wie gleichmäßig soll es sein?](ui:comp.amount) ein oder tippen Sie die Zahl daneben ein. Ein
   Doppelklick setzt ihn auf den Wert des gewählten Modus zurück.
4. Erscheint unter dem Bild eine Warnung, schalten Sie das Modul [Limiter](ui:mod.limiter) ein.

## Das Bild
Die Lautheit der letzten 20 Sekunden. Die blasse Linie ist das Original, die dicke ist ausgeglichen. Gestreifte Flächen
werden angehoben, gepunktete abgesenkt. Die gestrichelte Linie ist der Durchschnitt der Aufnahme.

## Weitere Einstellungen
- [Bänder](ui:comp.bands) – als Ganzes oder in 3–4 Bänder geteilt. Mit mehreren Bändern zieht der Bass die Sprache nicht mit
  hoch und runter.
- [Tempo](ui:comp.attack) und [Rückkehr](ui:comp.release) – wie schnell er absenkt und wie schnell er zurückkehrt.
- [Größte Anhebung](ui:comp.maxUp) – leise Stellen werden nie stärker als um diesen Wert angehoben.
- [Rauschgrenze](ui:comp.floor) – so weit unter dem Durchschnitt hebt er nicht mehr an, damit Rauschen nicht verstärkt wird.
- [Bei gleicher Lautstärke](ui:harm.match) – wirkt nur beim Vergleich: das Original spielt mit derselben mittleren Lautheit.

## Häufige Probleme
- **Der Klang atmet oder pumpt.** Verringern Sie die Stärke oder wählen Sie eine längere Rückkehr.
- **Am Anfang sucht er noch den Pegel.** Bei einer neuen Aufnahme misst er den Durchschnitt in den ersten Sekunden.
- **Das Rauschen der Aufnahme wird lauter.** Erhöhen Sie die Rauschgrenze.

## Grenzen
- Bei falscher Einstellung wirkt Musik leblos.
- Solange er eingeschaltet ist, ist die Wiedergabe nicht bitgenau.
- Über 384 kHz läuft er nicht.
