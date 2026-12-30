---
id: film-nezese
title: "Filme ansehen"
lang: de
group: zene
order: 7
platforms: [linux, windows, macos]
keywords: [Film, Serie, Folge, Staffel, Video, Untertitel, Tonspur, Bild, Lesezeichen, Wiederholung, Timer, kleines Fenster]
phrases: [die nächste Folge startet nicht, zwei Untertitel gleichzeitig, der Film ist zu dunkel, schwarze Balken im Bild, leise Sprache im Film, beim Einschlafen anhalten, eine Szene wiederholen, anderer Ton zum Film, größere Untertitel]
related: [billentyuk, video-kesik, sor-es-lejatszo, kompresszor]
checked: 049115a
source: 4bbbbe7155c3
---

**Kurz gesagt:** Filme laufen auf der Seite [Aktuelle Wiedergabe](ui:nav.cover), und EQ und Korrektur wirken auch auf deren Ton. Alles andere steckt hinter den Knöpfen im Bild.

## Schritte
1. Öffnen Sie den Film mit dem Knopf [Öffnen](ui:video.open) in der unteren Leiste oder ziehen Sie ihn auf das Fenster.
2. Bewegen Sie die Maus über das Bild: Die Knöpfe erscheinen. Nach ein paar Sekunden verschwinden sie.
3. Klicken Sie auf einen Knopf und stellen Sie auf seiner Seite ein, was Sie möchten. Esc schließt die Seite.

Es sind nur die Zeilen zu sehen, die Ihr Computer und die Engine beherrschen.

## Eine Serie ansehen
- **Klicken Sie auf eine Folge:** Auch die anderen Filme des Ordners kommen der Reihe nach in die [Wiedergabeliste](ui:queue.title).
- **Am Ende startet die nächste von selbst,** wenn die Dateinamen zeigen, dass sie dieselbe Serie fortsetzt: zum Beispiel S01E02, 1x02 oder „Folge 2“. In den letzten zehn Sekunden zeigt eine Karte in der Bildecke, was kommt. [Jetzt abspielen](ui:video.playNow) startet sie sofort; nach [Abbrechen](ui:common.cancel) hält das Programm am Ende dieser Folge an. Bei einzelnen Filmen hält es am Ende immer an.
- **Jederzeit weiterschalten:** mit den Knöpfen [Nächster](ui:np.next) und [Vorheriger](ui:np.prev) oder mit Umschalt+N und Umschalt+P.
- **Die Sprache von Ton und Untertiteln bleibt:** Was Sie bei einer Folge wählen, gilt auch für die anderen, wenn es dort eine solche Spur gibt.

## Untertitel
- **Aussehen:** Wählen Sie einen von drei fertigen Stilen, oder stellen Sie mit [Eigener](ui:video.st.custom) Schrift, Farbe, Umriss und Hintergrund selbst ein. Das Aussehen gilt für alle Filme; formatierte Untertitel behalten ihr eigenes.
- **[Zweiter Untertitel](ui:video.sub2):** zwei Sprachen gleichzeitig. Bilduntertitel gehen nicht als zweite.
- **[Untertitel lesen](ui:video.read):** der Text des Films als Liste, mit Suche. Klicken Sie auf eine Zeile, und der Film springt dorthin. Bei langen Filmen lädt der Text nach und nach. Bricht das ab, starten Sie es mit dem Knopf [Erneut](ui:chart.retry) neu. Bilduntertitel haben keinen lesbaren Text.
- **[Nach Gehör ausrichten](ui:video.alignTitle):** Wenn die Untertitel nicht passen, klicken Sie auf die Zeile, die Sie gerade hören.

## Tonspur
- **[Nachtmodus](ui:video.night):** Leise Sprache wird lauter, Explosionen werden leiser. Das macht das Modul [Kompressor](ui:mod.compressor). War der [Limiter](ui:mod.limiter) aus, schaltet das Programm ihn ein, damit der Ton nicht verzerrt. Der Modus gilt für alle Filme und ändert Ihre eigenen Kompressor-Einstellungen nicht. Verstellen Sie während eines Films den Kompressor, schaltet er sich aus.
- **[Eigene Tondatei zum Film…](ui:video.audioFile):** zum Beispiel eine andere Sprache aus einer anderen Datei. Das X bringt den Ton des Films zurück. Das Programm nimmt die Datei bei diesem Film auch beim nächsten Mal. Bei einer MP3-Datei kann der Ton etwa 25 Millisekunden zu spät kommen; stört Sie das, gleichen Sie es in der Zeile [Ton zu spät / zu früh](ui:video.audioDelay) aus.
- **[Kanäle](ui:os.tab):** unter [Weitere Einstellungen](ui:eq.moreMenu). Bei zweisprachigen Filmen wählen Sie hier die linke oder die rechte Seite. Sie können die Seiten auch tauschen oder [Mono](ui:video.ch.mono) wählen. Bei Mehrkanalton ist dieser Teil nicht zu sehen.
- **[Ton zu spät / zu früh](ui:video.audioDelay):** nur bei fehlerhaften Filmen oder einer eigenen Tondatei nötig, die eigene Verzögerung gleicht das Programm selbst aus.

