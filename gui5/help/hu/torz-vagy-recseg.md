---
id: torz-vagy-recseg
title: "Recseg, akadozik vagy torz a hang"
lang: hu
group: kezdo
order: 9
platforms: [linux, pi, windows, macos]
keywords: [recseg, pattog, szaggat, torzít, puffer, limiter]
phrases: [recseg a hang, szakadozik a zene, akadozik, pattogás, torz a hang, sercegés, megakad a lejátszás]
related: [video-kesik, nem-szol-semmi, kesz-profil-fejhallgatohoz]
checked: 15b7bf5
---

**Röviden:** ha szaggat, a gép nem ér rá; ha torz, túl hangos a jel. A kettőt máshogy kell javítani.

## Melyik a tiéd?
- **Szaggat, pattog, kihagy:** a gép nem készül el időben a következő hangdarabbal.
- **Torz, érdes, főleg a hangos részeken:** a jel nagyobb, mint amit a kimenet elbír. Ezt hívjuk **túlvezérlésnek**.

## Ha szaggat
1. Ha a program felül könnyítést ajánl, nyomd meg az [Átállítás](ui:la2.apply) gombot. Ha nem tetszik az eredmény,
   vissza tudod vonni.
2. Zárd be a gépet terhelő programokat, például a játékot vagy a videóvágót.
3. Az [Eszközök](ui:nav.tools) lapon nyisd meg a [Hangminőség](ui:sq.title) ablakát, és válaszd a
   [Kis gépigény](ui:sq.tierLow) fokozatot.
4. **Linuxon és macOS-en:** a [Beállítások](ui:nav.settings) → [Hangkimenet](ui:dev.tabOutput) lapon emeld a
   [Pufferméret](ui:ao.buffer) értékét. A **puffer** előre elkészített hangtartalék: nagyobb pufferrel ritkább az akadás, de
   nő a késés. Windowson ezt a rendszer szabja meg.
5. Ha a zene külső lemezről vagy hálózatról jön, próbáld ki egy, a gépen lévő fájllal. Ha az jó, a beolvasás lassú.
   Segíthet a [Beállítások](ui:nav.settings) → [Lejátszó](ui:dev.tabPlayer) lapon a
   [Szám betöltése a memóriába](ui:ao.preload) (a [További beállítások](ui:set.more) alatt). Amíg a szám nem töltődött be
   teljesen, a szám eleje még akadozhat.

## Ha torz
1. Nyisd meg a [Hangzás](ui:view.sound) lapot, és válaszd az [Equalizer](ui:mod.eq) modult.
2. Nyomd meg az **Auto Preamp** gombot. A **Preamp** az alaphangerő a hangszínszabályzó előtt: ha valamit kiemelsz, ezt
   lejjebb kell venni.
3. Kapcsold be a [Limiter](ui:mod.limiter) modult. Ez megfogja a túl nagy csúcsokat.
4. Váltogass a [Feldolgozott](ui:ab.processed) és az [Eredeti](ui:ab.original) között. Ha az eredeti is torz, a felvétel
   vagy a hangfal a hibás.
5. Vedd lejjebb a hangerőt az erősítőn. A hangfal is torzíthat.

## Mit hallasz tőle?
Ha a jó okot találtad meg, a hiba azonnal vagy néhány másodperc múlva megszűnik.

## Gyakori hibák
- **Több kiemelés egymás után.** A hangszínszabályzó, a mélykiemelés és a hangerőfüggő korrekció együtt sokat hozzáad.
  Kapcsold ki őket egyesével.
- **Bluetooth.** A rádiós kapcsolat is kihagyhat. Próbáld ki vezetékkel.
- **Hangos zaj DSD-fájlnál.** Azonnal halkíts. Kapcsold ki a [Beállítások](ui:nav.settings) →
  [Lejátszó](ui:dev.tabPlayer) lapon a [DSD natívan (natív DSD vagy DoP)](ui:ao.dsdDop) lehetőséget (a [További beállítások](ui:set.more) alatt): a készüléked
  valószínűleg nem ismeri ezt a módot. A **DSD** egy különleges, nagy felbontású zenei formátum.

## Korlátok
- Ha a felvétel maga torz, azt nem lehet utólag kijavítani.
