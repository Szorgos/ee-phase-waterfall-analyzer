---
id: tobb-kimenet-keresztvalto
title: "Több kimenet és keresztváltó"
lang: hu
group: hangzas
order: 15
platforms: [linux, pi, macos]
keywords: [több hangkártya, zóna, keresztváltó, mélysugárzó, magassugárzó, késleltetés]
phrases: [két hangkártya egyszerre, mélynyomó külön kimeneten, több szobában szóljon, aktív hangfal]
related: [hangutankenti-eq, mono-melyvagas, kizarolagos-mod-asio]
checked: 8362dfa
---

**Röviden:** egyszerre 2–4 hangkártyára is küldhetsz hangot. Vagy mindegyik saját beállítással szól, vagy mindegyik a
hang egy részét kapja.

## Mire jó?
- **Független zónák:** minden kimenetnek saját, teljes hangbeállítása van. Például a fejhallgató a saját profiljával, a
  hangfal szobakorrekcióval szól.
- **Aktív keresztváltó:** a program a hangot mélyre és magasra (vagy több sávra) vágja, és minden sávot más kimenetre
  küld. Például mélysugárzó és kis hangfalak.

## Mikor használd?
Ha több hangkártyád vagy DAC-od van (a DAC alakítja a digitális jelet analóg hanggá), és mindet egyszerre akarod
használni.

## Mi kell hozzá?
Linux, Raspberry Pi vagy macOS, és legalább két kimeneti eszköz. Windowson ez a funkció nincs meg.

## Lépések
1. A [Hangzás](ui:view.sound) lapon a modulok között nyisd meg a [Kimenetek](ui:mo.tab) modult.
2. Válassz [Üzemmód](ui:mo.mode) beállítást: [Független zónák](ui:mo.modeZones) vagy
   [Aktív keresztváltó](ui:mo.modeXover).
3. Állítsd be a [Kimenetek száma](ui:mo.count) értéket. Az 1. kimenet az az eszköz, amelyet a
   [Beállítások](ui:nav.settings) → [Eszköz](ui:dev.tabDevice) lapon választottál.
4. A többi kimenetnél a [Hangkártya](ui:mo.device) listából válassz eszközt, és kapcsold be.
5. **Keresztváltónál:** válaszd ki a [Meredekség](ui:mo.slope) értékét, és add meg a
   [Vágási pontok (Hz)](ui:mo.xover) mezőket.
6. Kimenetenként igazíthatsz: [Erősítés](ui:mo.gain), [Késleltetés](ui:mo.delay) és
   [Polaritás fordítva](ui:mo.invert).
7. **Zónáknál:** a [Szerkesztés](ui:mo.edit) gombbal válaszd ki, melyik kimenet beállításait állítod.

## Mit hallasz tőle?
Zónáknál minden kimenet a saját beállításával szól. Keresztváltónál minden hangszóró csak a neki való tartományt kapja.

## Gyakori hibák
- **Védtelen magassugárzó.** Teljes hang is juthat rá, például ha a program kilép, vagy a keresztváltó ki van kapcsolva.
  macOS-en a beépített lejátszó is teljes sávval szól, mert arra a keresztváltó nem hat.
  Tegyél elé védőkondenzátort (ez egy alkatrész, amely a mélyet nem engedi át), és először halkan próbáld.
- **Nem veszed észre, hogy másik kimenetet szerkesztesz.** A [Szerkesztett kimenet:](ui:mo.editing) felirat mutatja.

## Korlátok
- Linuxon a 2–4. kimenet nincs mintapontosan összehangolva az elsővel.
- Ha a 2–4. kimenet hangkártyáját kihúzod, az a kimenet elnémul. Linuxon és macOS-en bekapcsolt keresztváltónál a fő
  kártya kihúzásakor minden kimenet elnémul, amíg a kártya vissza nem jön (macOS-en valódi hangkártyával még nem
  próbáltuk).
- A mentett keresztváltó induláskor visszaáll (ha a visszaállítás be van kapcsolva); a független zónák a visszaállításig
  kikapcsolva maradnak.
- macOS-en ez a beépített lejátszóra most nem hat, a többi program hangjára hat.
