---
id: profil-mentese
title: "Eine Einstellung speichern und an ein Gerät binden"
lang: de
group: kezdo
order: 11
platforms: [linux, pi, windows, macos]
keywords: [Profil, speichern, Auto-Profil, Gerät, Umschalten, Klangkette, Gesamte Kette, Module]
phrases: [meine Einstellungen speichern, Einstellungen nicht verlieren, zu alten Einstellungen zurück, mehrere Einstellungen behalten, zwischen Film und Musik wechseln, Limiter mit Profil umschalten, per Verknüpfung umschalten, per Tastenkürzel umschalten, per Batchdatei umschalten]
related: [celgorbe-profil, kesz-profil-fejhallgatohoz, elso-inditas]
checked: 8288b38
source: 8df0b447f2c2
---

**Kurz gesagt:** Speichern Sie Ihre Klangeinstellung unter einem Namen und verknüpfen Sie sie mit dem Kopfhörer oder den
Lautsprechern, zu denen sie gehört.

## Wofür ist das gut?
Was auf Kopfhörern gut klingt, passt oft nicht zu Lautsprechern. Haben Sie für beides ein Profil, kann das Programm von
selbst umschalten, sobald der Ton zum anderen Gerät wechselt.

## Wann sollten Sie es nutzen?
Wenn Sie über mehrere Geräte hören oder experimentieren möchten, ohne eine gute Einstellung zu verlieren.

## Speichern
1. Öffnen Sie den Reiter [Klang](ui:view.sound) und stellen Sie den Klang ein.
2. Drücken Sie auf die drei Punkte neben dem Profilnamen ([Weitere Profilaktionen](ui:preset.moreTitle)).
3. Wählen Sie [Als neues Profil speichern](ui:preset.saveAs) und geben Sie einen Namen ein, etwa „Wohnzimmer-Lautsprecher“.
4. Wählen Sie, was enthalten sein soll: [Nur Klang](ui:chainp.toneOnly) oder [Gesamte Kette](ui:chainp.tag).

## Profilliste, Mini-EQ-Kurven und direktes Umbenennen
Die Profilauswahl hat oben ein Suchfeld und darunter einen Typfilter: [Alle](ui:preset.filterAll), EQ oder
[Convolver](ui:mod.convolver). Ein Zeichen am Zeilenanfang zeigt, ob das Profil einen EQ, eine Filterdatei oder beides
enthält.

Profile stehen in alphabetischer Reihenfolge mit einer Überschrift für jeden Buchstaben. Die Gruppen Lautsprecher und
Kopfhörer stehen ganz oben; sie richten sich nach Schnellwechsel-Rollen und Gerätezuordnungen.

Jede Zeile zeigt eine kleine EQ-Kurve aus den gespeicherten Bändern auf einer gemeinsamen ±12-dB-Skala (ohne Preamp-Versatz).
Ein Profil, das nur aus einer Filterdatei besteht, hat keine Kurve. Enthält ein Profil sowohl EQ als auch Filterdatei,
erscheint neben der Kurve der Hinweis [+ Filterdatei](ui:preset.curveConvolverBadge), weil der Verlauf der Filterdatei nicht
lokal berechnet wird.

Jedes Profil lässt sich direkt in der Liste über das Stiftsymbol in der Zeile oder mit **F2** umbenennen (Enter speichert,
Esc bricht ab). Schnellwechsel-Tasten, Gerätezuordnungen und automatische Umschaltregeln übernehmen den neuen Namen
automatisch.

## Nur Klang oder gesamte Kette?
- **[Nur Klang](ui:chainp.toneOnly):** EQ, Preamp, Filter und Zielkurve. Beim Umschalten bleiben die übrigen Module so, wie
  sie waren.
- **[Gesamte Kette](ui:chainp.tag):** auch der Zustand der anderen Module, etwa Autogain, Limiter, Loudness oder Crossfeed.
  Praktisch, wenn Sie für Filme und Musik unterschiedliche Module nutzen.

Wenn Sie hin- und herschalten, **speichern Sie beide Profile mit der gesamten Kette**. Andernfalls laufen bei einem Profil
ohne Kette die Module des vorigen Profils weiter; das Programm weist darauf hin, und eine Schaltfläche fügt die Kette hinzu.
Bei einem vorhandenen Profil finden Sie unter den drei Punkten [Klangkette in diesem Profil speichern](ui:chainp.add) und
[Klangkette aus dem Profil entfernen](ui:chainp.remove).

Nach dem Laden eines Profils mit gesamter Kette erreicht der Ton in etwa einer Sekunde seinen endgültigen Pegel, damit eine
lautere Einstellung Sie nicht überrascht. Lautstärke, Ausgang, Abtastrate und Klangqualitätsstufe bleiben immer gemeinsam.

