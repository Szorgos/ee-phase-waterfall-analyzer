---
id: stereo-tools
title: "Stereo Tools: das Stereobild anpassen"
lang: de
group: hangzas
order: 9
platforms: [linux, pi, windows, macos]
keywords: [Stereo, Breite, Balance, Mono, Mitte, Seite]
phrases: [breiterer Klang, Balance, Gesang entfernen, Raumklang Effekt]
related: [crossfeed, csatornak-dither, mono-melyvagas]
checked: 15b7bf5
source: 464e290018e8
---

**Kurz gesagt:** Sie können den Raum breiter oder schmaler machen und die Balance zwischen beiden Seiten einstellen.

## Wofür ist das gut?
Stereoton hat eine **Mitte** (was auf beiden Seiten gleich ist, meist die Stimme) und eine **Seite** (wo sich beide Seiten
unterscheiden, etwa der Raumklang). Dieses Modul kann beides getrennt regeln.

## Wann sollten Sie es nutzen?
- Wenn die Musik zu schmal oder zu breit klingt.
- Wenn die Stimme hinter den Instrumenten untergeht.
- Wenn eine Seite lauter ist als die andere.

Die meisten brauchen es nicht. Es hat fast zwanzig Regler, meist reichen aber ein oder zwei.

## Schritte
1. Öffnen Sie die Seite [Klang](ui:view.sound), wählen Sie das Modul [Stereo Tools](ui:mod.stereo) und schalten Sie es ein.
2. Für die Breite bewegen Sie den Regler [Stereobasis (Stereo base)](ui:ctl.stStereoBase). 0 ist das Original, links ist
   schmaler, rechts breiter. 0,1–0,2 kann ein guter Anfang sein.
3. Um die Stimme hervorzuheben, erhöhen Sie [Mittensignalpegel (Mid level)](ui:ctl.stMlev); 1–2 dB können ein guter Anfang
   sein.
4. Ist eine Seite lauter, hilft [Ausgangsbalance (Balance out)](ui:ctl.stBalanceOut).
5. Wechseln Sie zwischen [Verarbeitet](ui:ab.processed) und [Original](ui:ab.original).

## Weitere Einstellungen
- [Seitensignalpegel (Side level)](ui:ctl.stSlev) – wie laut Raumklang und Instrumente an den Rändern sind.
- [Phase links invertieren (Phase L)](ui:ctl.stPhasel) und sein Gegenstück – kehrt das Signal einer Seite um. Nötig, wenn
  ein Lautsprecher verpolt angeschlossen ist. Das Kabel zu richten ist besser.
- [Sanfte Begrenzung (Softclip)](ui:ctl.stSoftclip) – rundet zu große Spitzen ab. Färbt den Klang absichtlich; das ist kein
  Schutz.
- [Kanalmodus (Mode)](ui:ctl.stMode) – für besondere Aufnahmen. Lassen Sie es auf dem ersten Wert.
- **Dry** und **Wet** – Verhältnis von Original und verändertem Klang.

## Was werden Sie hören?
Verbreitern rückt die Instrumente weiter auseinander, Verschmälern näher zusammen. Die Klangfarbe ändert sich kaum.

## Häufige Fehler
- **Die Mitte des Klangs ist leer oder seltsam.** Sie haben es zu breit gestellt. Gehen Sie zurück Richtung 0.
- **Der Bass ist verschwunden.** Wahrscheinlich ist auf einer Seite die Phase umgekehrt. Schalten Sie beides aus.
- **Sie haben etwas verstellt und wissen nicht mehr was.** Schalten Sie das Modul aus: Sie hören sofort das Original.

## Grenzen
- Aus einer Mono-Aufnahme kann es kein Stereo machen.
- Ist eine Seite lauter, weil Sie näher an ihr sitzen, ist das Modul [Kanäle](ui:os.tab) die bessere Lösung.
