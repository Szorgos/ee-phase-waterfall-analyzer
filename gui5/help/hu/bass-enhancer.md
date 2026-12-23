---
id: bass-enhancer
title: "Bass Enhancer: több mély kis hangszórón"
lang: hu
group: hangzas
order: 10
platforms: [linux, pi, windows, macos]
keywords: [basszus, mély, laptop, kis hangfal, felharmonikus]
phrases: [kevés a basszus, nincs mélye a hangszórónak, több basszust szeretnék, vékony hang a laptopon]
related: [loudness, parametrikus-eq, limiter]
checked: 15b7bf5
---

**Röviden:** olyan hangokat ad a zenéhez, amelyekből a füled mélyebb basszust hall, mint amit a hangszóró tud.

## Mire jó?
A kis hangszóró a legmélyebb hangokat nem tudja megszólaltatni. Ha az EQ-val erőlteted, csak zörög. A Bass Enhancer mást
csinál: a mély hang fölé halk **felharmonikusokat** tesz. Ezek a mély hang magasabb „rokonai”, amelyeket a kis hangszóró is
lejátszik. Az agy ezekből kiegészíti a hiányzó mélyet.

## Mikor használd?
- Laptophoz, kis asztali hangfalhoz, monitor hangszórójához.
- Olyan fejhallgatóhoz, amelyikből hiányzik a mély.

Nagy hangfalhoz vagy mélynyomóhoz nem kell.

## Lépések
1. Nyisd meg a [Hangzás](ui:view.sound) lapot, válaszd a [Bass Enhancer](ui:mod.bass) modult, és kapcsold be.
2. Indíts el egy számot, amelyikben jól hallható a basszus.
3. Emeld lassan a [Mérték (Amount)](ui:ctl.bassAmount) értékét. 3–6 dB jó kiindulás lehet.
4. A [Hatókör (Scope)](ui:ctl.bassScope) azt adja meg, meddig számít mélynek a hang. Az alapérték 100 Hz; kis
   hangszórónál kicsit emelheted.
5. Váltogass a [Feldolgozott](ui:ab.processed) és az [Eredeti](ui:ab.original) között.

## A többi beállítás
- [Felharmonikusok (Harmonics)](ui:ctl.bassHarmonics) – mennyi felharmonikus készüljön. A több karcosabb.
- [Keverés (Blend)](ui:ctl.bassBlend) – a felharmonikusok jellege. Hagyd 0-n, ha nem hallasz különbséget.
- [Alsó határ (Floor)](ui:ctl.bassFloorActive) – az ennél mélyebb hangokat kihagyja. Kis hangszórónál érdemes bekapcsolni.
- [Csak a felharmonikusok (Listen)](ui:ctl.bassListen) – csak azt hallod, amit a modul hozzátesz. Beállításhoz jó, utána
  kapcsold ki.

## Mit hallasz tőle?
Teltebb, jobban követhető basszust. A legmélyebb dübörgést nem hozza el, mert azt a hangszóró nem tudja.

## Gyakori hibák
- **Bekapcsoltad, és semmi sem változott.** A mérték még 0 dB-en áll.
- **Dünnyögő, karcos hang.** Túl sok. Vedd vissza a mértéket.
- **Csak furcsa, vékony hang szól.** Bekapcsolva maradt a [Csak a felharmonikusok (Listen)](ui:ctl.bassListen).
- **Torzít a hangos résznél.** A kiemelés összeadódik az EQ-éval. Kapcsold be a [Limiter](ui:mod.limiter) modult, és vegyél
  vissza a mértékből.

## Korlátok
- Ez szándékos színezés: a zenéhez olyat tesz hozzá, ami a felvételen nincs.
- A szoba dübörgésén nem segít, sőt ronthat rajta. Ahhoz szobamérés kell.
