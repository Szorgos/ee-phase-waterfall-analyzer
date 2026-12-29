---
id: sor-es-lejatszo
title: "Warteschlange und Player"
lang: de
group: zene
order: 3
platforms: [linux, pi, windows, macos]
keywords: [Wiedergabeschlange, Zufallswiedergabe, Wiederholen, Playlist, lückenlos, ReplayGain]
phrases: [Zufallswiedergabe, wiederholen, nächster Titel, Pause zwischen Titeln, was kommt als nächstes]
related: [zenelejatszas, zenetar, listak-okos-listak]
checked: cad1727
source: 2c49b3c9ca2b
---

**Kurz gesagt:** Die Wiedergabeschlange zeigt, was gerade spielt und was als Nächstes kommt.

## Wofür ist das gut?
Sie können Titel aneinanderreihen, die Reihenfolge ändern, mischen und wiederholen. Die Schlange liegt im Programm, daher
zeigt Ihr Telefon dasselbe wie Ihr Computer.

## Wann sollten Sie es nutzen?
Wenn Sie nicht ein Album von vorn bis hinten hören, sondern selbst bestimmen möchten, was als Nächstes läuft.

## Schritte
1. Wählen Sie auf dem Reiter [Bibliothek](ui:view.library) bei einem Titel oder Album [Als nächstes](ui:lib.playNext) oder
   [Ans Ende der Warteschlange](ui:lib.playLast).
2. Öffnen Sie die Schlange über die Schaltfläche [Wiedergabeschlange](ui:np.queue) in der Player-Leiste.
3. Klicken Sie auf einen Titel, um dorthin zu springen.
4. Ändern Sie die Reihenfolge mit [Nach oben](ui:lib.moveUp) und [Nach unten](ui:lib.moveDown), und entfernen Sie Titel mit
   [Entfernen](ui:lib.remove). Im Bereich [Warteschlange](ui:lib.queue) der Bibliothek erscheinen diese, wenn Sie mit der
   Maus auf einen Titel zeigen oder per Tastatur dorthin wechseln.
5. Mit [Zufallswiedergabe](ui:np.shuffle) und der Wiederholen-Taste wählen Sie: aus, ganze Schlange oder dieser Titel.
6. Zum Behalten: im Bereich [Warteschlange](ui:lib.queue) der Bibliothek [Als Playlist speichern](ui:lib.saveAsList).

Im Bereich [Warteschlange](ui:lib.queue) der Bibliothek zeigt ein Balken über der Liste die gesamte Schlange. Jeder Titel ist
ein Abschnitt, längere Titel sind breiter. Bereits Gespieltes ist ausgefüllt; der laufende Titel ist hervorgehoben. Ist die
Länge eines Titels unbekannt, ist sein Abschnitt gestreift. Bei einer langen Schlange berühren sich die Abschnitte, und unter
dem Balken steht, welcher Titel von wie vielen gerade spielt.

## Timer, Wiederholung, Lesezeichen
Sie stehen unter den drei Punkten in der Wiedergabeleiste, wenn die Engine sie beherrscht.

- **[Einschlaftimer](ui:video.sleep):** Nach der gewählten Zeit hält die Musik an. Eine Minute vorher kommt ein Hinweis, und die Zeit lässt sich verlängern. [Aus](ui:video.subOff) schaltet den Timer ab.
- **[Am Titelende anhalten](ui:np.stopAtEnd):** Der nächste Titel startet nicht.
- **[Abschnitt wiederholen](ui:video.loop):** Der erste Klick ist der Anfang des Abschnitts, der zweite sein Ende, der dritte beendet die Wiederholung. Die beiden Griffe auf der Zeitleiste lassen sich ziehen.
- **[Lesezeichen hier](ui:video.markHere):** merkt sich die Stelle. Unter [Meine Lesezeichen](ui:video.myMarks) kann man dorthin springen, sie umbenennen oder löschen.

Beim Radio gibt es nur das Anhalten, bei Netzwerkgeräten keine Wiederholung. Beim Ton anderer Programme ist der Knopf nicht zu sehen.

## Was werden Sie hören?
Haben die Titel dieselbe Abtastrate (Anzahl der Tonproben pro Sekunde), gibt es keine Pause dazwischen. Unterscheiden sie
sich, kann eine kurze Pause entstehen.

## Häufige Fehler
- **[Vorheriger](ui:np.prev) springt an den Anfang.** Das passiert, wenn der Titel länger als 3 Sekunden lief oder der erste
  in der Schlange ist.
- **Nach einem Neustart stumm.** Die Schlange bleibt erhalten, startet aber nicht von selbst. Drücken Sie Wiedergabe.
- **Leeren.** [Leeren](ui:lib.clear) löscht die gesamte Schlange.

## Grenzen
- Die Warteschlange fasst höchstens 10.000 Einträge.
- Die Lautstärke stellen Sie in der Player-Leiste oder mit dem Mausrad ein.
- [ReplayGain](ui:ao.replayGain) (gleicht die Lautstärke zwischen Titeln an) liegt unter [Einstellungen](ui:nav.settings) →
  [Player](ui:dev.tabPlayer). Auf [Aus (bit-perfekt)](ui:ao.rgOff) verändert es die Lautstärke nicht.