## Bild
- **[Schwarze Balken abschneiden](ui:video.crop):** entfernt schwarze Ränder, die Teil des Bildes sind.
- **[Bild feinabstimmen](ui:video.fine):** Helligkeit, Kontrast, Sättigung und Gamma. Die [Vorher-/Nachher-Linie](ui:video.compareLine) zeigt links das Original, rechts Ihre Einstellung und hält den Film so lange an. Die Linie lässt sich ziehen.
- **[Für diesen Film merken](ui:video.keepPicture):** Ohne das gilt die Feinabstimmung nur bis zum Ende des Films.

## Kapitel und Lesezeichen
[Lesezeichen hier](ui:video.markHere) merkt sich die Stelle. Die Lesezeichen stehen mit Bild unter dem Knopf [Kapitel](ui:video.chapters); Sie können sie umbenennen und löschen. Auf der Zeitleiste zeigt sie eine kleine Raute.

## Mehr
- **[Kleines Fenster](ui:video.mini):** Der Film läuft in einem kleinen eigenen Fenster über den anderen Programmen; mit dem Knopf an der Stelle des Bildes holen Sie ihn zurück. Auf manchen Linux-Desktops kann es nicht oben bleiben, dann sagt das Programm das.
- **[Abschnitt wiederholen](ui:video.loop):** Der erste Klick ist der Anfang des Abschnitts, der zweite sein Ende. Die beiden Griffe auf der Zeitleiste lassen sich ziehen. Der dritte Klick beendet es. Das Programm merkt sich den Abschnitt nicht.
- **[Einschlaftimer](ui:video.sleep):** Nach der gewählten Zeit hält die Wiedergabe an. Eine Minute vorher kommt ein Hinweis, und mit einem Knopf verlängern Sie.
- **[Am Filmende anhalten](ui:video.stopAtEnd):** Der nächste Titel der Warteschlange startet nicht.
- **Tasten während des Films:** Leertaste: Pause, ← und →: 5 Sekunden, F: Vollbild, K: kleines Fenster, C: Untertitel, D: zweiter Untertitel, T: Untertitel lesen, E: Vorher / Nachher, N: Nachtmodus, J: Lesezeichen, R: Wiederholung, M: Stummschaltung, S: Schnappschuss.
- Alle lassen sich auf der Seite [Einstellungen](ui:nav.settings) → [Tastenkürzel](ui:keys.title) ändern.

## Häufige Fehler
- **Die nächste Folge startet nicht.** Die Reihenfolge geht aus den Dateinamen nicht hervor, oder eine Folge fehlt. Der Knopf [Nächster](ui:np.next) funktioniert auch dann.
- **Der schwarze Balken bleibt.** Ist der Film breiter als der Bildschirm, gehört der Balken nicht zum Film. In der Zeile [Seitenverhältnis](ui:video.aspect) hilft [Füllen](ui:video.aspect.fill), dabei gehen aber die Bildränder verloren.
- **Der zweite Untertitel steht oben.** Ist der erste formatiert oder ein Bild, würden sich beide verdecken.
- **Es läuft wieder der Ton des Films.** Die eigene Tondatei wurde verschoben oder gelöscht.
- **Unter Linux läuft ein Film mit 60 Bildern pro Sekunde nicht flüssig genug.** In der älteren X11-Sitzung können einzelne Bilder ausfallen, der Ton bleibt dabei synchron. In einer Wayland-Sitzung kann es flüssiger sein.

## Video auf dem Mac
- Video auf dem Mac ist noch experimentell. Es braucht ein eigenes Paket; Musik spielt auch ohne.
- Fehlt das Paket, zeigt die Schaltfläche [Paket besorgen…](ui:video.pkg.get), was zu tun ist. Später finden Sie es unter [Einstellungen](ui:nav.settings) → [Player](ui:dev.tabPlayer).
- **Der Film startet nicht, und die Meldung nennt die Frequenzweiche.** Die aktive Frequenzweiche wirkt nicht auf den Filmton, deshalb bekäme der Hochtöner auch die tiefen Töne. Schließen Sie zuerst einen Breitbandlautsprecher oder Kopfhörer an, und wählen Sie ihn auch als Systemausgang. Schalten Sie die Frequenzweiche erst danach aus.

## Grenzen
- Lesezeichen und gemerkte Einstellungen gibt es nur auf diesem Computer.
- Bei Filmen von einer Netzwerkadresse bleiben Lesezeichen nur bis zum Schließen des Programms, und Einstellungen merkt es sich nicht. Ihre Untertitel lassen sich nicht vollständig lesen, und schwarze Balken sucht das Programm dort nicht.
- Die Einstellungen verändern die Filmdatei nicht.
