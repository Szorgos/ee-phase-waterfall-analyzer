---
id: profil-mentese
title: "Beállítás mentése és készülékhez kötése"
lang: hu
group: kezdo
order: 11
platforms: [linux, pi, windows, macos]
keywords: [profil, mentés, Auto Profil, készülék, váltás, hanglánc, teljes lánc, modulok]
phrases: [elmenteni a beállítást, ne vesszen el amit beállítottam, visszatölteni a régi beállítást, több beállítás tárolása, film és zene között váltani, a limiter is váltson a profillal]
related: [celgorbe-profil, kesz-profil-fejhallgatohoz, elso-inditas]
checked: 8288b38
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
4. Válaszd ki, mi kerüljön bele: [Csak hangszín](ui:chainp.toneOnly) vagy [Teljes lánc](ui:chainp.tag).

## Csak hangszín vagy teljes lánc?
- **[Csak hangszín](ui:chainp.toneOnly):** az EQ, az előerősítés, a szűrő és a célgörbe. Váltáskor a többi modul úgy marad,
  ahogy volt.
- **[Teljes lánc](ui:chainp.tag):** a többi modul állása is, például az Autogain, a Limiter, a Loudness vagy a Crossfeed. Jó
  akkor, ha filmhez és zenéhez más modulokat használsz.

Ha oda-vissza váltasz, **mindkét profilt teljes lánccal mentsd**. Különben a lánc nélküli profilnál az előző profil moduljai
szólnak tovább; ezt a program kiírja, és egy gombbal pótolhatod. Meglévő profilnál a három pont alatt van a
[Hanglánc mentése ehhez a profilhoz](ui:chainp.add) és a [Hanglánc levétele a profilról](ui:chainp.remove).

Teljes láncú profil betöltése után a hang kb. egy másodperc alatt éri el a végső szintjét, hogy ne érjen váratlanul egy
hangosabb beállítás. A hangerő, a kimenet, a mintavételezés és a hangminőségi fokozat mindig közös marad.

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
- **Felülírtad a jó beállítást.** Saját profilnál a program magától menti a változtatást, teljes láncú profilnál a modulokét is. Kísérletezés előtt készíts
  másolatot a [Mentés új profilként](ui:preset.saveAs) ponttal. Letöltött vagy importált profilnál nem kell: ott a program
  új, „– egyedi” végű profilt készít, ha elhúzol egy sávot.
- **Nem vált magától.** Az Auto Profil ablakában legyen bekapcsolva az automatikus váltás.

## Korlátok
- A csak hangszínes profil a hangszínszabályzó beállításait és a hozzá tartozó alaphangerőt tárolja, bekapcsolt Convolvernél
  pedig a szűrőfájlt. A többi modul állása csak teljes lánccal kerül bele.
- Zóna szerkesztése közben hanglánc nem menthető, és betöltéskor is csak a hangszín vált.
- Más kimenetnél más profil tölthető be, de egyszerre egy eszközhöz egy profil tartozik.
