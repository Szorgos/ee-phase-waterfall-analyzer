---
id: eredeti-feldolgozott
title: "Original und verarbeiteten Klang vergleichen"
lang: de
group: hangzas
order: 18
platforms: [linux, pi, windows, macos]
keywords: [Vergleich, A/B, Original, Verarbeitet, Lautstärke, Gehör]
phrases: [mit und ohne vergleichen, Unterschied hören, wie klang es ursprünglich, vorher und nachher]
related: [parametrikus-eq, preamp-tulvezerles, magic-touch]
checked: 15b7bf5
source: 2f6322ba2706
---

**Kurz gesagt:** Eine Taste schaltet zwischen korrigiertem und ursprünglichem Klang um, bei gleicher Lautstärke.

## Wofür ist das gut?
Unsere Ohren gewöhnen sich schnell an Neues und finden fast immer das Lautere besser. Deshalb ist es aus dem Gedächtnis
schwer zu beurteilen, ob eine Einstellung wirklich hilft. Der Vergleich leistet zweierlei: Er schaltet sofort um und gleicht
die Lautstärke an.

## Wann sollten Sie es nutzen?
Nach jeder neuen Einstellung: wenn Sie ein Profil laden, den EQ ändern oder ein neues Modul einschalten.

## Schritte
1. Spielen Sie Musik, die Sie gut kennen. Ein Titel mit Gesang, der nicht zu überladen ist, eignet sich am besten.
2. Öffnen Sie die Seite [Klang](ui:view.sound).
3. Für den EQ stehen die Schaltflächen [Verarbeitet](ui:ab.processed) und [Original](ui:ab.original) in der oberen Zeile.
4. Schalten Sie bei derselben Musikstelle einige Male hin und her, zum Beispiel alle 10–15 Sekunden.
5. Achten Sie nacheinander auf je eine Sache: zuerst den Bass, dann die Stimme, dann die Höhen.
6. Wenn Sie fertig sind, lassen Sie es auf [Verarbeitet](ui:ab.processed).

Mehrere Module haben eigene Tasten dieser Art: [Convolver](ui:mod.convolver), [Loudness](ui:mod.loudness),
[Bass Enhancer](ui:mod.bass), [Stereo Tools](ui:mod.stereo), [Mono](ui:mod.mono) und [Magic Touch](ui:mod.magic). Sie
schalten nur ihr eigenes Modul um.

## Was werden Sie hören?
Nur das, was dieses Modul verändert. Hören Sie keinen Unterschied, ist das auch eine Antwort: vielleicht brauchen Sie die
Einstellung nicht.

## Vergleichen oder ausschalten?
Wenn Sie den EQ mit seinem Schalter ausschalten, springt auch die Lautstärke, weil die abgesenkte Gesamtverstärkung (Preamp)
mit ausgeht. Das Original ist dann lauter und wirkt leicht besser. Für einen fairen Vergleich nutzen Sie die beiden Tasten,
nicht den Schalter.

## Häufige Fehler
- **Sie können die Tasten nicht anklicken.** Das Modul ist ausgeschaltet, es gibt also nichts zu vergleichen.
- **Der EQ hat keine Wirkung.** Vielleicht blieb er auf [Original](ui:ab.original) stehen.
- **Zu schnell entscheiden.** Hören Sie ein neues Profil mindestens eine halbe Stunde lang, bevor Sie es verwerfen.

## Grenzen
- „Original“ heißt hier: ohne dieses eine Modul. Andere eingeschaltete Module arbeiten weiter.
- [Crossfeed](ui:mod.crossfeed), [Autogain](ui:mod.autogain), [Limiter](ui:mod.limiter) und [Kanäle](ui:os.tab) haben keine
  solchen Tasten; nutzen Sie dort die Schalter zum Ausprobieren.
