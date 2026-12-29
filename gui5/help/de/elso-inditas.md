---
id: elso-inditas
title: "Erster Start: Was ist wo?"
lang: de
group: kezdo
order: 1
platforms: [linux, pi, windows, macos]
keywords: [Erste Schritte, Reiter, Sprache, Design, Berechtigung, Engine]
phrases: [wie fange ich an, gerade installiert, was macht dieses Programm, wo finde ich alles]
related: [kesz-profil-fejhallgatohoz, zenelejatszas, nem-szol-semmi]
checked: cad1727
source: 997891f0c937
---

**Kurz gesagt:** Aqulify verbessert und formt die Musik auf Ihrem Computer und bringt einen eigenen Musikplayer mit.

## Wofür ist das gut?
Es besteht aus zwei Teilen. Der eine ist das Fenster, das Sie sehen. Der andere ist die **Engine**, die im Hintergrund am
Ton arbeitet, auch wenn das Fenster geschlossen ist. Läuft die Engine nicht, wirken die Einstellungen nicht auf den Ton.

## Wann sollten Sie das lesen?
Wenn Sie das Programm zum ersten Mal sehen oder etwas darin nicht finden.

## Schritte
1. Schauen Sie oben rechts auf den Status der Engine. Steht dort „Engine“ mit einer Versionsnummer, ist alles in Ordnung.
2. Erlauben Sie den Zugriff auf den Ton, wenn das System fragt. Das unterscheidet sich je nach Computer:
   - **Linux, Raspberry Pi:** in den Toneinstellungen des Systems sollte **Aqulify** als Ausgang gewählt sein.
   - **Windows:** der Installer richtet alles ein. Wenn Sie eine neue Soundkarte anschließen, meldet das Programm, falls sie
     getrennt aktiviert werden muss.
   - **macOS 14.2 oder neuer:** erlauben Sie beim ersten Start die Aufnahme des Systemaudios. Ältere macOS-Versionen brauchen
     außerdem ein kostenloses virtuelles Audiogerät (ein Programm, das wie eine Soundkarte aussieht); Aqulify zeigt seinen
     Namen. Hat Ihr Ausgang auch ein Mikrofon (wie ein USB-Headset) oder nutzen Sie das virtuelle Gerät, ist auch die
     Mikrofon-Berechtigung nötig. Aqulify nimmt dafür nichts vom Mikrofon auf.
3. Wählen Sie oben in der Leiste unter [Sprache](ui:ui5.language) Ihre Sprache.
4. Starten Sie Musik in einem beliebigen Programm und öffnen Sie den Reiter [Klang](ui:view.sound). Hinter der Kurve bewegt
   sich ein Bild der Musik.

## Was ist wo?
- [Klang](ui:view.sound): Klang formen, zum Beispiel mit dem Equalizer.
- [Bibliothek](ui:view.library): eigene Musik, Wiedergabelisten und Radio.
- [Aktuelle Wiedergabe](ui:nav.cover): der laufende Titel und der Weg des Tons.
- [Werkzeuge](ui:nav.tools): Suche nach Kopfhörerprofilen, Raummessung, Fernsteuerung.
- [Einstellungen](ui:nav.settings): Audiogerät, Player, Aussehen, Aktualisierungen.

Wenn Sie eine Einstellung nicht finden, tippen Sie ihren Namen in das Feld [Einstellungen suchen](ui:set.search) auf der Seite
[Einstellungen](ui:nav.settings). Die seltener gebrauchten liegen unter [Weitere Einstellungen](ui:set.more).

Sie können auch mit der Tastatur wechseln: Alt+1 bis Alt+5. Auf der Seite Klang zeigt der erste Tab die Schaltfläche
[Zur DSP-Kette springen](ui:chain.skip); Enter bringt Sie zu den Modulen. Die Seite [Werkzeuge](ui:nav.tools) öffnet dort, wo
Sie sie zuletzt verlassen haben; die Schaltfläche [Werkzeuge](ui:nav.tools) oben links führt zurück zur vollständigen Liste.

Die **Seitenleiste** am Rand des Fensters enthält die genauen Einstellungen, zum Beispiel die Liste der Klangmodule. In einem
kleinen Fenster ist sie ausgeblendet. Die Schaltfläche [Inspektor](ui:ui5.inspectorToggle) oben holt sie hervor.

## Was werden Sie hören?
Standardmäßig ändert sich nichts, bis Sie etwas einschalten. Für den Anfang macht ein Kopfhörerprofil den größten Unterschied.

## Häufige Fehler
- **Sie haben das Fenster geschlossen und der Klang änderte sich.** Beim Schließen fragt das Programm, was Sie möchten.
  Wählen Sie [Beenden](ui:close.quit), stoppt auch die Engine und der Ton kehrt zum Original zurück. Damit sie weiterläuft,
  wählen Sie unter Windows [In den Infobereich](ui:close.trayWin), unter macOS [In die Menüleiste](ui:close.trayMac) oder
  unter Linux [In den Hintergrund](ui:close.trayLinux).
- **Das Programm stellt beim Start eine Frage.** [Wiederherstellen](ui:restore.restore) holt Ihre letzten Einstellungen zurück;
  [Standardwerte](ui:restore.default) startet mit allem ausgeschaltet.

## Grenzen
- Unter Linux braucht der Betrieb im Hintergrund einen Desktop mit Symbolbereich (Tray). Ohne ihn können Sie nur beenden.
