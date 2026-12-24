---
id: nem-szol-semmi
title: "Nem szól semmi"
lang: hu
group: kezdo
order: 8
platforms: [linux, pi, windows, macos]
keywords: [nincs hang, néma, kimenet, motor, engedély]
phrases: [nem szól a füles, nincs hang, nem hallok semmit, néma a gép, elment a hang, csend van, nem ad ki hangot]
related: [torz-vagy-recseg, elso-inditas, frissites-hibabejelentes]
checked: 8362dfa
---

**Röviden:** haladj végig ezeken a lépéseken. Az elsők a leggyakoribb okok.

## Mikor olvasd el?
Ha nincs hang, vagy van hang, de a beállításaid nem hatnak rá.

## Lépések
1. **Hangerő.** Nézd meg az ablak alján lévő sávot, a rendszer hangerejét és az erősítőt. Lehet, hogy valamelyik némítva van.
2. **Jó helyre megy a hang?** Nyisd meg a [Beállítások](ui:nav.settings) → [Eszköz](ui:dev.tabDevice) lapot, és a
   [Kimeneti eszköz (DAC)](ui:sink.label) listában válaszd ki, amin hallgatni akarsz. A **DAC** az az alkatrész vagy külső
   doboz, amely a hangot a fejhallgatónak vagy az erősítőnek átadja.
3. **Fut a motor?** Nézd meg a jobb felső sarkot. Ha [Motor Offline](ui:engine.offline) áll ott, zárd be teljesen az
   Aqulify-t, és indítsd el újra.
4. **Nem hálózati lejátszóra szól?** Ha az alsó sávban más készülék neve látszik, válaszd vissza ezt a gépet.
5. **Egy másik program foglalja a hangkártyát?** Zárd be a többi zenelejátszót.

## Ha a gépeden Linux fut (Raspberry Pi is)
- A rendszer hangbeállításaiban az **Aqulify** legyen a kimenet. Ha más van kiválasztva, van hang, de a beállításaid nem hatnak.

## Ha a gépeden Windows fut
- A [Készenlét – nincs lejátszás](ui:engine.idle) felirat nem hiba. Zene indításakor magától eltűnik.
- Ha felül sárga figyelmeztetés jelzi, hogy ezen a hangeszközön nem fut a hangfeldolgozás, nyomd meg a benne lévő gombot.
  A megnyíló listában jelöld be az eszközt, majd indítsd újra a gépet. Új vagy újra párosított eszköznél ez szükséges lehet.

- Frissítés után nem hatnak a beállítások? Indítsd újra a gépet: lehet, hogy még a régi bővítmény van betöltve.

## Ha a gépeden macOS fut
- [Engedély szükséges](ui:engine.macPermission) feliratnál nyisd meg: Rendszerbeállítások → Adatvédelem és biztonság →
  Képernyő- és rendszerhang-felvétel. Engedélyezd az Aqulify-t, és ha nem szólal meg, indítsd újra. Ha a kimeneted
  mikrofonos is (például USB-headset), a Mikrofon engedélye is kell; a mikrofonról ilyenkor nem veszünk fel hangot.
- 14.2-nél régebbi macOS-en egy ingyenes virtuális hangeszköz is kell. A nevét a program kiírja, ha a felső
  állapotfeliratra viszed az egeret.

## Gyakori hibák
- **Csak a többi program néma.** Bekapcsoltad a kizárólagos módot. Ilyenkor a hangkártyát csak az Aqulify lejátszója
  használja. Kapcsold ki a [Beállítások](ui:nav.settings) → [Lejátszó](ui:dev.tabPlayer) lapon.
- **Kihúztad a fejhallgatót.** Dugd vissza, vagy válassz másik kimenetet a 2. lépés szerint.

## Ha ez sem segít
Nyisd meg a felső sávban a három pontot ([További műveletek](ui:ui5.moreMenu)), és válaszd a
[Hibát jelentek](ui:er.reportBtn) pontot. Itt jelöld meg: [Nem szól](ui:er.sym_noSound).
