---
id: frissites-hibabejelentes
title: "Frissítés és hibabejelentés"
lang: hu
group: kezdo
order: 12
platforms: [linux, pi, windows, macos]
keywords: [frissítés, új verzió, hiba, napló, adatvédelem]
phrases: [hogyan frissítsem, van-e új verzió, hibát találtam, hova írjak ha rossz, elromlott valami, lefagyott a program]
related: [nem-szol-semmi, torz-vagy-recseg]
checked: 8362dfa
---

**Röviden:** így jutsz az új verzióhoz, és így szólhatsz, ha valami elromlott.

## Frissítés
A program naponta legfeljebb egyszer megnézi, van-e új verzió, és szól, ha van. Azonosítót közben nem küld.

1. Nyisd meg a [Beállítások](ui:nav.settings) → [Általános](ui:dev.tabGeneral) lapot.
2. A [Frissítések](ui:upd.section) résznél nyomd meg a [Keresés most](ui:upd.checkNow) gombot.
3. Ha van új verzió, elolvashatod, mi változott. Utána nyomd meg a [Frissítés](ui:upd.update) gombot.
4. Innen gépenként más:
   - **Windows:** a program letölti és ellenőrzi a telepítőt. Hagyd jóvá a Windows kérdését. Az Aqulify közben bezárul, majd
     újraindul. Frissítéskor a telepítő szükség esetén újraindítja a Windows hangszolgáltatását is, ilyenkor a hang egy
     pillanatra megszakad. Ha ez nem sikerül, a gépet újra kell indítani: kézzel futtatott telepítőnél ezt a záró oldal
     kiírja, a programból indított frissítés viszont nem szól. Ha frissítés után a beállításaid nem hatnak a hangra, indítsd
     újra a gépet.
   - **macOS:** a letöltött lemezkép megnyílik. Lépj ki az Aqulify-ból a menüsor ikonjánál, húzd az új Aqulify-t az
     Alkalmazások mappába a régi helyére, és indítsd el.
   - **Linux, Raspberry Pi:** a program kiírja a géphez illő parancsot. A [Másolás](ui:upd.copy) gombbal kimásolod, majd
     a terminálban (parancssorban) futtatod. Néhány rendszeren az új verzió a rendszerfrissítésekkel együtt is megérkezik.

Windowson és macOS-en a program letöltés előtt megkérdezi, folytatod-e. Az új verzió első indításakor egyszer megjelenik az
[Újdonságok](ui:whatsNew.title) lista.

A beállításaid és a profiljaid megmaradnak.

## Hiba bejelentése
1. Nyisd meg a felső sávban a három pontot ([További műveletek](ui:ui5.moreMenu)), és válaszd a
   [Hibát jelentek](ui:er.reportBtn) pontot.
2. Jelöld meg, mi a baj.
3. Írd le röviden, mit csináltál közvetlenül előtte. Ez segít a legtöbbet.
4. Nézd át, mi megy el; az ablak megmutatja. Utána nyomd meg a [Küldés](ui:er.sendBtn) gombot.
5. A végén kapsz egy azonosítót. Ha máshol is írsz a hibáról, ezt add meg.

Ha nincs internet, a [Mentés fájlba](ui:er.saveBtn) gombbal elmentheted a jelentést.

## Milyen adat megy el?
A program verziója, a rendszer adatai, a hang útja, a hangkártya gyári típusa, a motor utolsó naplósorai, és az, amit te
írsz a mezőbe. Név, gépnév, mappanév és cím nem. A jelentést 90 napig tároljuk.

Az automatikus, névtelen jelentés külön kapcsoló: [Névtelen hibajelentés](ui:er.setting). Csak akkor működik, ha
bekapcsoltad, és bármikor kikapcsolhatod.

## Gyakori hibák
- **Nem sikerül a frissítés.** Nyomd meg újra a [Frissítés](ui:upd.update) gombot: a kiadás oldala nyílik meg, ahonnan
  kézzel is letöltheted.
- **Személyes adatot írsz a leírásba.** A program igyekszik ezeket kiszűrni, de biztosabb, ha nevet, címet, jelszót
  bele sem írsz.

## Korlátok
- Másik gépről vezérelve a frissítés nem indítható el. Azt azon a gépen kell elvégezni, amelyiken az Aqulify fut.
