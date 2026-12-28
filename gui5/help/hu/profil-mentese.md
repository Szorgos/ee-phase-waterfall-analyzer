---
id: profil-mentese
title: "Beállítás mentése és készülékhez kötése"
lang: hu
group: kezdo
order: 11
platforms: [linux, pi, windows, macos]
keywords: [profil, mentés, Auto Profil, készülék, váltás, hanglánc, teljes lánc, modulok]
phrases: [elmenteni a beállítást, ne vesszen el amit beállítottam, visszatölteni a régi beállítást, több beállítás tárolása, film és zene között váltani, a limiter is váltson a profillal, váltás parancsikonról, gyorsbillentyűvel váltani, váltás bat fájlból]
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

## Profilválasztó, kis görbék és átnevezés helyben
A profilválasztó tetején keresővel szűrhetsz, alatta pedig típus szerint: [Mind](ui:preset.filterAll), EQ vagy
[Convolver](ui:mod.convolver). Minden sor elején jel mutatja, hogy a profil EQ-t, szűrőfájlt vagy mindkettőt tartalmaz.

A sorrend ABC szerinti, betűnként tagolva. Elöl a Hangfal és a Fejhallgató csoport áll; ez a gyorsváltó-szerepből és az
eszközhöz rendelésből adódik.

Minden sor jobb oldalán a profil mentett EQ-görbéje látszik közös, ±12 dB-es skálán (az előerősítés nem tolja el a vonalat).
Csak szűrőfájlból álló profilnál nincs görbe. Ha a profilban EQ és szűrőfájl is van, a görbe mellett megjelenik a [+ szűrőfájl](ui:preset.curveConvolverBadge) jelzés,
mert a szűrőfájl hatása nem számolható ki helyben.

Bármelyik profilt átnevezheted közvetlenül a listában a sor ceruza ikonjával vagy az **F2** billentyűvel (Enter ment,
Esc elveti). Átnevezéskor a gyorsváltó, az eszközhöz rendelés és az automatikus váltás hivatkozásai is követik az új nevet.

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

## Váltás parancsikonról vagy gyorsbillentyűvel (Windows, Linux)
Az Aqulify-nak futnia kell; a parancs nem indítja el.

**Windows, parancsikon:**
1. Nyisd meg az Aqulify telepítési mappáját (alapesetben C:\Program Files\Aqulify). Kattints jobb gombbal az Aqulify.exe
   fájlra, és készíts róla parancsikont az asztalra.
2. Kattints jobb gombbal a parancsikonra, és válaszd a Tulajdonságok pontot.
3. A Cél mező végére, az idézőjel után írj egy szóközt, majd ezt: --profile "Film". A Film helyére a saját profilod neve kerül.
4. Gyorsbillentyűhöz kattints a Billentyűparancs mezőbe, és nyomd meg a kívánt kombinációt, például Ctrl + Alt + F.

Siker esetén semmi nem ugrik fel, csak a hang vált. Hibánál rövid üzenet mondja meg az okát.

**Windows, .bat fájl:** a fájl első sora chcp 65001 legyen, és UTF-8 kódolással mentsd el, különben az ékezetes név nem egyezik.
A második sor: "C:\Program Files\Aqulify\Aqulify.exe" --profile "Film". Az eredmény kiíródik, és az ERRORLEVEL értéke is jelzi.

**Linux:** aqulify-engine --profile "Film". Ezt a rendszer saját gyorsbillentyű-beállításaihoz is hozzáadhatod.

A kilépési kód: 0 kész, 1 nem fut az Aqulify, 2 nincs ilyen profil, 3 mérés fut, 4 hiányzik a szűrőfájl, 5 régebbi a futó
Aqulify, 6 nincs válasz, 7 több profil neve csak a kis- és nagybetűkben tér el.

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
- macOS-en nincs profilváltás parancsból.
- Zóna szerkesztése közben hanglánc nem menthető, és betöltéskor is csak a hangszín vált.
- Más kimenetnél más profil tölthető be, de egyszerre egy eszközhöz egy profil tartozik.
