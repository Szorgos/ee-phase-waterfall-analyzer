---
id: csatornak-dither
title: "Kanäle und Dither"
lang: de
group: hangzas
order: 14
platforms: [linux, pi, windows, macos]
keywords: [links, rechts, Verzögerung, Hörposition, Polarität, Dither, Bittiefe]
phrases: [eine Seite ist lauter, Ton kommt nur von links, Stimme nicht in der Mitte, ich sitze nicht mittig]
related: [stereo-tools, elso-szobameres, eredeti-feldolgozott]
checked: cad1727
source: 42789e752ecb
---

**Kurz gesagt:** Wenn Sie nicht genau in der Mitte zwischen Ihren Lautsprechern sitzen, können Sie den Klang hier wieder in
die Mitte rücken.

## Wofür ist das gut?
Dieses Modul enthält zwei Funktionen.
- **Kanäle:** Wenn Sie näher an einem Lautsprecher sitzen, erreicht Sie dessen Ton früher und lauter, sodass Stimmen zu
  dieser Seite ziehen. Verzögern Sie den näheren Lautsprecher etwas und machen ihn leiser, rückt das Bild wieder in die
  Mitte.
- **Dither:** sehr leises, gezieltes Rauschen, das Rundungsfehler der Berechnung verdeckt.

## Wann sollten Sie es nutzen?
- Nutzen Sie die Kanäle bei Lautsprechern, wenn Ihr Sitzplatz nicht mittig ist. Bei Kopfhörern brauchen Sie sie nicht.
- Nutzen Sie Dither, wenn Sie den EQ oder ein anderes Modul verwenden. Es ist freiwillig, und der Unterschied ist sehr klein.

## Den Klang in die Mitte rücken
1. Messen Sie mit einem Maßband den Abstand von Ihren Ohren zu jedem Lautsprecher.
2. Ziehen Sie den kleineren Wert vom größeren ab. Teilen Sie den Unterschied in Zentimetern durch 34,3. Das ergibt die
   nötigen Millisekunden (ms). Zum Beispiel sind 34 cm Unterschied etwa 1 ms.
3. Öffnen Sie die Seite [Klang](ui:view.sound), wählen Sie das Modul [Kanäle](ui:os.tab) und schalten Sie es ein.
4. Tragen Sie auf der Seite des **näheren** Lautsprechers die [Verzögerung](ui:ctl.osDelay) ein.
5. Verringern Sie auf derselben Seite den [Pegel](ui:ctl.osGain), bis die Stimme aus der Mitte kommt. 1–2 dB können ein guter
   Anfang sein.

## Dither einstellen
1. Lassen Sie [Bittiefe der Soundkarte](ui:ctl.osBits) auf 24, wenn Sie sie nicht kennen. Die **Bittiefe** sagt, in wie
   feinen Stufen die Soundkarte den Ton entgegennimmt.
2. Stellen Sie [Dither](ui:ctl.osDither) auf [TPDF](ui:os.ditherTpdf). Bei einer 16-Bit-Soundkarte ist
   [Rauschgeformt](ui:os.ditherShaped) besser.

## Was werden Sie hören?
Mit der richtigen Verzögerung kommt die Stimme genau von vorn. Bei normaler Lautstärke werden Sie das Dither wahrscheinlich
nicht hören.

## Häufige Fehler
- **Der Klang zieht noch weiter zu einer Seite.** Sie haben den weiter entfernten Lautsprecher verzögert. Tauschen Sie beide.
- **Der Klang ist dünn und hohl.** Sie haben auf einer Seite [Polarität umgekehrt](ui:ctl.osInvert) eingeschaltet. Das
  brauchen Sie nur, wenn ein Lautsprecherkabel verpolt angeschlossen ist.

## Grenzen
- Die Einstellung passt nur für einen Sitzplatz. Für die Person daneben kann es schlechter klingen.
- Wenn kein Modul den Klang verändert, läuft Dither von sich aus nicht.
- Die Klangqualitätsstufe „Beste“ schaltet dieses Modul von selbst mit rauschgeformtem Dither ein, aber nur, wenn hier kein
  Pegel, keine Polarität und keine Verzögerung eingestellt ist.
