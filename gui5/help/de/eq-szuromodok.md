---
id: eq-szuromodok
title: "EQ-Filtermodi und Decramp"
lang: de
group: hangzas
order: 2
platforms: [linux, pi, windows, macos]
keywords: [IIR, FIR, FFT, SPM, Decramp, Phase, Verzögerung]
phrases: [welcher EQ Modus ist besser, IIR oder FIR, linearphasiger EQ, Vorschwingen]
related: [parametrikus-eq, video-kesik, torz-vagy-recseg]
checked: cad1727
source: 478dcc208306
---

**Kurz gesagt:** Das Programm kann dieselbe EQ-Kurve auf mehrere Arten berechnen. Der Hauptunterschied zwischen den Modi ist
die Verzögerung.

## Wofür ist das gut?
Die EQ-Kurve sagt, **wie stark** sich der Klang ändern soll. Der Filtermodus legt fest, **wie** das Programm das berechnet.
- **IIR** – schnell, verzögert den Ton nicht. Hohe und tiefe Töne verschieben sich zeitlich leicht gegeneinander. Das nennt
  man Phasenverschiebung, und bei der meisten Musik hört man sie nicht.
- **FIR, FFT, SPM** – alle Töne behalten ihren zeitlichen Platz zueinander (das ist **lineare Phase**), aber der gesamte Ton
  kommt später an. Die drei Modi rechnen unterschiedlich, verfolgen aber dasselbe Ziel. In den Modi FIR und FFT bestimmt die
  Einstellung [Bassbänder:](ui:eq.lowBands), wie der Bass behandelt wird (siehe unten).

## Wann sollten Sie es nutzen?
- Für Videos, Spiele und Gespräche: **IIR**.
- Für Musik: jeden beliebigen Modus. Wenn Sie nicht darüber nachdenken möchten, wählen Sie eine Klangqualitätsstufe, die für
  Sie entscheidet.

## Schritte
1. Öffnen Sie die Seite [Klang](ui:view.sound) und wählen Sie das Modul [Equalizer](ui:mod.eq).
2. Wählen Sie aus der Liste [EQ-Modus:](ui:strip.eqMode) über der Grafik.
3. Spielen Sie bekannte Musik und schauen Sie auch ein Video an. Hinkt der Ton hinter dem Bild her, gehen Sie zurück zu
   **IIR**.

## Bassbänder
Diese Auswahl erscheint nur in den Modi FIR und FFT.
- [Genau (empfohlen)](ui:eq.lowBandsExact): schmale Bassbänder wirken exakt so stark, wie Sie sie eingestellt haben. Die
  Phase im Bass ist nicht linear. Die Raumkorrektur ist für diese Einstellung berechnet.
- [Vollständig linear](ui:eq.lowBandsLinear): die Phase ist überall linear, aber schmale Bassbänder wirken nur teilweise. Die
  Kurve zeigt, was Sie tatsächlich hören.

## Was ist Decramp?
In den Modi IIR und FIR kann sich die Form der Bänder bei den höchsten Tönen leicht verziehen.
[Decramp:](ui:eq.decramp) (im Menü [Weitere Einstellungen](ui:eq.moreMenu)) verringert das: das Programm rechnet intern mit
feinerer Rate. **x2** kann ein guter Anfang sein. **x3** und **x4** sind noch feiner, brauchen aber mehr Rechenleistung. Bei
Musik mit hoher Abtastrate (ab 176,4 kHz) nutzt das Programm es nicht, weil es dort nicht nötig ist.

## Was werden Sie hören?
Meist nichts oder sehr wenig. Der Klang kommt von den Bändern, nicht vom Modus. Beim Umschalten wird der Ton kurz still; das
ist kein Fehler.

## Häufige Fehler
- **Der Ton startet später oder hinkt nach.** Das ist der Preis der linearen Phase. Bei 48 kHz fügt **SPM** etwa 85
  Millisekunden hinzu, **FIR** und **FFT** etwa 128.
- **Ein leises Geräusch kurz vor einem scharfen Schlag.** Bei linearer Phase können sehr steile Filter vor dem Ton leicht
  vorschwingen. Stört das, wechseln Sie zu IIR oder nutzen Sie breitere Bänder.
- **Das Programm zeigt einen anderen Modus als gewählt.** Unter Linux und macOS kann die Live-Latenzbegrenzung auf einen
  kürzeren Modus umschalten, damit der Ton anderer Programme nicht verzögert wird. Ihre Einstellung bleibt erhalten.

## Grenzen
- Lassen Sie die Filtereinstellung jedes Bands so, wie das Profil sie gesetzt hat. Mit einem anderen Wert ergeben dieselben
  Zahlen eine andere Kurve.
- Lineare Phase ist keine „bessere Qualität“, sondern ein anderer Kompromiss.
