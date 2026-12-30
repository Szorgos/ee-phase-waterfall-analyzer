---
id: kizarolagos-mod-asio
title: "Exklusivmodus und ASIO"
lang: de
group: beallitasok
order: 2
platforms: [linux, pi, windows, macos]
keywords: [exklusiv, WASAPI, ALSA, hog mode, ASIO, DAC]
phrases: [Browser ist stumm, andere Programme haben keinen Ton, Soundkarte allein nutzen, Systemmixer umgehen]
related: [hangeszkoz-puffer, dsd, most-szol-jelut, nem-szol-semmi]
checked: 15b7bf5
source: a6bf38ae7db5
---

**Kurz gesagt:** Der eingebaute Player nutzt die Soundkarte direkt und allein, sodass das System den Ton nicht anfasst.

## Wofür ist das gut?
Normalerweise mischt der Computer den Ton aller Programme und wandelt die Musik dabei eventuell um. Der Exklusivmodus
überspringt das: die Datei spielt mit ihrer eigenen Abtastrate.

## Wann sollten Sie es nutzen?
Mit einem externen DAC und eigener Musik, wenn Sie keinen Ton aus anderen Programmen brauchen. Für den Alltag ist es nicht
nötig.

## Schritte
1. Wählen Sie den DAC auf dem Reiter [Einstellungen](ui:nav.settings) → [Gerät](ui:dev.tabDevice).
2. Öffnen Sie den Reiter [Player](ui:dev.tabPlayer).
3. Schalten Sie den Exklusivmodus ein. Sein Name hängt vom System ab, beginnt aber mit „Exklusivmodus“ oder „Exklusiver
   Modus“.
4. Starten Sie einen Titel und schauen Sie auf den Signalweg: dort steht, ob es geklappt hat.

## ASIO (nur Windows)
**ASIO** ist der eigene Weg des DAC-Herstellers zur Soundkarte.
1. Installieren Sie den Treiber von der Website des Herstellers.
2. Schalten Sie auf dem Reiter [Player](ui:dev.tabPlayer) die Option
   [ASIO-Ausgabe (über den Treiber des DAC-Herstellers)](ui:ao.asio) ein.
3. Gibt es mehrere, wählen Sie Ihren aus der Liste [ASIO-Treiber](ui:ao.asioDriver).

## Was werden Sie hören?
Meist keinen Unterschied. Der Vorteil ist, dass Sie wissen, dass unterwegs niemand den Ton umwandelt.

## Häufige Fehler
- **Der Browser ist stumm.** Das gehört dazu: solange der Player die Soundkarte belegt, kann kein anderes Programm darauf
  spielen.
- **Es startet nicht.** Ein anderes Programm nutzt das Gerät, oder das Gerät unterstützt die Abtastrate der Datei nicht. Die
  Musik spielt dann normal weiter. Unter Windows pausiert sie stattdessen, wenn sie so lauter sein könnte; bei ASIO pausiert
  sie immer. Das Programm zeigt den Grund, und die Taste „Wiedergabe“ versucht es erneut.
- **Der Lautstärkeregler tut nichts.** Ändern Sie unter Windows [Lautstärke im Exklusivmodus](ui:ao.exclVol) auf
  [Digital (Standard)](ui:ao.exclVolDigital).

## Grenzen
- Gilt nur für den eingebauten Player, nicht für Browser oder andere Programme.
- Bei einem Bluetooth-Gerät lohnt es sich nicht, weil es den Ton ohnehin komprimiert.
- Unter Linux und macOS wirkt die Änderung ab dem nächsten Titel.
