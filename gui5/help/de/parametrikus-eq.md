---
id: parametrikus-eq
title: "Parametrischer EQ"
lang: de
group: hangzas
order: 1
platforms: [linux, pi, windows, macos]
keywords: [EQ, Equalizer, Band, Bass, Höhen, Q]
phrases: [Klang ändern, Equalizer, Klang ist zu scharf, zu viele Höhen, schrille Höhen, dumpfer Klang, Stimmen hervorheben]
related: [preamp-tulvezerles, kesz-profil-fejhallgatohoz, eq-szuromodok, grafikon-kezelese]
checked: 15b7bf5
source: 7f93dd159f18
---

**Kurz gesagt:** Mit dem EQ (Equalizer) können Sie einen bestimmten Teil des Klangs lauter oder leiser stellen.

## Wofür ist das gut?
Wenn der Bass dröhnt, die Höhen scharf sind oder Stimmen dumpf klingen, können Sie hier nachhelfen. „Parametrisch“ heißt,
dass Sie festlegen, wo sich der Klang ändert, um wie viel und wie breit die Änderung ist. Eine solche Änderung heißt **Band**.

## Wann sollten Sie es nutzen?
- Um kleine Anpassungen am Klang Ihrer Kopfhörer oder Lautsprecher vorzunehmen.
- Wenn Sie ein Profil geladen haben, aber etwas mehr Bass oder etwas weniger Höhen möchten.

Bei Kopfhörern starten Sie am besten mit einem fertigen Profil. Bei Lautsprechern im Raum messen Sie zuerst und passen dann
von Hand an.

## Schritte
1. Öffnen Sie die Seite [Klang](ui:view.sound) und wählen Sie das Modul [Equalizer](ui:mod.eq).
2. Doppelklicken Sie auf die Kurve an der Stelle, die Sie ändern möchten. Ein neues Band erscheint und der EQ schaltet sich
   ein.
3. Ziehen Sie den Punkt nach oben (lauter) oder unten (leiser). Seitlich ziehen wählt einen anderen Tonbereich.
4. **Q** legt die Breite fest. Eine kleine Zahl ist eine breite Änderung, eine große Zahl eine schmale. Ein Doppelklick auf
   einen Regler des Bands setzt ihn auf den Standard zurück, etwa 0 dB.
5. Hören Sie hin und wechseln Sie dann zwischen [Verarbeitet](ui:ab.processed) und [Original](ui:ab.original).

2–3 dB können ein guter Anfang sein; entscheiden Sie nach Gehör. dB ist die Einheit für Lautstärkeunterschiede. Die
Schaltfläche [Löschen](ui:band.delete) entfernt ein unerwünschtes Band; das lässt sich einige Sekunden lang rückgängig
machen. Die [Bandtabelle](ui:eq.table) unter dem Diagramm zeigt die Bänder auch als Zahlen; sie öffnet sich mit dem ersten
Band von selbst.

## Welcher Bandtyp macht was?
Wählen Sie aus der Liste [Typ:](ui:band.type) in den Bandeinstellungen. Meist brauchen Sie diese:
- **Bell** – hebt einen Bereich an oder senkt ihn ab. Das ist die übliche Wahl.
- **Lo-shelf** – der gesamte Bass zusammen, unterhalb des gewählten Punkts.
- **Hi-shelf** – die gesamten Höhen zusammen, oberhalb des gewählten Punkts.
- **Hi-pass** – schneidet alles unterhalb des Punkts ab. **Lo-pass** schneidet alles darüber ab.

## Was werden Sie hören?
Die Klangfarbe ändert sich. Um 100 Hz liegt die Fülle des Basses, von 1 bis 4 kHz die Klarheit von Stimmen und Sprache, und
über 8 kHz der Glanz. (Hz gibt die Tonhöhe an: kleine Zahlen sind tief, große hoch.) Diese Werte sind Richtwerte.

## Häufige Fehler
- **Alles nach oben ziehen.** Lauter wirkt anfangs besser. Senken Sie lieber das ab, was stört.
- **Die Musik wurde leiser.** Das ist Absicht. Würde eine Anhebung verzerren, senkt das Programm den Gesamtpegel.
- **Sie haben Angst, das Profil zu verderben.** Wenn Sie ein heruntergeladenes oder importiertes Profil ändern, legt das
  Programm ein neues an, dessen Name auf „– custom“ endet. In einem eigenen Profil speichert es die Änderung jedoch
  automatisch. Speichern Sie vor dem Experimentieren unter einem neuen Namen.
- **Nur eine Seite ändert sich.** Sie haben [Getrennt L / R](ui:eq.splitBtn) im Menü
  [Weitere Einstellungen](ui:eq.moreMenu) eingeschaltet, sodass linke und rechte Seite eigene Bänder haben. Die Schaltfläche
  [Verknüpfen…](ui:eq.mergeBtnDots) übernimmt die Bänder der linken Seite für beide.

## Grenzen
- Sie können bis zu 32 Bänder anlegen.
- Der EQ kann keinen Raumhall entfernen und keinen Bass erzeugen, den ein Lautsprecher nicht spielen kann.
- Über 384 kHz Abtastrate arbeitet der EQ nicht und das Signal geht unverändert durch. Solche Dateien sind sehr selten.
