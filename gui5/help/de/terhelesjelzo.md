---
id: terhelesjelzo
title: "Auslastungsanzeige: wenn der Computer nicht nachkommt"
lang: de
group: beallitasok
order: 5
platforms: [linux, pi, windows, macos]
keywords: [Auslastung, Prozessor, Stocken, Headroom, Entlastung]
phrases: [Computer ist langsam, Prozessor überlastet, Computer wird heiß, Lüfter ist laut, Warnung wegen hoher Auslastung]
related: [torz-vagy-recseg, felmintavetelezes, hangeszkoz-puffer]
checked: 15b7bf5
source: e055facddc0d
---

**Kurz gesagt:** Zeigt, wie viel Reserve der Computer noch für den Ton hat, und schlägt beim Stocken vor, was Sie reduzieren
können.

## Wofür ist das gut?
Der Computer berechnet den Ton laufend. Wird er nicht rechtzeitig fertig, setzt die Musik aus. Der **Headroom** (die Reserve)
zeigt, wie viel Spielraum bis dahin bleibt.

## Wann sollten Sie es nutzen?
Wenn der Ton stockt oder wenn Sie auf einem schwächeren Computer wie einem Raspberry Pi viele Module eingeschaltet haben.

## Schritte
1. Starten Sie Musik. Das Programm misst nur während der Wiedergabe.
2. Öffnen Sie den Reiter [Einstellungen](ui:nav.settings) → [Abtastrate](ui:dev.tabRate) und suchen Sie die Karte
   [Auslastung](ui:la2.cardTitle).
3. Schauen Sie auf den Status: [OK](ui:la2.statusOk), [Wenig Headroom](ui:la2.statusWatch) oder
   [Überlastet](ui:la2.statusOverload).
4. Erscheint beim Stocken ein Vorschlag, können Sie ihn mit [Anwenden](ui:la2.apply) übernehmen.
5. Wenn Sie lieber etwas anderes zurücknehmen möchten, drücken Sie [Weitere Optionen…](ui:la2.moreBtn). Jede Zeile zeigt, ob
   die Änderung hörbar ist.
6. Mit [Wiederherstellen](ui:la2.restore) kehren Sie jederzeit zur alten Einstellung zurück.

## Was werden Sie hören?
Musik ohne Aussetzer statt Stocken. Manche Optionen ändern den Klang überhaupt nicht.

## Häufige Fehler
- **Es stockt, aber die Anzeige sagt OK.** Das Laufwerk oder Netzwerk kann langsam sein, oder ein anderes Programm lastet den
  Computer aus.
- **Sie lehnen jeden Vorschlag sofort ab.** Beginnen Sie mit denen, bei denen [Verändert den Klang nicht](ui:la2.impact.none)
  steht.
- **Die Warnung stört Sie.** Mit dem Schalter [Bei Tonaussetzern warnen](ui:la.setting) können Sie sie ausschalten.

## Grenzen
- Das Programm ändert nichts ohne Ihre Zustimmung. Eine Ausnahme: bei starkem, anhaltendem Stocken pausiert es das Upsampling
  des Systemaudios und sagt Ihnen Bescheid.
- Der Headroom ist eine Schätzung. Starten Sie nebenbei ein großes Programm, kann er schnell aufgebraucht sein.
