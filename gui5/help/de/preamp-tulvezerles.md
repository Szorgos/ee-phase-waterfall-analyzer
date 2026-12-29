---
id: preamp-tulvezerles
title: "Preamp und Übersteuerung"
lang: de
group: hangzas
order: 4
platforms: [linux, pi, windows, macos]
keywords: [Preamp, Pegel, Verzerrung, leiser, Clipping, Übersteuerung]
phrases: [Musik ist zu leise, mit dem Profil leiser geworden, Lautstärke fiel nach EQ ab, lauter machen]
related: [parametrikus-eq, limiter, torz-vagy-recseg]
checked: 15b7bf5
source: 7913bb3ce55b
---

**Kurz gesagt:** Der Preamp ist der Gesamtpegel des EQ. Wenn Sie etwas anheben, muss alles um diesen Betrag herunter, damit
nichts verzerrt.

## Wofür ist das gut?
Digitaler Ton hat eine Obergrenze. Alles darüber wird abgeschnitten, was zu einer rauen, knisternden Verzerrung führt. Das
nennt man **Clipping** (Übersteuerung). Die meisten modernen Aufnahmen liegen bereits nahe an der Grenze. Wenn Sie dann den
Bass im EQ um 5 dB anheben, schießen laute Stellen darüber hinaus. Der Preamp schafft vorab Platz dafür.

## Wann sollten Sie darauf achten?
- Wenn die Musik nach dem Laden eines Profils oder Ändern des EQ leiser wurde und Sie wissen möchten, warum.
- Wenn laute Stellen verzerren.

Sonst müssen Sie ihn nicht anfassen: das Programm kümmert sich darum.

## Schritte
1. Öffnen Sie die Seite [Klang](ui:view.sound) und wählen Sie das Modul [Equalizer](ui:mod.eq).
2. Schauen Sie auf den Wert [Preamp](ui:eq.preamp). Daneben steht, woher er kommt: vom Programm gesetzt, aus dem Profil oder
   von Ihnen eingetippt.
3. Um ihn richtig einzustellen, drücken Sie die Schaltfläche **Auto preamp**. Sie zeigt an, wie der neue Wert lauten wird.
4. Gleichen Sie die verlorene Lautstärke am Verstärker oder über die Systemlautstärke aus.

## Was macht das Programm von selbst?
Würde die EQ-Kurve die Grenze überschreiten, senkt das Programm den Preamp ab und schaltet zugleich das Modul
[Limiter](ui:mod.limiter) ein. Der Limiter fängt unerwartete Spitzen auf, die dennoch bleiben. Nehmen Sie die Kurve zurück,
steigt der automatische Preamp wieder an.

## Was werden Sie hören?
Die gesamte Musik wird leiser oder lauter; die Klangfarbe ändert sich nicht. War es vorher verzerrt, werden laute Stellen
sauber.

## Häufige Fehler
- **Den Preamp anheben, weil die Musik leise ist.** Das entfernt genau den nötigen Schutz, deshalb setzt das Programm ihn
  zurück. Drehen Sie stattdessen die Lautstärke höher.
- **Der Klang wirkt mit EQ schlechter.** Vielleicht ist er nur leiser. Mit der Schaltfläche [Original](ui:ab.original)
  vergleichen Sie bei gleicher Lautstärke.
- **Sie haben den EQ ausgeschaltet und es wurde plötzlich lauter.** Der Preamp gehört zum EQ und schaltet sich mit ihm aus.
  Drehen Sie die Lautstärke vorher herunter.

## Grenzen
- Die automatische Einstellung schaut nur auf die EQ-Kurve. Hebt ein anderes Modul zusätzlich an, etwa
  [Bass Enhancer](ui:mod.bass), wird das nicht mitgezählt. In diesem Fall schützt Sie der Limiter.
- Ist die Aufnahme selbst verzerrt, kann der Preamp nicht helfen.
