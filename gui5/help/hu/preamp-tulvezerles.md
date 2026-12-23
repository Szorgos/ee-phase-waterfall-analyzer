---
id: preamp-tulvezerles
title: "Preamp és túlvezérlés"
lang: hu
group: hangzas
order: 4
platforms: [linux, pi, windows, macos]
keywords: [preamp, előerősítés, torzítás, halkabb, klippelés]
phrases: [halk a zene, halkabb lett a profiltól, túl halk, eq után lehalkult, hangosabban szóljon]
related: [parametrikus-eq, limiter, torz-vagy-recseg]
checked: 15b7bf5
---

**Röviden:** a Preamp az EQ alaphangereje. Ha valamit kiemelsz, ennyivel kell mindent lejjebb venni, hogy ne torzítson.

## Mire jó?
A digitális hangnak van egy felső határa. Ami fölé megy, azt a gép levágja, és ez érdes, recsegő torzítás. Ezt hívjuk
**túlvezérlésnek**. A mai felvételek többsége eleve a határ közelében van. Ha ilyenkor az EQ-val 5 dB-t emelsz a
basszuson, a hangos részek átlógnának. A Preamp előre helyet csinál nekik.

## Mikor foglalkozz vele?
- Ha profil betöltése vagy EQ-állítás után halkabb lett a zene, és tudni akarod, miért.
- Ha a hangos részek torzak.

Egyébként nem kell hozzányúlnod: a program vigyáz rá.

## Lépések
1. Nyisd meg a [Hangzás](ui:view.sound) lapot, és válaszd az [Equalizer](ui:mod.eq) modult.
2. Nézd meg a [Preamp](ui:eq.preamp) értékét. Mellette látod, honnan jött: a program állította, a profilból való, vagy te
   írtad be.
3. Ha rendbe akarod tenni, nyomd meg az **Auto Preamp** gombot. A gombon ott áll, mennyi lesz az új érték.
4. A hiányzó hangerőt az erősítőn vagy a rendszer hangerejével pótold.

## Mit tesz a program magától?
Ha az EQ-görbe a határ fölé menne, a program lejjebb veszi a Preampot, és bekapcsolja a [Limiter](ui:mod.limiter) modult
is. A Limiter a megmaradt, váratlan csúcsokat fogja meg. Ha a görbét visszahúzod, az automatikus Preamp is visszaáll.

## Mit hallasz tőle?
Az egész zene halkabb vagy hangosabb lesz, a hangszín nem változik. Ha eddig torzított, a hangos részek kitisztulnak.

## Gyakori hibák
- **Felhúzod a Preampot, mert halk a zene.** Ezzel pont a védelmet veszed el, ezért a program vissza is állítja. Tekerd fel
  inkább a hangerőt.
- **Rosszabbnak tűnik a hang az EQ-val.** Lehet, hogy csak halkabb. Az [Eredeti](ui:ab.original) gombbal egyforma
  hangerőn hasonlíthatod össze.
- **Kikapcsoltad az EQ-t, és hirtelen hangosabb lett.** A Preamp az EQ része, vele együtt kikapcsol. Előtte halkíts.

## Korlátok
- Az automata csak az EQ görbéjét nézi. Ha más modul is kiemel, például a [Bass Enhancer](ui:mod.bass), azzal nem számol.
  Ilyenkor a Limiter véd.
- Ha maga a felvétel torz, azon a Preamp nem segít.
