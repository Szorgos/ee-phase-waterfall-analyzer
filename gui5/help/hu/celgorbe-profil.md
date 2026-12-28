---
id: celgorbe-profil
title: "Célgörbe a profilhoz, és váltás hangfal és fejhallgató között"
lang: hu
group: hangzas
order: 4.5
platforms: [linux, pi, windows, macos]
keywords: [célgörbe, profil, gyorsváltó, hangfal, fejhallgató, célsáv]
phrases: [gyorsan váltani hangfal és fejhallgató között, eltűnt a célgörbe, ennek a profilnak nincs célja, egy gombbal másik profil]
related: [profil-mentese, varhato-gorbe, celgorbe-illesztes, auto-profil]
checked: 2b20168
---

**Röviden:** minden profil megjegyzi a saját célgörbéjét, és két gombbal válthatsz a hangfalas és a fejhallgatós profilod
között.

## Mi az a célgörbe?
A **célgörbe** azt mutatja a grafikonon, milyen hangzáshoz szeretnél közel kerülni. Csak rajz: a hangot nem alakítja. Más
cél való hangfalhoz, fejhallgatóhoz és fülhallgatóhoz, mert ezeket más módon mérik.

## A cél a profillal együtt vált
1. Nyisd meg a [Hangzás](ui:view.sound) lapot, válaszd ki a profilt, és az [Equalizer](ui:mod.eq) modult.
2. A grafikon fölötti sorban, a [Cél](ui:eqTarget.btn) felirat mellett kattints a névre, és válassz a listából. A többi
   beállítás (több cél, tűrés, dőlés) a [Nézet](ui:eq.viewMenu) menü [Cél](ui:eqTarget.btn) gombja alatt van.
3. Kész: a cél ehhez a profilhoz tartozik. Másik profilnál a másik profil célja látszik.

A lista a profilodhoz illő célokkal indul. A [Minden cél](ui:eqTarget.showAll) jelöléssel a többi is látszik.

Az állapotsorban a [Célgörbe](ui:st.target) résznél mindig ott áll, melyik cél látszik, és mire való. Ha azt írja,
hogy [ennek a profilnak nincs célja](ui:st.targetNone), az nem hiba: a hang ettől ugyanaz.

## Hangfal és Fejhallgató gomb
1. Válaszd ki a hangfaladhoz való profilt.
2. A profil neve mellett nyomd meg a három pontot ([További profilműveletek](ui:preset.moreTitle)), és állítsd be
   [Hangfal](ui:quick.speaker) profilnak.
3. Tedd meg ugyanezt a másik profillal, [Fejhallgató](ui:quick.headphone) profilként.

Innentől a profilválasztó mellett két gomb áll, és egy kattintás a másik profilt tölti be. Csak az a gomb látszik,
amelyikhez már van profil. Ugyanabban a menüben törölheted is.

## Mit hallasz tőle?
A célgörbe választásától semmit. A gyorsváltótól igen: betölti a másik profilt, tehát a hangszín is megváltozik.

## Gyakori hibák
- **Azt várod, hogy a kimenet is átvált.** A gomb csak a profilt cseréli. A kimeneti eszközt külön kell kiválasztanod. Ha
  az eszközhöz kötnéd a profilt, azt a Beállítás mentése és készülékhez kötése cikk írja le.
- **Importált profilnál nincs cél.** A saját fájlból vagy az OPRA-ból betöltött profil cél nélkül indul. Válassz neki
  egyet.
- **A cél nincs meg ezen a gépen.** A saját rajzolású célgörbe azon a gépen van, ahol készült. Egy kutatási célgörbét a
  grafikon alatt megjelenő [Letöltés](ui:tdl.btn) gombbal hozhatsz le.

## Korlátok
- A két gomb beállítása ennek a gépnek a felületéhez tartozik, a profilokkal nem utazik.
- Ha a gombhoz rendelt profilt törlöd, a gomb nem nyomható, amíg másikat nem állítasz be.
