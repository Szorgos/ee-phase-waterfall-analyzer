---
id: hangeszkoz-puffer
title: "Audiogerät, Puffer und Abtastrate"
lang: de
group: beallitasok
order: 1
platforms: [linux, pi, windows, macos]
keywords: [Ausgang, DAC, Puffer, Abtastrate, Stocken, Knacken]
phrases: [andere Soundkarte wählen, wo wähle ich Lautsprecher, Soundkarte nicht aufgeführt, Audioausgang einstellen]
related: [nem-szol-semmi, torz-vagy-recseg, kizarolagos-mod-asio, terhelesjelzo]
checked: 15b7bf5
source: 324914e72a21
---

**Kurz gesagt:** Hier wählen Sie, wo der Ton ausgegeben wird, und was Sie ändern, wenn er stockt oder verzögert ist.

## Wofür ist das gut?
Der **Puffer** ist eine kleine Reserve an Ton, die der Computer vorausberechnet. Mit einem großen Puffer reißt die Musik
nicht ab, reagiert aber später. Die **Abtastrate** sagt, wie oft pro Sekunde die Datei den Ton beschreibt.

## Wann sollten Sie es nutzen?
Wechseln Sie das Gerät, wenn der Ton nicht dort spielt, wo Sie möchten. Den Rest ändern Sie nur bei Problemen: die
automatische Einstellung passt auf den meisten Computern.

## Schritte
1. Öffnen Sie den Reiter [Einstellungen](ui:nav.settings) → [Gerät](ui:dev.tabDevice).
2. Wählen Sie das Gerät aus der Liste [Ausgabegerät (DAC)](ui:sink.label). [Systemstandard](ui:sink.systemDefault) folgt
   immer dem, was Sie am Computer eingestellt haben.
3. Für den Rest öffnen Sie den Reiter [Audioausgabe](ui:dev.tabOutput).
4. Stockt der Ton, erhöhen Sie [Puffergröße](ui:ao.buffer) um eine Stufe. Hinkt er hinter einem Video her, verringern Sie
   sie.
5. Unter Linux können Sie in der Zeile [Abtastrate](ui:ao.rate) die Option [Der Quelle folgen](ui:ao.rateFollow) wählen.
   Jede Datei spielt dann mit ihrer eigenen Rate, sofern der DAC sie unterstützt.

Unter Linux gibt es noch einen nützlichen Schalter: [Soundkarte wachhalten](ui:ao.keepAwake). Er hilft, wenn Ihre
Soundkarte knackt oder den Anfang von Titeln verschluckt.

## Was werden Sie hören?
Bei guter Einstellung nichts, einfach Musik ohne Aussetzer. Beim Wechsel von Gerät oder Rate kann eine kurze Pause entstehen.

## Häufige Fehler
- **Der Puffer ist zu klein.** Der Ton knistert und stockt. Stellen Sie wieder [Automatisch](ui:ao.auto) ein.
- **Sie legen die höchste Abtastrate fest.** Der Klang wird dadurch nicht besser; der Computer arbeitet nur härter.
- **Sie sehen das Gerät nicht.** Schalten Sie es ein, stecken Sie es neu an und prüfen Sie, ob es in den Toneinstellungen
  des Systems steht.

## Grenzen
- Der Puffer lässt sich unter Linux, Raspberry Pi und macOS einstellen. Unter Windows verwaltet ihn das System.
- Die Wahl der Abtastrate und das Wachhalten der Soundkarte gibt es nur unter Linux und Raspberry Pi.
- Bei Bluetooth kommt der Großteil der Verzögerung von der Verbindung selbst; dieser Puffer hilft kaum.
