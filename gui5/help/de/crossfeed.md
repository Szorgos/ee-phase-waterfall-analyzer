---
id: crossfeed
title: "Crossfeed: natürlicherer Raum auf Kopfhörern"
lang: de
group: hangzas
order: 8
platforms: [linux, pi, windows, macos]
keywords: [Crossfeed, Kopfhörer, Stereo, Ermüdung, Raum]
phrases: [Kopfhörer ermüden schnell, müde Ohren, Klang im Kopf, zu breites Stereo auf Kopfhörern, Lautsprechergefühl mit Kopfhörern]
related: [kesz-profil-fejhallgatohoz, stereo-tools, eredeti-feldolgozott]
checked: 15b7bf5
source: f569dc825957
---

**Kurz gesagt:** Auf Kopfhörern schickt es etwas vom linken Ton ans rechte Ohr und umgekehrt, ähnlich wie bei Lautsprechern.

## Wofür ist das gut?
Bei Lautsprechern hören beide Ohren beide Boxen. Bei Kopfhörern ist das nicht so: Der linke Ton erreicht nur das linke Ohr,
der rechte nur das rechte. Musik kann dann wirken, als spiele sie mitten im Kopf, und auf Dauer ermüden. Crossfeed mildert
das ab.

## Wann sollten Sie es nutzen?
- Bei Kopfhörern und In-Ears.
- Besonders bei alten Stereoaufnahmen, bei denen ein Instrument komplett auf einer Seite spielt.

**Schalten Sie es bei Lautsprechern aus.** Dort passiert diese Mischung im Raum von selbst, und das Modul würde den Raum nur
verwischen.

## Schritte
1. Öffnen Sie die Seite [Klang](ui:view.sound) und wählen Sie das Modul [Crossfeed](ui:mod.crossfeed).
2. Schalten Sie es ein.
3. Wählen Sie eine der drei Voreinstellungen. Der dB-Wert auf den Schaltflächen zeigt die Stärke: 3,5 dB ist am schwächsten
   ([Nahfeld-Studio (600 Hz / 3.5 dB)](ui:cf.studio)), 4,5 dB ist mittel und 9,5 dB am stärksten.
4. Hören Sie ein oder zwei Titel, bevor Sie entscheiden. Wenn Sie vorher eigene Werte eingestellt hatten, bringt ein erneuter
   Klick auf die aktive Schaltfläche diese zurück.

Für eigene Werte legt [Crossfeed-Pegel (Feed Level)](ui:ctl.cfFeed) fest, wie viel Ton auf die andere Seite gelangt.
[Grenzfrequenz (Cutoff)](ui:ctl.cfFcut) bestimmt, bis zu welcher Tonhöhe das Signal übergeleitet wird.

## Was werden Sie hören?
Instrumente am Rand rücken nach innen und das Klangbild hält besser zusammen. Die Wirkung ist dezent: Anfangs merken Sie
vielleicht nur, dass das Hören weniger anstrengt.

## Häufige Fehler
- **Der Raum wirkt schmaler.** Genau das ist der Sinn, aber es kann zu viel sein. Wählen Sie die schwächere Voreinstellung.
- **Sie hören keinen Unterschied.** Probieren Sie eine alte Aufnahme, bei der Stimme oder Gitarre nur auf einer Seite spielt.
- **Es blieb bei Lautsprechern eingeschaltet.** Profile speichern die Crossfeed-Einstellung nicht, Sie müssen es also von
  Hand ein- und ausschalten.

## Grenzen
- Es macht aus Kopfhörern keine echten Lautsprecher; die Musik klingt vielleicht trotzdem nicht so, als käme sie von vorn.
- Bei einer Einkanal-Aufnahme (Mono) gibt es nichts zu mischen, weil beide Seiten gleich sind.
