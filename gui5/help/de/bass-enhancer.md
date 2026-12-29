---
id: bass-enhancer
title: "Bass Enhancer: mehr Bass aus kleinen Lautsprechern"
lang: de
group: hangzas
order: 10
platforms: [linux, pi, windows, macos]
keywords: [Bass, Tiefen, Laptop, kleine Lautsprecher, Obertöne]
phrases: [zu wenig Bass, mehr Bass, kleine Lautsprecher haben keinen Bass, dünner Klang am Laptop]
related: [loudness, parametrikus-eq, limiter]
checked: 15b7bf5
source: 5cce88beb2d8
---

**Kurz gesagt:** Er fügt Töne hinzu, durch die Ihre Ohren tieferen Bass wahrnehmen, als der Lautsprecher eigentlich spielen
kann.

## Wofür ist das gut?
Ein kleiner Lautsprecher kann die tiefsten Töne nicht wiedergeben. Erzwingt man sie mit dem EQ, scheppert er nur. Der Bass
Enhancer macht etwas anderes: Er fügt leise **Obertöne** über dem Bass hinzu. Das sind höhere „Verwandte“ des tiefen Tons,
die ein kleiner Lautsprecher spielen kann. Ihr Gehirn ergänzt damit den fehlenden Bass.

## Wann sollten Sie es nutzen?
- Bei Laptops, kleinen Tischlautsprechern und Monitorboxen.
- Bei Kopfhörern, denen Bass fehlt.

Bei großen Lautsprechern oder einem Subwoofer brauchen Sie es nicht.

## Schritte
1. Öffnen Sie die Seite [Klang](ui:view.sound), wählen Sie das Modul [Bass Enhancer](ui:mod.bass) und schalten Sie es ein.
2. Spielen Sie einen Titel, bei dem man den Bass gut hört.
3. Erhöhen Sie langsam [Stärke](ui:ctl.bassAmount). 3–6 dB können ein guter Anfang sein.
4. [Wirkungsbereich](ui:ctl.bassScope) legt fest, bis zu welcher Höhe Töne noch als Bass zählen. Standard ist 100 Hz; bei
   kleinen Lautsprechern können Sie den Wert etwas erhöhen.
5. Wechseln Sie zwischen [Verarbeitet](ui:ab.processed) und [Original](ui:ab.original).

## Weitere Einstellungen
- [Obertöne](ui:ctl.bassHarmonics) – wie viele Obertöne erzeugt werden. Mehr klingt rauer.
- [Mischung](ui:ctl.bassBlend) – der Charakter der Obertöne. Lassen Sie es auf 0, wenn Sie keinen Unterschied hören.
- [Boden (Floor)](ui:ctl.bassFloorActive) – lässt Töne darunter weg. Bei kleinen Lautsprechern lohnt sich das Einschalten.
- [Nur Obertöne hören (Listen)](ui:ctl.bassListen) – Sie hören nur das, was das Modul hinzufügt. Praktisch beim Einstellen;
  danach wieder ausschalten.

## Was werden Sie hören?
Volleren Bass, dem man leichter folgen kann. Das allertiefste Grollen bringt er nicht, weil der Lautsprecher es nicht spielen
kann.

## Häufige Fehler
- **Sie haben es eingeschaltet und nichts änderte sich.** Die Stärke steht noch auf 0 dB.
- **Ein dröhnender, rauer Klang.** Es ist zu viel. Verringern Sie die Stärke.
- **Sie hören nur einen seltsamen, dünnen Klang.** [Nur Obertöne hören (Listen)](ui:ctl.bassListen) blieb eingeschaltet.
- **Laute Stellen verzerren.** Die Anhebung addiert sich zu der des EQ. Schalten Sie das Modul [Limiter](ui:mod.limiter) ein
  und verringern Sie die Stärke.

## Grenzen
- Er färbt den Klang absichtlich: Er fügt der Musik etwas hinzu, das nicht auf der Aufnahme ist.
- Gegen einen dröhnenden Raum hilft er nicht und kann es verschlimmern. Dafür brauchen Sie eine Raummessung.
