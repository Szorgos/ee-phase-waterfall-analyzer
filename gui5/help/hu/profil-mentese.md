---
id: profil-mentese
title: "Beállítás mentése és készülékhez kötése"
lang: hu
group: kezdo
order: 11
platforms: [linux, pi, windows, macos]
keywords: [profil, mentés, Auto Profil, készülék, váltás]
phrases: [elmenteni a beállítást, ne vesszen el amit beállítottam, visszatölteni a régi beállítást, több beállítás tárolása]
related: [celgorbe-profil, kesz-profil-fejhallgatohoz, elso-inditas]
checked: 8362dfa
---

**Röviden:** mentsd el a hangszínbeállításodat névvel, és kösd ahhoz a fejhallgatóhoz vagy hangfalhoz, amelyikhez való.

## Mire jó?
Ami a fejhallgatón jó, a hangfalon nem biztos, hogy az. Ha mindkettőhöz van profilod, a program magától válthat köztük,
amikor a másik eszközön kezd szólni a hang.

## Mikor használd?
Ha többféle eszközön hallgatsz zenét, vagy kísérleteznél anélkül, hogy a bevált beállítás elveszne.

## Mentés
1. Nyisd meg a [Hangzás](ui:view.sound) lapot, és állítsd be a hangot.
2. A profil neve mellett nyomd meg a három pontot ([További profilműveletek](ui:preset.moreTitle)).
3. Válaszd a [Mentés új profilként](ui:preset.saveAs) pontot, és adj neki nevet, például „Nappali hangfal”.

**Ha a Convolver szól:** a [Mentés új profilként](ui:preset.saveAs) ilyenkor a szűrőfájlt menti a profilba, az EQ sávjait
nem. A kimeneti késleltetés és a fázissimítás is bekerül. A profil néha nem készül el, ezt a program kiírja:
- **A szűrő adatai nincsenek meg a felületen.** Tallózd be újra a szűrőfájlt a Convolver panelen a
  [WAV / IRS Tallózása...](ui:cv.browse) gombbal, és ments újra.
- **A motor nem igazolta vissza a szűrő eltárolását.** Próbáld újra. Ha ismétlődik, nézd meg, van-e szabad hely a lemezen.

## Készülékhez kötés
1. Indíts el egy zenét azon az eszközön, amelyikhez a profil való.
2. Válaszd ki a profilt a listából.
3. A három pont alatt válaszd az [Ehhez az eszközhöz](ui:preset.deviceAssignPlain) pontot. Ott az eszköz neve is látszik.

Innentől a program betölti ezt a profilt, amikor a hang erre az eszközre vált. Az ablaknak nem kell nyitva lennie.

Általánosabb szabályt is megadhatsz, például „minden Bluetooth-eszközhöz”. Ezt az [Eszközök](ui:nav.tools) lapon, az
[Auto Profil](ui:profile.autoSwitch) résznél a [Szabályok beállítása](ui:tools.btnAutoProfile) gombbal éred el. Ha egy
eszköznek saját profilja van, az az erősebb.

## Mit hallasz tőle?
Váltáskor egy pillanat alatt megváltozik a hangszín, mert már a másik profil szól.

## Gyakori hibák
- **Felülírtad a jó beállítást.** Saját profilnál a program magától menti a változtatást. Kísérletezés előtt készíts
  másolatot a [Mentés új profilként](ui:preset.saveAs) ponttal. Letöltött vagy importált profilnál nem kell: ott a program
  új, „– egyedi” végű profilt készít, ha elhúzol egy sávot.
- **Nem vált magától.** Az Auto Profil ablakában legyen bekapcsolva az automatikus váltás.

## Korlátok
- A profil a hangszínszabályzó beállításait és a hozzá tartozó alaphangerőt tárolja, bekapcsolt Convolvernél pedig a
  szűrőfájlt. A többi modul, például a Crossfeed vagy a Limiter állapotát nem.
- Más kimenetnél más profil tölthető be, de egyszerre egy eszközhöz egy profil tartozik.
