---
id: eredmeny-oldal
title: "Az Eredmény oldal: mit hoz a korrekció?"
lang: hu
group: meres
order: 1.5
platforms: [linux, pi, windows, macos]
keywords: [eredmény, átlagos eltérés, számított, előtte, utána, hangerő]
phrases: [mit jelent az átlagos eltérés, mennyit javít a korrekció, mi az a számított görbe, miért lett halkabb a korrekciótól]
related: [korrekcio-beallitasai, ellenorzo-meres, gorbek-olvasasa, elso-szobameres]
checked: 2b20168
---

**Röviden:** itt látod egymás mellett, mit mértél, és mit várhatsz a javasolt szűrőktől. Az utóbbi számítás, nem mérés.

## Mire jó?
Mérés után ezen az oldalon döntheted el, kéred-e a korrekciót. A program ide visz, ha az [Eszközök](ui:nav.tools) lapon
megnyitod a mérést.

## Mit látsz rajta?
- **Öt lépés felül:** hol tartasz a mérésben. Egy lépésre kattintva a mérés ablakának az a része nyílik meg. A Korrekció
  lépés maga ez az oldal.
- [Átlagos eltérés a céltól](ui:res.dev): két szám dB-ben, előtte és utána. Lent olvashatod, mit jelentenek.
- [A korrekció ára:](ui:res.cost) ennyivel halkul a zene, hogy a kiemelések ne torzítsanak. A
  [Hangerő-tartalék (Headroom)](ui:rw.headroom) csúszkával állítható.
- [Előtte](ui:res.before): amit a mikrofon mért.
- [Utána (számított)](ui:res.after): ugyanez a görbe, a bekapcsolt javasolt szűrőkkel kiszámolva.

## Mit jelent az átlagos eltérés?
Azt, hogy a görbe átlagosan hány dB-lel tér el a célgörbétől. A felfelé és a lefelé eltérés egyformán számít. A mély és a
magas oktávok is egyforma súlyt kapnak. A számítás 16 kHz-ig tart, az alsó határát a szám alatti sor írja ki.

Minél kisebb, annál közelebb van a hang a célhoz. **A nulla nem cél:** a program a mély völgyeket szándékosan nem tölti
fel, és a magas hangokhoz csak enyhén nyúl.

## Mi mért, és mi számított?
Az Előtte görbe és száma mérésből jön. Az Utána görbe és száma **számított**: a program a mért görbéhez hozzáadja a szűrők
hatását. A valóság ettől eltérhet. Hogy mi lett belőle, azt az [Ellenőrző mérés…](ui:verify.openBtn) mutatja meg.

## Lépések
1. Nézd meg a két számot és a két görbét. Ha mindkét hangfalat mérted, oldalanként is megnézheted őket.
2. Nyomd meg a [Részletek és alkalmazás](ui:res.simple.details) gombot.
3. Az oldalsó panelen nyomd meg a [Korrekció alkalmazása](ui:room.applyBtn) gombot.
4. A [Hallgasd meg](ui:res.listen.title) sorban váltogass az [Eredeti](ui:res.listen.original) és a
   [Korrigált](ui:res.listen.corrected) között.

## Gyakori hibák
- **Csak a számot nézed.** Két egyforma szám mögött egészen más görbe állhat. A széles púpok számítanak a legtöbbet.
- **A hangosabbat hallod jobbnak.** Ha a két állás hangereje eltér, a program kiírja. Állítsd egyformára a hangerőt.
- **Nem lehet váltani a két hang között.** Ehhez előbb alkalmazni kell a korrekciót.

## Korlátok
- Telefonos mérésből nem készül korrekció.
- A szám egy hallgatási hely méréseiből készül. A szoba más pontjára nem igaz.
