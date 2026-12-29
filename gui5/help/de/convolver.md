---
id: convolver
title: "Convolver: Korrektur aus einer Audiodatei"
lang: de
group: hangzas
order: 5
platforms: [linux, pi, windows, macos]
keywords: [Convolver, Impulsantwort, IR, WAV, IRS, Raumkorrektur]
phrases: [Korrekturdatei laden, Raumkorrektur aus anderem Programm, irs Datei, Halldatei laden]
related: [varhato-gorbe, elso-szobameres, parametrikus-eq, preamp-tulvezerles]
checked: 8362dfa
source: eeafa825c678
---

**Kurz gesagt:** Der Convolver wendet eine fertige, in einer Datei gespeicherte Klangveränderung auf Ihre Musik an.

## Wofür ist das gut?
Die Wirkung eines Raums, eines Kopfhörers oder eines Filters lässt sich in einer kurzen Audiodatei beschreiben. Das nennt
man eine **Impulsantwort** oder **IR**. Sie ist wie ein Fingerabdruck. Der Convolver wendet diese Datei auf jeden Ton an, der
durch ihn läuft.

## Wann sollten Sie es nutzen?
- Wenn ein Raummessprogramm Ihnen ein fertiges **Korrekturfilter** als WAV- oder IRS-Datei geliefert hat.
- Wenn jemand eine solche Datei für Ihre Kopfhörer erstellt hat.

Wenn Sie die eigene Raummessung von Aqulify nutzen, brauchen Sie das nicht: Sie schreibt die Korrektur in den EQ.

## Schritte
1. Öffnen Sie die Seite [Klang](ui:view.sound) und wählen Sie das Modul [Convolver](ui:mod.convolver).
2. Drehen Sie die Lautstärke herunter. Eine unbekannte Datei kann überraschend laut sein.
3. Drücken Sie [WAV / IRS durchsuchen...](ui:cv.browse) und wählen Sie die Datei. Das Bild zeigt, was darin enthalten ist.
4. Beim Laden schaltet sich das Modul von selbst ein. Mit seinem Schalter können Sie es jederzeit ausschalten.
5. Drehen Sie die Lautstärke wieder hoch und wechseln Sie zwischen [Verarbeitet](ui:ab.processed) und
   [Original](ui:ab.original).

Wenn Sie es nur ausprobieren möchten, laden [Beispielraum (48k)](ui:cv.sampleRoom) und
[Beispiel-Kopfhörer](ui:cv.sampleHp) jeweils eine Beispieldatei. Sie wurden nicht für Ihren Raum oder Ihre Kopfhörer
erstellt.

Um das Filter zu behalten, speichern Sie es mit [Als neues Profil speichern](ui:preset.saveAs) in einem Profil; siehe den
Artikel über das Speichern einer Einstellung und Binden an ein Gerät.

## Was bedeuten die Einstellungen?
- [IR-Stereobreite](ui:ctl.irWidth) – wie stark sich linke und rechte Seite unterscheiden sollen. 100 % ist das Original.
- **Autogain** – gleicht die Lautstärke der Datei an, damit sie nicht zu laut oder zu leise ist. Lassen Sie es eingeschaltet.
- **Dry** und **Wet** – das Verhältnis von Original und verändertem Klang. Für Korrekturen sollte nur Wet spielen; das ist
  der Standard.

## Was werden Sie hören?
Was in der Datei steckt: einen ausgeglicheneren Klang bei einer Korrektur, ein Echo beim Klang eines Saals.

## Häufige Fehler
- **Die Musik hat ein Echo.** Sie haben eine Rohaufnahme des Raums geladen, keine Korrektur. Exportieren Sie das
  Korrekturfilter aus dem Messprogramm.
- **Sie korrigieren doppelt.** Enthält die Datei schon die Korrektur, lassen Sie nicht dieselbe auch im EQ aktiv.
- **Das Programm meldet eine fehlende Datei.** Sie haben ein Profil importiert, das auf eine andere Datei verweist. Laden Sie
  diese Datei ebenfalls über [WAV / IRS durchsuchen...](ui:cv.browse).

## Grenzen
- Unter Windows erhalten die Berechnungen des Convolvers ab 5.3.0 Vorrang, damit sie den Ton auf einem ausgelasteten Computer
  nicht stocken lassen.
- Es werden Dateien mit einem, zwei oder vier Kanälen akzeptiert.
- Bei 48 kHz darf eine Datei bis zu etwa 5,5 Sekunden lang sein. Für Korrekturen reicht das völlig.
- Enthält die Datei selbst eine Verzögerung, verzögert sich der Ton entsprechend. Bei Videos kann das stören.
