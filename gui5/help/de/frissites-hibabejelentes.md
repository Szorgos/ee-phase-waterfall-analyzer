---
id: frissites-hibabejelentes
title: "Aktualisieren und ein Problem melden"
lang: de
group: kezdo
order: 12
platforms: [linux, pi, windows, macos]
keywords: [Update, Aktualisierung, neue Version, Fehler, Protokoll, Datenschutz]
phrases: [wie aktualisiere ich, gibt es eine neue Version, ich habe einen Fehler gefunden, wo melde ich ein Problem, etwas ist kaputt, das Programm hängt]
related: [nem-szol-semmi, torz-vagy-recseg]
checked: 8362dfa
source: acaf0341baee
---

**Kurz gesagt:** Wie Sie eine neue Version bekommen und wie Sie uns Bescheid geben, wenn etwas schiefläuft.

## Aktualisieren
Höchstens einmal am Tag prüft das Programm, ob es eine neue Version gibt, und meldet sich, wenn ja. Dabei wird keine Kennung
gesendet.

1. Öffnen Sie den Reiter [Einstellungen](ui:nav.settings) → [Allgemein](ui:dev.tabGeneral).
2. Drücken Sie unter [Aktualisierungen](ui:upd.section) auf [Jetzt prüfen](ui:upd.checkNow).
3. Gibt es eine neue Version, können Sie lesen, was sich geändert hat. Drücken Sie dann [Aktualisieren](ui:upd.update).
4. Der Rest hängt vom Computer ab:
   - **Windows:** Das Programm lädt den Installer herunter und prüft ihn. Bestätigen Sie die Windows-Abfrage. Aqulify
     schließt sich und startet danach neu. Beim Aktualisieren startet der Installer bei Bedarf auch den Windows-Audiodienst
     neu; der Ton setzt dann kurz aus. Schlägt das fehl, müssen Sie den Computer neu starten: Wenn Sie den Installer selbst
     starten, steht das auf seiner letzten Seite, bei einem Update aus dem Programm heraus jedoch nicht. Wirken Ihre
     Einstellungen nach einem Update nicht auf den Ton, starten Sie den Computer neu.
   - **macOS:** Das heruntergeladene Disk-Image öffnet sich. Beenden Sie Aqulify über das Symbol in der Menüleiste, ziehen
     Sie das neue Aqulify anstelle des alten in den Programme-Ordner und starten Sie es.
   - **Linux, Raspberry Pi:** Das Programm zeigt den passenden Befehl für Ihren Computer. Kopieren Sie ihn mit
     [Kopieren](ui:upd.copy) und führen Sie ihn im Terminal (Befehlszeile) aus. Auf manchen Systemen kommt die neue Version
     auch über die Systemaktualisierungen.

Unter Windows und macOS fragt das Programm vor jedem Download nach. Beim ersten Start der neuen Version erscheint einmal die
Liste [Neuigkeiten](ui:whatsNew.title).

Ihre Einstellungen und Profile bleiben erhalten.

## Ein Problem melden
1. Öffnen Sie die drei Punkte oben in der Leiste ([Weitere Aktionen](ui:ui5.moreMenu)) und wählen Sie
   [Problem melden](ui:er.reportBtn).
2. Wählen Sie, was nicht gestimmt hat.
3. Beschreiben Sie kurz, was Sie unmittelbar davor getan haben. Das hilft am meisten.
4. Schauen Sie durch, was gesendet wird; das Fenster zeigt es an. Drücken Sie dann [Senden](ui:er.sendBtn).
5. Am Ende erhalten Sie eine Referenznummer. Wenn Sie anderswo über das Problem schreiben, geben Sie sie mit an.

Ohne Internet können Sie den Bericht mit [In Datei speichern](ui:er.saveBtn) sichern.

## Welche Daten werden gesendet?
Programmversion, Systeminfos, Signalweg des Tons, Modellname der Soundkarte, die letzten Zeilen des Engine-Protokolls und
was Sie ins Feld schreiben. Kein Name, Computername, Ordnername und keine Adresse. Wir bewahren den Bericht 90 Tage lang
auf.

Der automatische, anonyme Bericht ist ein eigener Schalter: [Anonyme Fehlerberichte](ui:er.setting). Er arbeitet nur, wenn
Sie ihn einschalten, und lässt sich jederzeit abschalten.

## Häufige Fehler
- **Das Update schlägt fehl.** Drücken Sie noch einmal [Aktualisieren](ui:upd.update): die Release-Seite öffnet sich und Sie
  können es dort selbst herunterladen.
- **Sie tippen persönliche Daten in die Beschreibung.** Das Programm versucht, sie herauszufiltern, aber es ist sicherer,
  Namen, Adressen oder Passwörter gar nicht einzugeben.

## Grenzen
- Sie können kein Update starten, während Sie einen anderen Computer steuern. Führen Sie es auf dem Computer aus, auf dem
  Aqulify läuft.
