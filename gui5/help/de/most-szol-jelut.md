---
id: most-szol-jelut
title: "Aktuelle Wiedergabe und der Signalweg"
lang: de
group: zene
order: 5
platforms: [linux, pi, windows, macos]
keywords: [Aktuelle Wiedergabe, Cover, Signalweg, bitgenau, Format]
phrases: [was läuft gerade, verändert etwas den Klang, in Originalqualität abspielen, wo steht das Format, Albumcover]
related: [dalszoveg, zenelejatszas, hangeszkoz-puffer, felmintavetelezes]
checked: 15b7bf5
source: ad26840f8d26
---

**Kurz gesagt:** Eine Seite zeigt, was gerade läuft und wie der Ton von der Datei zur Soundkarte gelangt.

## Wofür ist das gut?
Die Seite [Aktuelle Wiedergabe](ui:nav.cover) zeigt Cover, Titelangaben und aktive Klangmodule. Der **Signalweg** zeigt, was
unterwegs mit dem Ton geschieht.

## Wann sollten Sie es nutzen?
Als schöner Hintergrund beim Hören. Schauen Sie in den Signalweg, wenn Sie wissen möchten, ob etwas den Klang verändert oder
ob er am falschen Gerät spielt.

## Schritte
1. Wählen Sie im Menü [Aktuelle Wiedergabe](ui:nav.cover).
2. Auf der Karte [Klang](ui:view.sound) schaltet ein Klick ein Modul ein oder aus.
3. Öffnen Sie die Karte mit [Ausklappen](ui:np.dspExpand) und suchen Sie den Abschnitt
   [Aktiver Signalweg](ui:sig.title).
4. Lesen Sie ihn von links nach rechts: [Quelle](ui:sig.source), [DSP](ui:sig.dsp), [Ausgang](ui:sig.output).

## Was bedeuten die Teile?
- [Quelle](ui:sig.source) – woher der Ton kommt und welche Abtastrate er hat.
- [DSP](ui:sig.dsp) – wie viele Module den Klang verändern. Ändert keines etwas und bleibt auch die Abtastrate gleich, sehen
  Sie eventuell [Bitgenau](ui:sig.bitperfect).
- [Ausgang](ui:sig.output) – welches Gerät spielt und was es erhält.

**Bitgenau** bedeutet, dass das Programm keine einzige Zahl Ihrer Audiodaten verändert.

## Häufige Fehler
- **Sie denken, alles außer bitgenau sei schlecht.** Wenn Sie den EQ einschalten, verändert er den Klang absichtlich. Genau
  das ist seine Aufgabe.
- **Sie nutzen ein Bluetooth-Gerät.** Bluetooth komprimiert den Ton. Der Signalweg weist eigens darauf hin.
- **Es gibt kein Cover.** Auf dem Reiter [Einstellungen](ui:nav.settings) → [Allgemein](ui:dev.tabGeneral) können Sie unter
  [Weitere Einstellungen](ui:set.more) die Option [Albumcover online suchen](ui:covsrch.toggle) einschalten.

## Grenzen
- Bei der Coversuche gehen Künstler, Album und Titel an eine offene Internet-Datenbank. Wenn Sie das nicht möchten, lassen
  Sie es aus.
- Der Signalweg zeigt den Teil, den das Programm kennt. Was Soundkarte oder Verstärker mit dem Ton machen, sieht es nicht.
