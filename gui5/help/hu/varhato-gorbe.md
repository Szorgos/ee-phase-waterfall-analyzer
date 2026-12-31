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
checked: be48442d
---

**Röviden:** a grafikon a mérésedből és a javításból kiszámolja, mit hallanál a szobában. Ez számítás, nem új mérés.

## Mire jó?
Az EQ görbéje magában csak azt mutatja, mit változtat a program. A **várható görbe** ennél többet mond: a mért szobához
hozzáadja a javítást, így látod, közelebb kerülsz-e a célhoz.

## Mi kell hozzá?
- Hangfalhoz egy szobamérés, és szobához való célgörbe a grafikonon. Fejhallgatós célnál a szobamérés nem számít bele.
- Fejhallgatóhoz az AutoEq-listából betöltött profil: ha van hozzá nyers mérés, magától megjön vele.
- Javítás: EQ-sávok, vagy egy szűrőfájl a [Convolver](ui:mod.convolver) modulban.

## Lépések
1. Nyisd meg a [Hangzás](ui:view.sound) lapot, és válaszd az [Equalizer](ui:mod.eq) modult.
2. A grafikon fölötti sorban, a [Cél](ui:eqTarget.btn) feliratnál válassz célgörbét.
3. Ugyanott kapcsolhatod, mi látszik: [Mért](ui:eqTarget.measured), [Cél](ui:eqTarget.btn),
   [Várható eredmény](ui:eqTarget.expected), [EQ görbéje](ui:eqTarget.eqCurve). Fejhallgatónál az EQ görbéje és a
   húzható pöttyök alapból rejtve vannak.

## Fejhallgatónál: mért, cél és eltérés
A grafikon fölött ilyenkor ezek kapcsolhatók:

- [Mért (nyers)](ui:eqTarget.measuredRaw): a fejhallgató mérése javítás nélkül.
- [Cél](ui:eqTarget.btn): a választott célgörbe.
- [Eltérés](ui:eqTarget.diff): mennyivel tér el a mért görbe a céltól, [Vonal](ui:eqTarget.diffLine) vagy
  [Sáv](ui:eqTarget.diffBand) formában.
- [EQ görbe](ui:eqTarget.eqCurveShort) és [EQ után](ui:eqTarget.after): a javítás alakja és a várható eredmény.
- [Simított](ui:eqTarget.smoothed): a mért görbe apró ingadozásait simítja.

Az egér alatt a számok is látszanak, a forrásnál pedig a mérő neve. Szűrőfájl mellett az eredmény neve
[Várható eredmény](ui:eqTarget.expected).

Kész fejhallgató-EQ-nál alapból az a cél látszik, amelyikhez készült. A grafikon alatti sor szól, ha ez nem ismert, ha mást
választottál, vagy ha az EQ más fülpárnára vagy kivitelre készült; az „[EQ készítése ehhez a célhoz](ui:eqFor.make)” gombbal
a választott célhoz számoltathatsz sajátot.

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
- **Fejhallgatónál a sajátodnak hiszed.** A mérés egy másik példányon készült, a tiéd eltérhet.
- **Mérésnek nézed.** A valóság eltérhet. A biztos választ az [Ellenőrző mérés…](ui:verify.openBtn) adja a mérés nézetében.
- **Régi méréssel vetsz össze.** Ha azóta átrendezted a szobát, a várható görbe sem igaz.

## Korlátok
- Négycsatornás szűrőfájlnál a program csak a bal–bal és a jobb–jobb utat rajzolja, a kereszthatást nem.
- A görbe az Equalizer grafikonján látszik. Ha a Convolver modult választod, ott a szűrő hullámformája áll.
