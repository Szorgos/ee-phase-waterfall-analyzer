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
- [A mérés lépései](ui:res.steps) az oldalsó panelen: hol tartasz a mérésben. Egy lépésre kattintva a mérés ablakának az a része nyílik meg.
- [Átlagos eltérés a céltól](ui:res.dev): két szám dB-ben, előtte és utána. Lent olvashatod, mit jelentenek.
- [A korrekció ára:](ui:res.cost) ennyivel halkul a zene, hogy a kiemelések ne torzítsanak. A
  [Hangerő-tartalék (Headroom)](ui:rw.headroom) csúszkával állítható.
- [Előtte](ui:res.before): amit a mikrofon mért.
- [Utána (számított)](ui:res.after): ugyanez a görbe, a bekapcsolt javasolt szűrőkkel kiszámolva.
- **Javaslatkártyák:** az [Egyszerű](ui:res.card.simple) szűrőket tesz az EQ-ba, a [Részletes](ui:res.card.detailed) szűrőfájlt tölt a
  Convolverbe. Ha a motorod csak az egyiket ismeri, egy kártya látszik. Amelyiket a program ajánlja, azon
  [Ajánlott](ui:res.card.recommended) jelzés állhat.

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
2. Ha két kártyát látsz, válassz: [Ezt választom](ui:res.card.pick). Ha nem tudod, melyik kell, maradj az ajánlottnál.
3. Nyomd meg a [Részletek és alkalmazás](ui:res.simple.details) gombot. Kinyílik az oldalsó panel, ott az alkalmazás gombja.
   A [Korrekció alkalmazása](ui:room.applyBtn) gomb a [Hallgasd meg](ui:res.listen.title) kártyáról is elérhető.
4. A [Hallgasd meg](ui:res.listen.title) résznél hallgasd meg a különbséget.

## Gyakori hibák
- **Csak a számot nézed.** Két egyforma szám mögött egészen más görbe állhat. A széles púpok számítanak a legtöbbet.
- **A hangosabbat hallod jobbnak.** Ha a két állás hangereje eltér, a program kiírja. Állítsd egyformára a hangerőt.
- **Nem lehet váltani a két hang között.** Ha a váltó nem megy, előbb alkalmazd a korrekciót.

## Korlátok
- Telefonos mérésből nem készül korrekció.
- A szám egy hallgatási hely méréseiből készül. A szoba más pontjára nem igaz.
