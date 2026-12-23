---
id: mashogy-szol
title: "Más a hangszín az egyik módban, mint a másikban"
lang: hu
group: kezdo
order: 10
platforms: [linux, pi, windows, macos]
keywords: [kizárólagos mód, hangjavítás, hangszín, laptop, eltérés]
phrases: [másképp szól mint eddig, a lejátszóban jobb mint a böngészőben, más a hangja a két módban, furcsa a laptop hangja]
related: [torz-vagy-recseg, kesz-profil-fejhallgatohoz]
checked: 15b7bf5
---

**Röviden:** ha ugyanaz a zene kétféleképp szól, a hang többnyire két különböző úton megy, és az egyiken más is alakítja.

## Mikor olvasd el?
Ha a kizárólagos mód be- vagy kikapcsolásakor megváltozik a hangszín, pedig semmi mást nem állítottál. Vagy ha az
Aqulify lejátszója máshogy szól, mint egy másik program.

## Miért történik?
Rendes módban a hang átmegy a rendszer hangkeverőjén. A **kizárólagos mód** ezt kihagyja: a lejátszó egyenesen a hangkártyára
küldi a zenét. Sok laptopon a gyártó saját hangolást tesz a rendszer útjába, például mélykiemelést a kis hangszórókhoz. Ez
kizárólagos módban kimarad, ezért szól másként.

## Lépések Windowson
1. Nyisd meg a Windows beállításait: Rendszer → Hang.
2. Válaszd ki a kimeneti eszközt, amelyen hallgatsz.
3. A speciális beállításoknál a **Hangjavítási műveletek** legyen kikapcsolva.
4. A **Térbeli hang** is legyen kikapcsolva.
5. Hallgasd meg újra mindkét módban. Most egyformának kell lennie.

Ha a gyári hangolás jobban tetszik, nyugodtan hagyd bekapcsolva. Ez ízlés kérdése, nem hiba.

## Lépések Linuxon, Raspberry Pi-n és macOS-en
1. Nézd meg a rendszer hangbeállításaiban és a többi programban, fut-e másik hangszínszabályzó. Ha igen, kapcsold ki.
2. Linuxon a rendszer kimenete az **Aqulify** legyen, különben a többi program hangja kikerüli a beállításaidat.
3. macOS-en próbáld ki a zenét kizárólagos módban is: [Beállítások](ui:nav.settings) → [Lejátszó](ui:dev.tabPlayer) →
   [Kizárólagos mód (hog mode)](ui:ao.exclusiveHog). A következő számtól él.

## Mit hallasz tőle?
A két út hangszíne közel kerül egymáshoz. Ha marad különbség, ellenőrizd a hangerőt: a hangosabb szinte mindig jobbnak
tűnik.

## Gyakori hibák
- **Két javítás szól egyszerre.** A fejhallgató saját alkalmazása és az Aqulify profilja együtt túl sok.
- **A kizárólagos mód néma többi programja.** Ez nem hiba: ilyenkor a hangkártyát csak a lejátszó használja.

## Korlátok
- A Bluetooth tömöríti a hangot, ezért vezetékhez képest mindig lehet eltérés.
- Külső USB-s hangkártyán ritkán van gyári hangolás, ott ez a jelenség általában nem jön elő.
