---
id: latvany-nezet
title: "Fényjáték: öt 3D-s kép a zenéhez"
lang: hu
group: hangzas
order: 21
platforms: [linux, pi, windows, macos]
keywords: [fényjáték, látvány, 3D, időcső, alagút, tölcsér, gyöngyök, gyöngycső, sztereó, színvilág]
phrases: [zenére mozgó 3D kép, mit jelentenek az irányok, szédülés alagút, nyugodt mozgás]
related: [vizeses, analog-nezet, grafikon-kezelese]
checked: be48442d
---

**Röviden:** öt valódi zenei spektrumból rajzolt, 3D-s látvány, amelyek a hangot nem változtatják meg.

## Mit jelentenek az irányok?
- **Hangmagasság:** az [Időcső](ui:vis.kind.tube), a [Gyöngyök](ui:vis.kind.pearls) és a [Gyöngycső](ui:vis.kind.pearltube)
  esetében balról jobbra halad a mélytől a magasig; az [Alagút](ui:vis.kind.tunnel) és a [Tölcsér](ui:vis.kind.funnel)
  gyűrűiben alul vannak a mélyek, felül a magasak.
- **Hangerő:** a tengelytől mért távolság (vagy a Gyöngyöknél a magasság) mutatja, milyen erős az adott hang.
- **Számok:** a csövek alatt a frekvencia áll, a Gyöngyöknél a frekvencia, a szint (dB, a zene mostani csúcsához mérve) és az
  eltelt idő (s).
- **Idő:** az Időcső és a Gyöngycső körben mutatja az elmúlt néhány másodpercet; az Alagútban és a Tölcsérben a gyűrűk
  egymás mögött követik az időt; a Gyöngyöknél a régebbi hangok hátrafelé távolodnak.
- **Bal és jobb oldal:** az [Alagút](ui:vis.kind.tunnel) és a [Tölcsér](ui:vis.kind.funnel) bal fele a bal csatorna, jobb
  fele a jobb csatorna. Ha a motor régebbi, és nem küld külön bal/jobb spektrumot, mindkét oldal a közös spektrumot
  mutatja, és erről kis felirat tájékoztat a képen.

## Lépések
1. Nyisd meg a [Hangzás](ui:view.sound) lapot, és felül válaszd a [Fényjáték](ui:vis.tab) nézetet.
2. Válassz az öt látvány közül, majd a színsávval válassz színvilágot (minden látvány külön megjegyzi a saját színét).
   A [Szivárvány](ui:vis.pal.szivarvany) a hangmagasságot színezi, a többi színvilág a hangerőt; a gyöngyök színe mindig a
   hangmagasságot mutatja.
3. **Forgasd el:** húzd az egérrel, a görgővel nagyíts. Billentyűzettel a nyilak, a + és a −, a Home pedig visszaállít.
   Magától egyik látvány sem fordul el.
4. A [Beállítások](ui:nav.settings) gomb alatt a csöveknél az [Átmérő](ui:vis.diameter) és a [Forgás](ui:vis.turnMode)
   állítható: a cső a zene ütemére fordul, vagy a megadott idő alatt. A többi látványnál a sebesség, az Alagútnál az irány
   ([Szembe jön](ui:vis.tunnel.toward) / [Távolodik](ui:vis.tunnel.away)) és a mozgást ([Nyugodt](ui:vis.tunnel.calm) /
   [Élénk](ui:vis.tunnel.lively)).
   Ugyanitt a [Minőségi fokozat](ui:vis.level) is választható: a magasabb fokozat szebb képet ad, de jobban terheli a
   videokártyát. Ez a beállítás közös a 3D vízeséssel. Ha a rajz tartósan sok a gépnek, magától takarékosabbra vált.
5. A [Teljes képernyő](ui:analog.fullscreen.enter) gombbal vagy dupla kattintással nagyíthatod ki.

## Nyugalom és csökkentett mozgás
- Ha az Alagút mozgása zavaró, hagyd [Nyugodt](ui:vis.tunnel.calm) állásban: ilyenkor nem imbolyog, és a kép közepe áll.
- Ha a rendszeredben be van kapcsolva a csökkentett mozgás, egyik látvány sem forog vagy imbolyog, csak az alak követi
  a zenét.

## Mit hallasz tőle?
Semmit. A látvány csak a kimenő hang képét rajzolja meg.
