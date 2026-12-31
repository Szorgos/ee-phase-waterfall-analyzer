---
id: kesz-profil-fejhallgatohoz
title: "Kész profil a fejhallgatódhoz"
lang: hu
group: kezdo
order: 2
platforms: [linux, pi, windows, macos]
keywords: [fejhallgató, fülhallgató, AutoEq, OPRA, EQ, import]
phrases: [beállítani a fejhallgatómat, jobb hang a fülesből, kész beállítás a fülhallgatómhoz, melyik beállítás jó a fejhallgatóhoz]
related: [profil-mentese, video-kesik, torz-vagy-recseg]
checked: be48442d
---

**Röviden:** keresd meg a fejhallgatód típusát, és tölts be hozzá egy kész hangszínbeállítást.

## Mire jó?
Minden fejhallgató kicsit másképp szól: az egyikben sok a mély, a másikban éles a magas. Mások már megmérték a legtöbb
ismert típust, és a mérésből javítást számoltak. Ezt a javítást hívjuk **profilnak**. A profil a hangszínszabályzót
(az **EQ-t**) állítja be helyetted.

## Mikor használd?
Fejhallgatóhoz és fülhallgatóhoz. Hangfalhoz nem való, ott a szoba is számít: ahhoz a szobamérés kell.

## Lépések
1. Nyisd meg az [Eszközök](ui:nav.tools) lapot, és az [AutoEq & Profil Importáló](ui:imp.title) résznél nyomd meg a
   [Keresés és importálás](ui:tools.btnAutoEq) gombot.
2. Maradj az [AutoEq Fejhallgató Kereső (8 850+ modell)](ui:imp.tabOnline) fülön.
3. Írd be a típust, például csak a számát vagy a nevének egy részét.
4. Egy típushoz több találat is lehet, mert többen is megmérték. A sor alatt látod, ki mérte. Ha nem tudod, melyik kell,
   kezdd az elsővel.
5. Nyomd meg mellette a [Betöltés](ui:imp.load) gombot. A profil azonnal szól, és a listádba is bekerül.
   A mérés és a célgörbe is letöltődik hozzá, ha van; a Hangzás lap grafikonján látod őket.
6. Zárd be az ablakot, és nyisd meg a [Hangzás](ui:view.sound) lapot. Zene közben váltogass a
   [Feldolgozott](ui:ab.processed) és az [Eredeti](ui:ab.original) között.

Ha a típusod nincs meg, próbáld az [OPRA EQ-adatbázis](ui:imp.tabOpra) fület. Ezt az adatbázist egyszer le kell tölteni,
kb. 12,6 MB.
Az innen betöltött beállításhoz is megjelenik a mért görbe, ha van azonos nevű fejhallgató mérése; ha nincs, a program kiírja.
A változatok sorában az is látszik, melyik célhoz készültek, ha az adatbázis megnevezi.

A betöltött profilok az [Eszközök](ui:nav.tools) lapon is megjelennek, egy listában. A [Profil keresése…](ui:preset.searchPh) mezővel szűrheted,
az [Alkalmaz](ui:bj.apply) gombbal pedig visszakapcsolhatsz egy korábbit.

## Mit hallasz tőle?
Kiegyensúlyozottabb hangot: a túl erős tartományok visszahúzódnak, a gyengék előrébb jönnek. Elsőre szokatlan lehet.
Hallgasd fél óráig, és csak utána dönts. Az összehasonlításnál a program a két hangerőt egymáshoz igazítja, hogy ne a
hangosabb tűnjön jobbnak.

## Gyakori hibák
- **Halkabb lett a zene.** Ez szándékos. A profil lejjebb veszi az alaphangerőt, hogy a kiemelt hangok ne torzítsanak.
  Tekerd fel a hangerőt.
- **Nem jó profilt töltöttél be.** Hasonló nevű típusok között nagy lehet a különbség. Nézd meg a pontos nevet a
  fejhallgatón.
- **Két javítás szól egyszerre.** Kapcsold ki a fejhallgató saját alkalmazásában vagy a lejátszóban lévő hangszínszabályzót.

## Korlátok
- A kereséshez elég a program, a profil letöltéséhez internet is kell.
- A profil egy lemért példányhoz készült. A te darabod, a fülpárna kora és a viselés módja kicsit eltérhet.