**Wenn der Convolver spielt:** [Als neues Profil speichern](ui:preset.saveAs) speichert dann die Filterdatei im Profil,
nicht die EQ-Bänder. Ausgangsverzögerung und Phasenglättung werden ebenfalls gespeichert. Manchmal wird das Profil nicht
angelegt, und das Programm sagt warum:
- **Die Oberfläche hat die Daten des Filters nicht mehr.** Wählen Sie die Filterdatei im Convolver-Panel mit
  [WAV / IRS durchsuchen...](ui:cv.browse) erneut aus und speichern Sie noch einmal.
- **Die Engine hat das Speichern des Filters nicht bestätigt.** Versuchen Sie es erneut. Passiert es wiederholt, prüfen Sie
  den freien Speicherplatz.

## An ein Gerät binden
1. Starten Sie Musik auf dem Gerät, zu dem das Profil gehört.
2. Wählen Sie das Profil aus der Liste.
3. Wählen Sie unter den drei Punkten [Für dieses Gerät](ui:preset.deviceAssignPlain). Dort steht auch der Name des Geräts.

Ab jetzt lädt das Programm dieses Profil, sobald der Ton auf dieses Gerät wechselt. Das Fenster muss dafür nicht offen sein.

Sie können auch eine allgemeinere Regel festlegen, etwa „für jedes Bluetooth-Gerät“. Diese finden Sie auf dem Reiter
[Werkzeuge](ui:nav.tools) unter [Auto-Profil](ui:profile.autoSwitch) mit der Schaltfläche
[Regeln konfigurieren](ui:tools.btnAutoProfile). Hat ein Gerät ein eigenes Profil, gewinnt dieses.

## Per Verknüpfung oder Tastenkürzel umschalten (Windows, Linux)
Aqulify muss bereits laufen; der Befehl startet es nicht.

**Windows, Verknüpfung:**
1. Öffnen Sie den Ordner, in dem Aqulify installiert ist (normalerweise C:\Program Files\Aqulify). Klicken Sie mit der rechten
   Maustaste auf Aqulify.exe und erstellen Sie eine Verknüpfung auf dem Desktop.
2. Klicken Sie mit der rechten Maustaste auf die Verknüpfung und wählen Sie Eigenschaften.
3. Tippen Sie am Ende des Felds Ziel nach dem Anführungszeichen ein Leerzeichen und dann: --profile "Film". Setzen Sie
   statt Film den Namen Ihres Profils ein.
4. Für ein Tastenkürzel klicken Sie in das Feld Tastenkombination und drücken die gewünschte Kombination, etwa Strg + Alt + F.

Klappt es, erscheint kein Fenster, nur der Klang ändert sich. Schlägt es fehl, erklärt eine kurze Meldung warum.

**Windows, Batchdatei:** Setzen Sie chcp 65001 in die erste Zeile und speichern Sie die Datei mit UTF-8-Kodierung, sonst
stimmen Namen mit Umlauten nicht überein. Zweite Zeile: "C:\Program Files\Aqulify\Aqulify.exe" --profile "Film". Das Ergebnis
wird ausgegeben, und ERRORLEVEL zeigt es ebenfalls an.

**Linux:** aqulify-engine --profile "Film". Das können Sie auch in den Tastenkürzeln Ihres Systems hinterlegen.

Der Rückgabecode: 0 erledigt, 1 Aqulify läuft nicht, 2 kein solches Profil, 3 eine Messung läuft, 4 Filterdatei fehlt, 5 das
laufende Aqulify ist älter, 6 keine Antwort, 7 mehrere Profilnamen unterscheiden sich nur in Groß- und Kleinschreibung.

## Was werden Sie hören?
Beim Umschalten ändert sich der Klang nach einem Moment, weil nun das andere Profil spielt.

## Häufige Fehler
- **Sie haben eine gute Einstellung überschrieben.** Bei einem eigenen Profil speichert das Programm Änderungen von selbst,
  und bei einem Profil mit gesamter Kette auch die Module. Machen Sie vor dem Experimentieren eine Kopie mit
  [Als neues Profil speichern](ui:preset.saveAs). Bei heruntergeladenen oder importierten Profilen ist das nicht nötig:
  verschieben Sie ein Band, legt das Programm ein neues Profil mit der Endung „– custom“ an.
- **Es schaltet nicht von selbst um.** Das automatische Umschalten muss im Fenster Auto-Profil eingeschaltet sein.

## Grenzen
- Ein Nur-Klang-Profil speichert die Equalizer-Einstellungen und den zugehörigen Gesamtpegel, oder bei aktivem Convolver die
  Filterdatei. Der Zustand der übrigen Module wird nur mit der gesamten Kette gespeichert.
- Unter macOS lassen sich Profile nicht per Befehl umschalten.
- Während Sie eine Zone bearbeiten, lässt sich die Klangkette nicht speichern, und das Laden eines Profils ändert nur den
  Klang.
- Verschiedene Ausgänge können verschiedene Profile laden, aber ein Gerät hat jeweils nur ein Profil gleichzeitig.
