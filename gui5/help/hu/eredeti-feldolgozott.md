---
id: eredeti-feldolgozott
title: "Az eredeti és a feldolgozott hang összevetése"
lang: hu
group: hangzas
order: 18
platforms: [linux, pi, windows, macos]
keywords: [összehasonlítás, A/B, eredeti, feldolgozott, hangerő, Hallod]
phrases: [összehasonlítani javítással és nélküle, hallani a különbséget, milyen volt eredetileg, ki be kapcsolás összehasonlítás]
related: [parametrikus-eq, preamp-tulvezerles, magic-touch]
checked: 15b7bf5
---

**Röviden:** egy gombbal váltogathatsz a javított és az eredeti hang között, azonos hangerőn.

## Mire jó?
A fülünk gyorsan megszokja az újat, és a hangosabbat szinte mindig jobbnak hallja. Ezért nehéz emlékezetből eldönteni, hogy
egy beállítás tényleg javít-e. Az összevetés két dolgot tesz: azonnal vált, és a két hangot egyforma hangerőre hozza.

## Mikor használd?
Minden új beállítás után: profil betöltésekor, EQ-állításkor, vagy ha új modult kapcsolsz be.

## Lépések
1. Indíts el egy jól ismert zenét. Énekes, nem túl zsúfolt szám a legjobb.
2. Nyisd meg a [Hangzás](ui:view.sound) lapot.
3. Az EQ-hoz a felső sorban találod a [Feldolgozott](ui:ab.processed) és az [Eredeti](ui:ab.original) gombot.
4. Válts közöttük néhányszor, ugyanannál a résznél, például 10–15 másodpercenként.
5. Egyszerre egy dologra figyelj: előbb a basszusra, aztán az énekre, végül a magasakra.
6. A végén hagyd a [Feldolgozott](ui:ab.processed) álláson.

Több modulnak saját ilyen gombja van: [Convolver](ui:mod.convolver), [Loudness](ui:mod.loudness),
[Bass Enhancer](ui:mod.bass), [Stereo Tools](ui:mod.stereo), [Mono](ui:mod.mono) és [Magic Touch](ui:mod.magic). Ezek csak a
saját moduljukat váltják át.

## Mit hallasz tőle?
Csak azt, amit az adott modul változtat. Ha nem hallasz különbséget, az is válasz: a beállításra talán nincs szükséged.

## Összevetés vagy kikapcsolás?
Ha az EQ-t a kapcsolójával kapcsolod ki, a hangerő is ugrik, mert az alaphangerő-csökkentés (Preamp) is kikapcsol. Az eredeti
ilyenkor hangosabb, és jobbnak tűnhet. A tisztességes összehasonlításhoz ezért a két gomb való, nem a kapcsoló.

## Gyakori hibák
- **A gombok nem kattinthatók.** Az a modul ki van kapcsolva, nincs mit összehasonlítani.
- **Nem hat az EQ.** Lehet, hogy az [Eredeti](ui:ab.original) álláson maradt.
- **Túl gyorsan döntesz.** Egy új profilt hallgass legalább fél óráig, mielőtt elveted.

## Korlátok
- Az „eredeti” itt azt jelenti: az adott modul nélkül. A többi bekapcsolt modul továbbra is szól.
- A [Crossfeed](ui:mod.crossfeed), az [Autogain](ui:mod.autogain), a [Limiter](ui:mod.limiter) és a [Csatornák](ui:os.tab)
  modulnak nincs ilyen gombja; ezeket a kapcsolójukkal próbálhatod.
