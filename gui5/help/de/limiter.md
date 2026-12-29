---
id: limiter
title: "Limiter: Schutz vor Spitzen"
lang: de
group: hangzas
order: 13
platforms: [linux, pi, windows, macos]
keywords: [Limiter, Spitze, Verzerrung, True Peak, Schutz]
phrases: [Spitzen zu hoch, verzerrt an lauten Stellen, Lautsprecher schützen, Clipping Anzeige]
related: [preamp-tulvezerles, torz-vagy-recseg, bass-enhancer]
checked: 15b7bf5
source: 86c13443b472
---

**Kurz gesagt:** Wenn der Ton für einen Augenblick zu groß wäre, dreht der Limiter ihn schnell herunter, damit nichts
verzerrt.

## Wofür ist das gut?
Digitaler Ton hat eine Obergrenze. Alles darüber wird mit einem Knacken abgeschnitten. Der Limiter schaut ein Stück voraus,
senkt den Pegel vor der Spitze sanft ab und lässt danach wieder los. Er wirkt wie ein **Sicherheitsnetz**.

## Wann sollten Sie es nutzen?
- Wenn Sie im EQ, im [Bass Enhancer](ui:mod.bass) oder in einem anderen Modul etwas anheben.
- Wenn laute Stellen verzerren.

Oft schalten Sie ihn gar nicht selbst ein: wenn das Programm den Preamp wegen einer Anhebung absenkt, startet es den Limiter
gleich mit.

## Schritte
1. Öffnen Sie die Seite [Klang](ui:view.sound), wählen Sie das Modul [Limiter](ui:mod.limiter) und schalten Sie es ein.
2. Lassen Sie alles andere auf den Standardwerten. [Schwellenwert](ui:ctl.limThreshold) steht auf −1 dB: darunter hält er die
   Spitzen.
3. Spielen Sie laute Musik und beobachten Sie die Absenkungsanzeige. Bewegt sie sich selten und nur wenig, ist alles gut.
4. Arbeitet er ständig, verstellen Sie nicht den Limiter, sondern verringern Sie die Anhebung oder den Preamp.

## Weitere Einstellungen
- [Oversampling](ui:ctl.limOvs) – die Standardeinstellung **True Peak** achtet auch auf Spitzen, die erst im DAC zwischen
  zwei Datenwerten entstünden. Der **DAC** ist das Bauteil, das aus Daten ein hörbares Signal macht.
- [Lookahead](ui:ctl.limLookahead) – wie weit er vorausschaut. Um dieselbe Zeit verzögert sich der Ton; Standard sind 5 ms,
  die man nicht bemerkt.
- [Einschwingzeit (Attack)](ui:ctl.limAttack) und [Ausklingzeit (Release)](ui:ctl.limRelease) – wie schnell er zugreift und
  wieder loslässt.
- [ALR (automatische Pegelregulierung)](ui:ctl.limAlr) – bremst auch lange laute Passagen. Standardmäßig aus.
- **Gain Boost** – dreht die Musik bis zum Schwellenwert hoch. Musik wird lauter, aber flacher; lassen Sie es aus.

## Was werden Sie hören?
Bei guter Einstellung nichts. Arbeitet er viel, wird die Musik flacher oder ihr Pegel „atmet“ bei den Trommelschlägen.

## Häufige Fehler
- **Den Limiter zum Lautermachen nutzen.** Das nimmt der Musik die Lebendigkeit. Nutzen Sie für die Lautstärke den
  Verstärker.
- **Die Verzerrung bleibt.** Vielleicht verzerrt die Aufnahme oder der Lautsprecher selbst. Drehen Sie den Verstärker leiser
  und hören Sie noch einmal hin.

## Grenzen
- Er schützt nicht Ihr Gehör: Lautsprecher können trotzdem gefährlich laut spielen.
- Ab einer Abtastrate von 176,4 kHz prüft er nicht getrennt auf Spitzen zwischen zwei Datenwerten.
