---
id: profil-import-export
title: "Profile importieren und exportieren"
lang: de
group: eszkozok
order: 1
platforms: [linux, pi, windows, macos]
keywords: [Import, Export, Profil, Impulsantwort, Ordner]
phrases: [Einstellungen auf anderen Computer übertragen, Einstellungen aus Datei laden, meine Einstellungen teilen, EQ von jemand anderem]
related: [kesz-profil-fejhallgatohoz, profil-mentese, convolver, preamp-tulvezerles]
checked: 15b7bf5
source: f122e286406c
---

**Kurz gesagt:** Sie können eine anderswo erhaltene Klangeinstellung aus einer Datei oder eingefügtem Text laden und Ihre
eigene in eine Datei speichern.

## Wofür ist das gut?
In Foren und auf Testseiten stehen viele fertige Einstellungen als Text. Sie müssen sie nicht von Hand abtippen: das Programm
liest sie ein und erstellt daraus Profile.

## Wann sollten Sie es nutzen?
Wenn Ihr Kopfhörer nicht in der eingebauten Suche steht, wenn Ihnen jemand eine Einstellung geschickt hat oder wenn Sie Ihre
eigene auf einen anderen Computer mitnehmen möchten.

## Importieren
1. Drücken Sie auf der Seite [Werkzeuge](ui:nav.tools) auf [Suchen & importieren](ui:tools.btnAutoEq) und wählen Sie den
   Reiter für den manuellen Import.
2. Laden Sie die Datei mit [Datei / Ordner durchsuchen...](ui:imp.browse) oder fügen Sie den Text in das Feld ein.
3. Prüfen Sie, was das Programm erkannt hat: wie viele Bänder und ob Zeilen übersprungen wurden.
4. Drücken Sie [Profil erstellen & anwenden](ui:imp.create).

Haben Sie viele Dateien, durchsucht [Ordner hinzufügen](ui:imp.addFolder) einen ganzen Ordner, und Sie wählen aus, welche zu
Profilen werden sollen.

## Exportieren
1. Öffnen Sie die Seite [Klang](ui:view.sound) und wählen Sie das Profil.
2. Drücken Sie auf die drei Punkte neben dem Namen ([Weitere Profilaktionen](ui:preset.moreTitle)).
3. Wählen Sie den Eintrag, der mit **Exportieren** beginnt. Sie erhalten eine Textdatei, die auch andere Programme lesen
   können.

## Was werden Sie hören?
Das Profil spielt sofort. Oft ist es leiser als zuvor, weil das Programm Platz für angehobene Töne lässt.

## Häufige Fehler
- **Sie haben eine Messkurve statt einer Einstellung geladen.** Eine gemessene Kurve ist keine Filterliste. Nutzen Sie dafür
  [Eigene Messung laden](ui:hpc.ownBtn).
- **Einige Zeilen wurden übersprungen.** Das Programm übernimmt nur die Filter, die es kennt. Es zeigt, wie viele es
  übersprungen hat und warum.
- **Sie haben eine Impulsantwort importiert und der EQ ging aus.** Das ist richtig: ein solches Profil schaltet stattdessen
  den Convolver ein.

## Grenzen
- Der Export enthält nur den EQ und den Grundpegel, nicht die übrigen Module.
- Alle Profile zusammen dürfen bis zu 12 MB belegen. Das sind etwa 15.000 Profile.
