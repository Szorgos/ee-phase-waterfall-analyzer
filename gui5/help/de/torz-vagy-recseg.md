---
id: torz-vagy-recseg
title: "Der Ton knistert, stockt oder verzerrt"
lang: de
group: kezdo
order: 9
platforms: [linux, pi, windows, macos]
keywords: [Knistern, Knacken, Aussetzer, Verzerrung, Puffer, Limiter]
phrases: [knisternder Ton, Musik stockt, abgehackt, Knacken, verzerrter Ton, Aussetzer, Wiedergabe stoppt kurz]
related: [video-kesik, nem-szol-semmi, kesz-profil-fejhallgatohoz]
checked: 15b7bf5
source: f5128bd97c84
---

**Kurz gesagt:** Wenn es stockt, ist der Computer zu beschäftigt; wenn es verzerrt, ist das Signal zu laut. Beides braucht
unterschiedliche Lösungen.

## Was trifft bei Ihnen zu?
- **Es stockt, knackt oder setzt aus:** Der Computer wird mit dem nächsten Stück Ton nicht rechtzeitig fertig.
- **Es verzerrt oder klingt rau, meist an lauten Stellen:** Das Signal ist größer, als der Ausgang verträgt. Das nennt man
  **Clipping**.

## Wenn es stockt
1. Bietet das Programm oben eine leichtere Einstellung an, drücken Sie [Anwenden](ui:la2.apply). Wenn Ihnen das Ergebnis
   nicht gefällt, können Sie es rückgängig machen.
2. Schließen Sie Programme, die den Computer belasten, etwa ein Spiel oder einen Videoeditor.
3. Öffnen Sie auf dem Reiter [Werkzeuge](ui:nav.tools) das Fenster [Klangqualität](ui:sq.title) und wählen Sie die Stufe
   [Geringe Last](ui:sq.tierLow).
4. **Unter Linux und macOS:** Erhöhen Sie auf dem Reiter [Einstellungen](ui:nav.settings) → [Audioausgabe](ui:dev.tabOutput)
   die [Puffergröße](ui:ao.buffer). Der **Puffer** ist im Voraus vorbereiteter Ton: ein größerer bedeutet weniger Aussetzer,
   aber mehr Verzögerung. Unter Windows entscheidet das System darüber.
5. Kommt die Musik von einer externen Festplatte oder aus dem Netzwerk, probieren Sie eine auf dem Computer gespeicherte
   Datei. Läuft diese sauber, ist das Lesen der Datei zu langsam. Dann kann auf dem Reiter
   [Einstellungen](ui:nav.settings) → [Player](ui:dev.tabPlayer) die Option
   [Titel in den Arbeitsspeicher laden](ui:ao.preload) (unter [Weitere Einstellungen](ui:set.more)) helfen. Bis der ganze
   Titel geladen ist, kann sein Anfang noch stocken.

## Wenn es verzerrt
1. Öffnen Sie den Reiter [Klang](ui:view.sound) und wählen Sie das Modul [Equalizer](ui:mod.eq).
2. Drücken Sie die Schaltfläche **Auto preamp**. Der **Preamp** ist der Gesamtpegel vor dem Equalizer: wenn Sie etwas
   anheben, muss er herunter.
3. Schalten Sie das Modul [Limiter](ui:mod.limiter) ein. Es fängt zu große Spitzen ab.
4. Wechseln Sie zwischen [Verarbeitet](ui:ab.processed) und [Original](ui:ab.original). Verzerrt auch das Original, liegt
   es an der Aufnahme oder am Lautsprecher.
5. Drehen Sie die Lautstärke am Verstärker herunter. Auch Lautsprecher können verzerren.

## Was werden Sie hören?
Sobald Sie die richtige Ursache gefunden haben, verschwindet das Problem sofort oder nach wenigen Sekunden.

## Häufige Fehler
- **Mehrere Anhebungen hintereinander.** Equalizer, Bassverstärkung und Loudness addieren sich stark. Schalten Sie sie
  nacheinander aus.
- **Bluetooth.** Auch die Funkverbindung kann aussetzen. Probieren Sie ein Kabel.
- **Lautes Rauschen bei einer DSD-Datei.** Drehen Sie sofort leiser. Schalten Sie auf dem Reiter
  [Einstellungen](ui:nav.settings) → [Player](ui:dev.tabPlayer) die Option [Natives DSD (DoP)](ui:ao.dsdDop) (unter
  [Weitere Einstellungen](ui:set.more)) aus: Ihr Gerät unterstützt diesen Modus wahrscheinlich nicht. **DSD** ist ein
  spezielles hochauflösendes Musikformat.

## Grenzen
- Ist die Aufnahme selbst verzerrt, lässt sie sich nachträglich nicht reparieren.
