---
id: pi-kis-kijelzo
title: "Raspberry Pi mit kleinem Display"
lang: de
group: beallitasok
order: 8
platforms: [pi, linux]
keywords: [Raspberry Pi, kleines Display, Touchscreen, VU, Band, Plattenspieler]
phrases: [kleiner Touchscreen, Raspberry Display, 7 Zoll Bildschirm, Menüs fehlen auf kleinem Display]
related: [analog-nezet, megjelenes-nyelv, vezerles-telefonrol]
checked: 15b7bf5
source: 133aa9622206
---

**Kurz gesagt:** Auf einem kleinen Touchscreen wechselt das Programm zu einer einfacheren Ansicht: Cover, analoges Gerät und
ein paar große Tasten.

## Wofür ist das gut?
Auf einem handgroßen Display ist die vollständige Oberfläche zu klein zum Bedienen. Die kleine Ansicht zeigt nur das, was ein
Player im Regal braucht.

## Wann sollten Sie es nutzen?
Wenn Sie ein kleines Display an den Raspberry Pi angeschlossen haben, zum Beispiel 800×480. Auf einem solchen Bildschirm
schaltet sie sich von selbst ein.

## Schritte
1. Starten Sie das Programm auf dem Pi. Auf einem kleinen Bildschirm erscheint sofort die kleine Ansicht.
2. Wischen Sie das Gerät seitlich für ein anderes: [VU](ui:pi.machine.vu), [Band](ui:pi.machine.reel) oder
   [Vinyl](ui:pi.machine.tt).
3. Öffnen Sie das Fenster [Anzeigeeinstellungen](ui:pi.settings) über das Zahnrad.
4. Wählen Sie ein Layout: [Vollständig](ui:pi.preset.full), [Gerät und Steuerung](ui:pi.preset.machineControls) oder
   [Nur Gerät](ui:pi.preset.machine).
5. Sehen Sie die Tasten nicht, tippen Sie auf den Bildschirm. Nach einigen Sekunden verschwinden sie wieder.
6. Die Schaltfläche [Desktop](ui:pi.desktop) wechselt zur vollständigen Oberfläche.

## Was werden Sie hören?
Denselben Klang. Das ist nur das Bild auf dem Display; Ihre Klangeinstellungen laufen weiter.

## Häufige Fehler
- **Sie möchten die kleine Ansicht auch auf einem großen Display.** Wählen Sie auf dem Reiter
  [Einstellungen](ui:nav.settings) → [Allgemein](ui:dev.tabGeneral) unter [Kleines-Display-Ansicht (Pi)](ui:pi.mode.title)
  die Option [Kleines Display](ui:pi.mode.pi).
- **Sie haben das Fenster verkleinert und es schaltet nicht um.** Das Programm schaut auf die Bildschirmgröße, nicht auf die
  Fenstergröße.
- **Sie möchten eine Einstellung ändern, die hier fehlt.** Wechseln Sie zur vollständigen Oberfläche oder nutzen Sie die
  Telefon-App.

## Grenzen
- Die kleine Ansicht hat keinen EQ-Editor und keine Messung.
- Der automatische Wechsel erfolgt auf Bildschirmen bis etwa 900×540.
- Einen Pi ohne Display können Sie vom Telefon aus steuern.
