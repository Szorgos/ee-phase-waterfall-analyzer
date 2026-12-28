---
id: parametrikus-eq
title: "Parametrikus EQ"
lang: hu
group: hangzas
order: 1
platforms: [linux, pi, windows, macos]
keywords: [EQ, hangszínszabályzó, sáv, basszus, magas, Q]
phrases: [hangszín állítása, ekvalizer, túl éles a hang, sok a magas, sípol a magas hang, tompa a hang, beszéd kiemelése]
related: [preamp-tulvezerles, kesz-profil-fejhallgatohoz, eq-szuromodok, grafikon-kezelese]
checked: 15b7bf5
---

**Röviden:** az EQ-val (hangszínszabályzóval) halkíthatsz vagy hangosíthatsz egy-egy hangtartományt.

## Mire jó?
Ha dübörög a mély, éles a magas, vagy tompa az énekhang, itt tudsz rajta igazítani. A „parametrikus” azt jelenti, hogy
minden módosításnál te döntöd el, hol, mennyit és milyen szélesen változzon a hang. Egy ilyen módosítás neve **sáv**.

## Mikor használd?
- Ha a fejhallgatód vagy a hangfalad hangján apróbbat igazítanál.
- Ha betöltött profilod van, de kicsit több mélyet vagy kevesebb magasat szeretnél.

Fejhallgatóhoz érdemes kész profillal kezdeni. Szobában álló hangfalhoz előbb mérj, és csak utána igazíts kézzel.

## Lépések
1. Nyisd meg a [Hangzás](ui:view.sound) lapot, és válaszd az [Equalizer](ui:mod.eq) modult.
2. Kattints duplán a görbén ott, ahol változtatni akarsz. Új sáv jön létre, és az EQ bekapcsol.
3. Húzd a pontot felfelé (hangosabb) vagy lefelé (halkabb). Oldalra húzva más hangtartományt állítasz.
4. A szélességet a **Q** adja meg. A kis szám széles, a nagy szám keskeny változás.
   A sáv csúszkáira duplán kattintva az alapérték áll vissza, például 0 dB.
5. Hallgasd meg, majd váltogass a [Feldolgozott](ui:ab.processed) és az [Eredeti](ui:ab.original) között.

Kezdésnek 2–3 dB jó lehet; a füled döntsön. A dB a hangerő-különbség mértéke. A rossz sávot a [Törlés](ui:band.delete) gomb veszi ki; ezt
néhány másodpercig vissza is vonhatod. A sávokat a grafikon alatti [Sávtáblázat](ui:eq.table) is mutatja, számokkal; ez
az első sávnál magától kinyílik.

## Melyik sávtípus mire való?
A sáv beállításainál a [Típus:](ui:band.type) listából választhatsz. A legtöbbször ezek kellenek:
- **Bell** – egy tartomány kiemelése vagy halkítása. Ez a szokásos.
- **Lo-shelf** – minden mély együtt, a megadott pont alatt.
- **Hi-shelf** – minden magas együtt, a megadott pont fölött.
- **Hi-pass** – levágja, ami a pont alatt van. A **Lo-pass** a fölötte lévőt vágja le.

## Mit hallasz tőle?
A hangszín változik. 100 Hz körül a basszus testessége, 1–4 kHz között az énekhang és a beszéd érthetősége, 8 kHz fölött
a csillogás. (A Hz a hang magassága: a kis szám mély, a nagy szám magas.) Ezek közelítő értékek.

## Gyakori hibák
- **Mindent felfelé húzol.** A hangosabb elsőre jobbnak tűnik. Próbáld inkább halkítani azt, ami zavar.
- **Halkabb lett a zene.** Ez szándékos. Ha a kiemelés torzítást okozna, a program lejjebb veszi az alaphangerőt.
- **Félsz, hogy elrontod a profilt.** Ha letöltött vagy importált profilt módosítasz, a program új, „– egyedi” végű profilt
  készít. A saját profilodba viszont magától beleírja a változást. Kísérletezés előtt mentsd új néven.
- **Csak az egyik oldalon szól a változás.** A [További beállítások](ui:eq.moreMenu) menüben bekapcsoltad a [Külön B / J](ui:eq.splitBtn)
  lehetőséget. Ilyenkor a bal és a
  jobb oldalnak saját sávjai vannak. Az [Összekapcsolás…](ui:eq.mergeBtnDots) gomb a bal oldal sávjait teszi mindkettőre.

## Korlátok
- Legfeljebb 32 sáv lehet.
- Az EQ nem tünteti el a szoba visszhangját, és nem pótolja azt a mélyet, amit a hangszóró nem tud megszólaltatni.
- 384 kHz fölötti mintavételnél az EQ nem dolgozik, a jel változatlanul megy tovább. Ilyen fájl nagyon ritka.
