---
id: pi-kis-kijelzo
title: "Raspberry Pi kis kijelzővel"
lang: hu
group: beallitasok
order: 8
platforms: [pi, linux]
keywords: [Raspberry Pi, kis kijelző, érintőképernyő, VU, orsós, lemezjátszó]
phrases: [kis érintős képernyő, málna pi kijelző, 7 colos képernyő, hiányoznak a menük a kis kijelzőn]
related: [analog-nezet, megjelenes-nyelv, vezerles-telefonrol]
checked: 15b7bf5
---

**Röviden:** kis érintőképernyőn a program egyszerűbb nézetre vált: borító, analóg gép és néhány nagy gomb.

## Mire jó?
Egy tenyérnyi kijelzőn a teljes felület használhatatlanul apró. A kis nézet csak azt mutatja, ami egy polcon álló lejátszón
kell.

## Mikor használd?
Ha a Raspberry Pi-hez kisméretű, például 800×480-as kijelzőt kötöttél. Ekkora képernyőn magától bekapcsol.

## Lépések
1. Indítsd el a programot a Pi-n. Kis képernyőn rögtön a kis nézet jelenik meg.
2. Húzd oldalra a gépet, ha másikat szeretnél: [VU](ui:pi.machine.vu), [Orsós](ui:pi.machine.reel) vagy
   [Lemez](ui:pi.machine.tt).
3. Nyisd meg a [Kijelző beállításai](ui:pi.settings) ablakot a fogaskerékkel.
4. Válassz elrendezést: [Teljes](ui:pi.preset.full), [Gép és vezérlők](ui:pi.preset.machineControls) vagy
   [Csak gép](ui:pi.preset.machine).
5. Ha a gombok nem látszanak, érintsd meg a képernyőt. Pár másodperc múlva újra eltűnnek.
6. Az [Asztali](ui:pi.desktop) gombbal a teljes felületre válthatsz.

## Mit hallasz tőle?
Ugyanazt a hangot. Ez csak a kijelző képe, a hangbeállításaid közben is működnek.

## Gyakori hibák
- **Nagy kijelzőn is a kis nézetet szeretnéd.** A [Beállítások](ui:nav.settings) → [Általános](ui:dev.tabGeneral) lapon a
  [Kis kijelző (Pi) nézet](ui:pi.mode.title) résznél válaszd a [Kis kijelző](ui:pi.mode.pi) értéket.
- **Kicsire húztad az ablakot, és nem vált át.** A program a képernyő méretét nézi, nem az ablakét.
- **Beállítani szeretnél valamit, de nincs itt.** Válts a teljes felületre, vagy használd a telefonos alkalmazást.

## Korlátok
- A kis nézetben nincs EQ-szerkesztő és nincs mérés.
- Az automatikus váltás legfeljebb kb. 900×540-es képernyőn történik.
- Kijelző nélküli Pi-t a telefonodról vezérelhetsz.
