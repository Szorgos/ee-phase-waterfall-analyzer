---
id: bal-jobb-igazitas
title: "Bal–jobb igazítás egy gombbal"
lang: hu
group: meres
order: 8
platforms: [linux, pi, windows, macos]
keywords: [igazítás, kiegyenlítés, késleltetés, egyensúly, hangfal, színpad, közép]
phrases: [az egyik hangfal hangosabb, nem középről szól az énekes, közelebb van az egyik hangfal, elhúz a hang az egyik oldalra]
related: [elso-szobameres, bal-jobb-bekotes, csatornak-dither, profil-mentese]
checked: 7df5dd2
---

**Röviden:** ha a mérés szerint az egyik hangfal később vagy halkabban szól, a program egy gombbal kiegyenlíti a kettőt.

## Mire jó?
Akkor segíthet a legtöbbet, ha a két hangfal nem egyforma távolságra van tőled, vagy az egyik hangosabb. A mérés helyén ülve
a középre kevert hangok, például az énekes, pontosabban középre kerülhetnek.

## Mikor használd?
Külön nem kell elindítani. Ha a két oldal közös mérésében elég nagy a különbség, az [Eredmény](ui:meas.page.result) oldalon,
a grafikonok alatt megjelenik a kérdés.

## Lépések
1. Az **első** mérési pontot ott mérd, ahol ülni szoktál. Az igazítás csak ebből számol, a többi pontból nem.
2. Az [Eredmény](ui:meas.page.result) oldalon olvasd el, melyik hangfal mennyivel tér el.
3. Nyomd meg a [Kiegyenlítem](ui:lral.yes) gombot, vagy a [Most nem](ui:lral.notNow) gombot, ha most nem kéred.
4. Az [Ellenőrző mérés…](ui:verify.openBtn) gombbal nézd meg, mennyi különbség maradt.
5. Ha nem tetszik, a [Visszavonás](ui:room.undoBtn) gomb a korábbi beállítást hozza vissza.

## Mit állít át?
- A korábban érkező hangfalat késlelteti, a hangosabbat halkítja. Semmit nem erősít.
- A [Csatornák és dither](ui:os.title) modult használja, ott a számok is láthatók.
- Ha már volt ott beállításod, a két oldal közti különbséget a mért érték felülírja. Ami mindkét oldalon közös, például a
  mélynyomóhoz beállított késleltetés vagy a halkítás, megmarad.
- A szobakorrekció alkalmazása és visszavonása után is megmarad.

## Mit hallasz tőle?
Van, akinek egyértelmű a változás, van, akinek alig. Ez a szobától és az elhelyezéstől függ.

## Gyakori hibák
- **Nem a helyeden állt a mikrofon az első pontnál.** Már 5 centiméter oldalra is számít.
- **A mikrofon az egyik hangfal felé nézett.** Fordítsd felfelé.
- **Fejhallgatón is így szól.** Mentsd a hangfalak profiljába [Teljes lánc](ui:chainp.tag) módban, és a fejhallgatónak legyen
  külön profilja.
- **Beállítottad a mélynyomót, és utána igazítottál.** Ellenőrizd újra a mélynyomó illesztését.

## Mikor nem ajánlja a program?
- Ha az egyik hangfal valószínűleg fordítva van bekötve. Előbb nézd meg a kábeleket.
- Ha a mérés zajos volt.
- Ha a különbség túl nagy ahhoz, hogy az elhelyezés okozza.

## Korlátok
- Egy helyre szól: arrébb ülve az eltérés nagyobb is lehet.
- Ha az egyik hangfal sarokban, a másik nyitott térben áll, a visszaverődések továbbra is elhúzhatják a hangképet.
- Amíg be van kapcsolva, a hang nem bitpontos.
- 384 kHz fölött a program nem dolgozza fel a hangot, ezért ott az igazítás sem hat.
- Telefonos és fájlból betöltött mérésnél, valamint aktív keresztváltónál nem jelenik meg.
