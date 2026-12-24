---
id: varhato-gorbe
title: "Várható görbe: mit ígér a javítás?"
lang: hu
group: hangzas
order: 5.5
platforms: [linux, pi, windows, macos]
keywords: [várható görbe, szűrőfájl, convolver, célsáv, számított]
phrases: [mit jelent a várható felirat, mi lesz a szobámban a szűrőfájltól, nem látszik a szűrő hatása a grafikonon]
related: [celgorbe-profil, convolver, eredmeny-oldal, grafikon-kezelese]
checked: 2b20168
---

**Röviden:** a grafikon a mérésedből és a javításból kiszámolja, mit hallanál a szobában. Ez számítás, nem új mérés.

## Mire jó?
Az EQ görbéje magában csak azt mutatja, mit változtat a program. A **várható görbe** ennél többet mond: a mért szobához
hozzáadja a javítást, így látod, közelebb kerülsz-e a célhoz.

## Mi kell hozzá?
- Egy szobamérés.
- Szobához való célgörbe a grafikonon. Fejhallgatós célnál a szobamérés nem számít bele.
- Javítás: EQ-sávok, vagy egy szűrőfájl a [Convolver](ui:mod.convolver) modulban.

## Lépések
1. Nyisd meg a [Hangzás](ui:view.sound) lapot, és válaszd az [Equalizer](ui:mod.eq) modult.
2. A grafikon fölött, a [Nézet](ui:eq.viewMenu) menüben a [Cél](ui:eqTarget.btn) gombbal válassz szobához való célt.
3. Olvasd el a grafikon feliratát.

## Mit jelent a felirat?
- [Várható: mért + EQ](ui:eqTarget.expectedBadge) – a mérés és a mostani EQ-sávjaid együtt.
- [Várható: mért + szűrő (számított, nem visszamért)](ui:eqTarget.expectedConv) – a mérés és a betöltött szűrőfájl együtt.
- [Mért görbe, a szűrő hatása nélkül: ehhez a szűrőhöz nincs adat a felületen. Töltsd be újra a szűrőfájlt, és megjelenik a várható görbe.](ui:eqTarget.expectedConvNoData)
  – a szűrő ettől még szól, csak a rajzról hiányzik.

## Ha a szűrő hatása nem látszik
A program csak azt a szűrőt tudja kirajzolni, amelyet ebben az ablakban, a mostani megnyitás óta töltöttél be. Profilból
visszatöltött szűrőnél nincs görbe. Töltsd be újra a fájlt a Convolver panelen a [WAV / IRS Tallózása...](ui:cv.browse)
gombbal, és a görbe megjelenik.

## Mit hallasz tőle?
Semmit. Ez csak kép; a hangot a javítás változtatja meg.

## Gyakori hibák
- **Mérésnek nézed.** A valóság eltérhet. A biztos választ az [Ellenőrző mérés…](ui:verify.openBtn) adja a mérés nézetében.
- **Régi méréssel vetsz össze.** Ha azóta átrendezted a szobát, a várható görbe sem igaz.

## Korlátok
- Négycsatornás szűrőfájlnál a program csak a bal–bal és a jobb–jobb utat rajzolja, a kereszthatást nem.
- A görbe az Equalizer grafikonján látszik. Ha a Convolver modult választod, ott a szűrő hullámformája áll.
