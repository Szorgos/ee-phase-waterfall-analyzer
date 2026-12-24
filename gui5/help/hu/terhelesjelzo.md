---
id: terhelesjelzo
title: "Terhelésjelző: ha a gép nem győzi"
lang: hu
group: beallitasok
order: 5
platforms: [linux, pi, windows, macos]
keywords: [terhelés, processzor, akadozás, tartalék, könnyítés]
phrases: [lassú a gép, túlterhelt a processzor, melegszik a gép, zúg a ventilátor, figyelmeztet hogy sok a terhelés]
related: [torz-vagy-recseg, felmintavetelezes, hangeszkoz-puffer]
checked: 15b7bf5
---

**Röviden:** megmutatja, mennyi ereje marad a gépnek a hanghoz, és akadozásnál megmondja, miből érdemes visszavenni.

## Mire jó?
A hangot a gép folyamatosan számolja. Ha nem ér rá időben, a zene megszakad. A **tartalék** azt mutatja, mennyi hely van még
addig.

## Mikor használd?
Ha akadozik a hang, vagy ha sok modult kapcsoltál be egy gyengébb gépen, például Raspberry Pi-n.

## Lépések
1. Indíts el egy zenét. A program csak lejátszás közben mér.
2. Nyisd meg a [Beállítások](ui:nav.settings) → [Mintavételezés](ui:dev.tabRate) lapot, és keresd meg a
   [Terhelés](ui:la2.cardTitle) kártyát.
3. Nézd meg az állapotot: [Rendben](ui:la2.statusOk), [Kevés a tartalék](ui:la2.statusWatch) vagy
   [Túlterhelt](ui:la2.statusOverload).
4. Ha akadozás közben javaslat jelenik meg, az [Átállítás](ui:la2.apply) gombbal elfogadhatod.
5. Ha másból vennél vissza, nyomd meg a [Más könnyítés…](ui:la2.moreBtn) gombot. Minden sor mellett látod, hallható-e a
   változás.
6. A [Visszaállítás](ui:la2.restore) gombbal bármikor visszatérhetsz a régi beállításhoz.

## Mit hallasz tőle?
Folyamatos zenét akadozás helyett. A könnyítések egy része egyáltalán nem változtat a hangon.

## Gyakori hibák
- **Akadozik, de a jelző szerint rendben van.** Ilyenkor lassú lehet a lemez vagy a hálózat, esetleg más program terheli a
  gépet.
- **Minden javaslatot azonnal elutasítasz.** Kezdd azokkal, amelyeknél [Nem változtat a hangon](ui:la2.impact.none) áll.
- **Zavar a figyelmeztetés.** A [Szóljon, ha akadozik](ui:la.setting) kapcsolóval kikapcsolhatod.

## Korlátok
- A program a jóváhagyásod nélkül nem állít át semmit. Egy kivétel van: súlyos, tartós akadozásnál szünetelteti a
  rendszerhang felmintavételezését, és ezt kiírja.
- A tartalék becslés. Ha közben elindítasz egy nagy programot, gyorsan elfogyhat.
