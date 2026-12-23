---
id: vezerles-telefonrol
title: "Vezérlés telefonról vagy másik gépről"
lang: hu
group: kezdo
order: 6
platforms: [linux, pi, windows, macos]
keywords: [távirányító, telefon, QR-kód, párosítás, Wi-Fi, Bluetooth]
phrases: [nem látja a telefonom a gépet, telefonról irányítani, távvezérlés, mobil alkalmazás, másik számítógép vezérlése]
related: [elso-inditas, zenelejatszas]
checked: 15b7bf5
---

**Röviden:** androidos telefonról vagy egy másik gépről is irányíthatod a zenét és a hangbeállításokat.

## Mire jó?
A kanapéról léptetheted a számokat, állíthatod a hangerőt és a hangzást. Hasznos akkor is, ha a zenét egy képernyő nélküli
gép játssza.

## Mikor használd?
Ha a telefon és a gép ugyanazon az otthoni hálózaton van. Nyilvános Wi-Fin ne kapcsold be, mert a kapcsolat titkosítatlan.

## Telefon párosítása
1. Telepítsd a telefonra az **Aqulify Remote** alkalmazást az Aqulify honlapjáról.
2. A gépen, az [Eszközök](ui:nav.tools) lapon nyomd meg a [Telefon párosítása](ui:tools.btnRemote) gombot.
3. Kapcsold be a [Hálózati elérés a telefonos távirányítóhoz](ui:remote.enable) lehetőséget. Megjelenik egy QR-kód.
4. A telefonon válaszd az új gép párosítását, és olvasd be a QR-kódot.

A **párosítás** azt jelenti, hogy a gép megjegyzi a telefonodat. Párosítás nélkül senki nem vezérelheti a gépet.

## Másik gép vezérlése
1. A másik gépen is nyisd meg a távirányító ablakát, kapcsold be a hálózati elérést, és hagyd nyitva. Ott látod a címet
   és a 6 jegyű kódot.
2. Ezen a gépen, az [Eszközök](ui:nav.tools) lapon válaszd a [+ Gép hozzáadása…](ui:target.addMachine) gombot.
3. Írd be a címet és a kódot, majd nyomd meg a [Párosítás és vezérlés](ui:target.btnPair) gombot.
4. Felül megjelenik, melyik gépet vezérled. Visszatérni a [Vissza a saját géphez](ui:target.switchBack) gombbal tudsz.

## Mit hallasz tőle?
A hang nem változik. A zene továbbra is azon a gépen szól, amelyiket vezérled.

## Gyakori hibák
- **Lejárt a kód.** A kód rövid ideig érvényes. Nyomd meg az [Új kód](ui:remote.newCode) gombot.
- **A telefon látja a gépet, de nem kapcsolódik.** A gép tűzfala zárhatja ki. Ha az ablakban megjelenik hozzá egy parancs,
  azt a [Másolás](ui:remote.firewallCopy) gombbal kimásolhatod.
- **Nem ugyanaz a hálózat.** Vendég-Wi-Firől vagy mobilnetről a telefon nem látja a gépet.
- **A telefonról nem módosíthatók a zenei mappák.** Ehhez a gépen, a párosított eszközök listájában külön jogot kell adni:
  jelöld be a telefon mellett az **Admin** négyzetet.

## Korlátok
- A telefonos alkalmazás Androidra készült.
- Tartalékként Bluetoothon is működik, ha a gép Windowst vagy Linuxot futtat. macOS-en ez nincs.
- Elveszett telefont a párosított eszközök listájában az [Eltávolítás](ui:remote.revoke) gombbal tilthatsz le.
