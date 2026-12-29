---
id: video-kesik
title: "Késik a hang a videóhoz képest"
lang: hu
group: kezdo
order: 7
platforms: [linux, pi, windows, macos]
keywords: [késés, videó, szinkron, ajakmozgás, böngésző]
phrases: [nincs szinkronban a film, később jön a hang mint a kép, csúszik a hang, nem egyezik a száj mozgása, játék közben késik]
related: [torz-vagy-recseg, mashogy-szol]
checked: 15b7bf5
---

**Röviden:** a pontosabb hangszámításhoz idő kell. Videónézéshez válts kis késésre.

## Miért történik?
Néhány beállítás előre „belenéz” a hangba, hogy pontosabban dolgozzon. Ehhez várnia kell egy keveset. Zenénél ez nem
zavar, mert nincs mihez képest késnie. Videónál viszont a hang lemaradhat a szájmozgástól.

## Mikor olvasd el?
Ha filmnél, játéknál vagy hívásnál a hang később jön, mint a kép.

## Lépések
1. Nyisd meg az [Eszközök](ui:nav.tools) lapot, és a [Hangminőség](ui:sq.title) résznél nyomd meg a
   [Megnyitás](ui:sq.openBtn) gombot.
2. **Windowson és macOS-en:** az [Élő korlát](ui:sq.cap.title) sorban az [Automatikus](ui:sq.cap.mode.auto) mód
   böngészőnél és ismert videólejátszónál magától kis késésre vált. Más programhoz válaszd a
   [Mindig rövid](ui:sq.cap.mode.short) gombot.
3. **Linuxon és Raspberry Pi-n:** ha a böngészőben késik a hang, válaszd a „Mindig rövid” gombot.
4. Nézd meg lejjebb a [Késleltetés](ui:sq.latencySection) résznél az [Élő út összesen](ui:sq.path.total) értékét. Ez mutatja, mennyit
   késik más programok hangja; alatta látszik, miből áll össze. Az **ms** ezredmásodperc.
5. Indítsd újra a videót, és nézz egy beszélő arcot.

Zenehallgatáshoz ugyanitt bármikor visszaválthatsz.

## Mit hallasz tőle?
A hang közelebb kerül a képhez. Közben a hosszú, lineáris fázisú szűrők helyett rövidebbek dolgoznak. A hangszínt
ugyanúgy állítják, de az időzítésük más, ezért a hangzás kissé változhat. Átváltáskor egy pillanatra elhalkulhat a hang.

## Gyakori hibák
- **Böngészőben hallgatsz zenét (Windows, macOS).** A program nem látja, hogy videó vagy zene szól. Az „Élő korlát”
  sor alatt a böngésző mellett nyomd meg a „Zenét hallgatok benne” feliratot. A választás megmarad.
- **Linuxon az Automatikus módra hagyatkozol böngészőben.** Ott csak az ismert videólejátszókat ismeri fel.
- **Bluetooth-fejhallgatót használsz.** A Bluetooth magában is késik. Próbáld ki vezetékkel; ha így jó, nem a program az ok.
- **Nagy a puffer.** A **puffer** az a kis hangtartalék, amelyet a gép előre elkészít. Linuxon és macOS-en a
  [Beállítások](ui:nav.settings) → [Hangkimenet](ui:dev.tabOutput) lapon a [Pufferméret](ui:ao.buffer) legyen
  [Automatikus](ui:ao.auto).

## Korlátok
- Teljesen késés nélkül egyetlen hangfeldolgozó sem dolgozik, de néhány ezredmásodperc nem észrevehető.
- A videó után kb. 10 másodperccel, csendes pillanatban áll vissza a beállított minőség.
- A „Minden hang” mód magában is késik. Videónál ez is rövidre vált, de kb. egytized másodperc megmarad.
- Ha a „Minden hang” módban zene közben szólal meg a videó, a váltáskor kb. 0,7 másodperc kimarad a hangból. Ha
  előtte csend volt, ebből semmi nem hallatszik.
- Ha a „Zenét hallgatok benne” gombot szóló hangnál nyomod meg, az utolsó kb. 0,7 másodperc megismétlődik.
- macOS-en a hangforrás felismeréséhez legalább 14.2-es rendszer kell.
