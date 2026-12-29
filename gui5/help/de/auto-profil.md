---
id: auto-profil
title: "Auto-Profil: automatisch umschalten"
lang: de
group: eszkozok
order: 5
platforms: [linux, pi, windows, macos]
keywords: [automatisch, Profil, Umschalten, Bluetooth, DAC, Kopfhörer]
phrases: [Einstellungen automatisch wechseln, verschiedene Profile für Kopfhörer und Lautsprecher, automatisch umschalten beim Einstecken]
related: [profil-mentese, hangeszkoz-puffer, kesz-profil-fejhallgatohoz]
checked: 8288b38
source: ffe161765c00
---

**Kurz gesagt:** Wenn Sie von Kopfhörern auf Lautsprecher wechseln, lädt das Programm von selbst das passende Profil.

## Wofür ist das gut?
Eine Einstellung für Kopfhörer kann auf Lautsprechern schlecht klingen. Auto-Profil beobachtet, wo der Ton gerade spielt, und
wechselt das Profil, damit Sie nicht daran denken müssen.

## Wann sollten Sie es nutzen?
Wenn Sie mindestens zwei Audiogeräte nutzen und für jedes ein eigenes Profil haben.

## Schritte
1. Drücken Sie auf der Seite [Werkzeuge](ui:nav.tools) unter [Auto-Profil](ui:profile.autoSwitch) auf
   [Regeln konfigurieren](ui:tools.btnAutoProfile).
2. Schalten Sie das automatische Umschalten ein.
3. Wählen Sie für jede Geräteart ein Profil: Kopfhörer, Lautsprecher, externer USB-DAC, Bluetooth.
4. Wo Sie kein eigenes Profil brauchen, lassen Sie [(Nicht zugewiesen)](ui:profile.unassigned) stehen.

## Für ein bestimmtes Gerät
1. Lassen Sie den Ton über dieses Gerät laufen.
2. Wählen Sie auf der Seite [Klang](ui:view.sound) das Profil und drücken Sie auf die drei Punkte daneben.
3. Wählen Sie [Für dieses Gerät](ui:preset.deviceAssignPlain).

Ein an ein einzelnes Gerät gebundenes Profil ist **stärker** als das für seine Geräteart. Wenn also alle Bluetooth-Geräte ein
Profil teilen, kann Ihr Auto trotzdem ein eigenes haben.

## Was werden Sie hören?
Wenn das Gerät wechselt, ändert sich der Klang. Das Fenster muss dafür nicht offen sein.

## Wenn etwas noch nicht gespeichert war
Wenn der Klang vor dem Wechsel zu keinem Ihrer Profile gehörte, zum Beispiel eine neue Raumkorrektur, hebt das Programm ihn
als neues Profil auf. Dann fragt es, was damit geschehen soll: [Behalten](ui:autokept.keep),
[Dorthin zurückwechseln](ui:autokept.back) oder [Löschen](ui:autokept.drop). War das Fenster nicht offen, finden Sie es
später bei Ihren Profilen.

## Häufige Fehler
- **Es schaltet nicht um.** Prüfen Sie, ob das automatische Umschalten an ist und ob in dieser Zeile ein Profil steht.
- **Das falsche Profil wird geladen.** Vielleicht hat das Gerät ein eigenes Profil. Sie können es in der Liste
  [Gerätebezogene Profile](ui:profile.devicesTitle) entfernen.
- **Sie haben Kopfhörer an den DAC angeschlossen und nichts ist passiert.** Der Computer sieht nur den DAC, nicht das, was
  daran steckt.

## Grenzen
- Es ändert EQ oder Convolver. Der Zustand der anderen Module ändert sich nur, wenn das Profil als
  [Gesamte Kette](ui:chainp.tag) gespeichert wurde.
- Das Programm entscheidet anhand des Gerätenamens. Bei ungewöhnlichem Namen ist es sicherer, ein Profil direkt an das Gerät
  zu binden.
