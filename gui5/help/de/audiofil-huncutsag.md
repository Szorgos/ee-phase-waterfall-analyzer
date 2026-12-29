---
id: audiofil-huncutsag
title: "Audiophile indulgence: Was warten kann, wartet"
lang: de
group: beallitasok
order: 20
platforms: [linux, pi, windows, macos]
keywords: [RAM-Wiedergabe, Speicher sperren, mlock, VirtualLock, Echtzeit-Audiothread, Priorität des Audiothreads, SCHED_FIFO, MMCSS, pausierte Grafiken, Hintergrundarbeit, NAS, audiophil]
phrases: [Musik aus dem Speicher abspielen, Grafik ist pausiert, Spektrum verschwunden, weniger Last beim Hören]
related: [grafikon-kezelese, kizarolagos-mod-asio, terhelesjelzo, zenelejatszas]
checked: 25014c61
source: 0bd04ecd2e2c
---
**Kurz gesagt:** Während Musik läuft, legt das Programm einige Arbeiten beiseite, die der Ton nicht braucht. Die
Audiosamples bleiben unangetastet.

## Wo ist es?
Ganz unten auf der Seite [Player](ui:dev.tabPlayer) unter [Einstellungen](ui:nav.settings), bei den selten benötigten
Optionen. Es heißt [Audiophile indulgence](ui:quiet.name).

## Was passiert, wenn Sie es einschalten?
- **RAM-Wiedergabe:** Der Titel wird in den Arbeitsspeicher geladen und von dort abgespielt. Sobald alles geladen ist, werden
  Festplatte oder NAS bis zum Ende des Titels nicht mehr gebraucht.
- **Vorladen vom NAS:** Auch der nächste Titel in der Warteschlange wird im Voraus geladen, sodass der Wechsel nicht auf das
  Netzwerk wartet.
- **Speicher sperren** (mlock oder deaktiviertes Swapping unter Linux, VirtualLock unter Windows): Das System wird gebeten,
  die Musik nicht vom Speicher auf die Festplatte auszulagern. Das System kann dies begrenzen.
- **Pausierte Grafiken:** Grafiken und Pegelanzeigen stehen, solange Musik läuft. Die Schaltfläche
  [Jetzt zeigen](ui:quiet.showNow) holt die Grafik zurück.

## Was auch im ausgeschalteten Zustand so läuft
- **Hintergrundarbeit:** Das automatische Einlesen der Bibliothek und die Update-Prüfung warten, bis die Musik endet, höchstens
  aber 2 Stunden. Was Sie selbst starten, läuft auch während der Musik sofort.
- **Priorität des Audiothreads:** Unter Linux fordern wir bei direkter ALSA-Ausgabe SCHED_FIFO an, unter Windows bei
  WASAPI-Ausgabe MMCSS. Unter Linux mit gemeinsam genutzter Ausgabe hat der Audiothread normale Priorität. Was das System
  zurückmeldet, steht unter dem Schalter.
- **Eigene Audio-Engine:** Unter Linux und Windows entsteht der Ton in einem eigenen Prozess, sodass das Schließen des
  Fensters ihn nicht stoppt. Unter macOS bilden Engine und Fenster eine einzige Anwendung.

## Was steht in der Zeile unter dem Schalter?
Der tatsächliche Zustand, nicht die Stellung des Schalters. Wenn das System nur einen Teil des Speichers sperren lässt oder
der Audiothread nur normale Priorität bekam, steht das dort. Der Modus wirkt nicht bei Radio, bei Ton aus anderen Programmen
oder während einer Raummessung.

## Was ist nicht enthalten?
- Isolierung von CPU-Kernen (einen Prozessorkern anderen Programmen wegnehmen).
- Änderungen an Governor und Boost (Ändern des Prozessortakts).
- Blockieren von C-States und DMA-Latenz (den Prozessor am Ruhen hindern).
- Ein PREEMPT_RT-Kernel (ein anderer Systemkernel).
- Beenden von Diensten und Abschalten des Netzwerks.

Der Grund: Wir greifen nicht in Ihr System ein. Steuerung vom Telefon, Netzwerkwiedergabe und Ihre anderen Programme laufen
weiter.

## Wenn der Titel nicht hineinpasst
Bei einer sehr großen Datei oder wenig freiem Speicher wird der Titel vom ursprünglichen Ort abgespielt. Der Rest läuft
trotzdem.

## Wofür ist es dann gut?
Weil es ein gutes Gefühl ist zu wissen, dass alles, was warten kann, bis zum Ende der Musik wartet. Eine kleine Liebhaberei.
Wir behaupten nicht, dass es besser klingt.
