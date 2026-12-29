---
id: melyvagas
title: "Subsonic-Filter"
lang: de
group: hangzas
order: 11
platforms: [linux, pi, windows, macos]
keywords: [Subsonic-Filter, Schallplatte, Rumpeln, Hochpass]
phrases: [Plattenspieler rumpelt, sehr tiefe Töne abschneiden, Lautsprechermembran bewegt sich zu stark]
related: [mono-melyvagas, elso-szobameres, video-kesik]
checked: d8a8008b
source: 178668d72d1a
---

**Kurz gesagt:** Der Subsonic-Filter entfernt Töne, die zu tief zum Hören sind, damit Ihre Lautsprecher nicht umsonst dafür
arbeiten müssen.

## Wofür ist das gut?
Lautsprecher mühen sich umsonst mit sehr tiefen, kaum hörbaren Tönen ab, und das kann auch die übrigen Töne beeinträchtigen.
Der Subsonic-Filter entfernt sie.

## Wann sollten Sie es nutzen?
- Bei **Schallplatten**, wenn sich der Tieftöner von selbst bewegt oder ein Rumpeln zu hören ist.
- Bei **kleinen Lautsprechern**, um ihnen Bass zu ersparen, den sie ohnehin nicht wiedergeben können.

## Schritt für Schritt
1. Öffnen Sie die Seite [Klang](ui:view.sound).
2. Schalten Sie in der Liste [DSP-Kette](ui:chain.title) die Zeile [Subsonic-Filter](ui:ctl.monoSubsonic) ein. Dafür
   brauchen Sie das Modul [Mono](ui:mod.mono) nicht: beide Zeilen arbeiten unabhängig voneinander.
3. Öffnen Sie die Zeile. Stellen Sie [Trennfrequenz](ui:mono.subFreq) auf 15 Hz für Musik oder 25 Hz für Schallplatten ein.

Wenn Sie es ausschalten, merkt sich das Programm die Frequenz und nutzt sie beim nächsten Einschalten wieder. Nach einer
Raummessung kann es auch einen Wert für Ihre Lautsprecher vorschlagen. Bei einer Reihe mit einem Telefon-Messpunkt tut es
das nicht.

## Was werden Sie hören?
Im Idealfall nichts, höchstens saubereren Bass.

## Häufige Fehler
- **Der Bass wurde dünn.** Sie haben den Subsonic-Filter zu hoch eingestellt. Gehen Sie zurück auf 15–25 Hz.
- **Der Ton hinkt hinter dem Video her.** Sie haben [Linearphasig (FIR)](ui:mono.modeFir) gewählt. Nutzen Sie für Videos
  [IIR](ui:mono.modeIir), das keine Verzögerung hat. Die geöffnete Zeile zeigt die Verzögerung des laufenden Modus.

## Grenzen
- Der Subsonic-Filter lässt sich zwischen 10 und 60 Hz einstellen.
- Er schützt nicht vor jeder Überlastung: zu laute Musik kann einen Lautsprecher trotzdem beschädigen.
