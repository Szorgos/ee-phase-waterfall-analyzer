---
id: audiofil-huncutsag
title: "Audiofil úri huncutság: ami várhat, az vár"
lang: hu
group: beallitasok
order: 20
platforms: [linux, pi, windows, macos]
keywords: [RAM-lejátszás, memóriarögzítés, mlock, VirtualLock, valós idejű hangszál, hangszál elsőbbsége, SCHED_FIFO, MMCSS, szünetelő grafikon, háttérmunka, NAS, audiofil]
phrases: [zene lejátszása memóriából, a grafikon szünetel, eltűnt a spektrum, kevesebb terhelés zenehallgatás közben]
related: [grafikon-kezelese, kizarolagos-mod-asio, terhelesjelzo, zenelejatszas]
checked: 25014c61
---
**Röviden:** amíg szól a zene, a program félretesz néhány, a hanghoz nem kellő munkát. A hangmintákhoz nem nyúl.

## Hol van?
A [Beállítások](ui:nav.settings) [Lejátszó](ui:dev.tabPlayer) lapjának legalján, a ritkán kellő beállítások között, a neve
[Audiofil úri huncutság](ui:quiet.name).

## Mi történik, ha bekapcsolod?
- **RAM-lejátszás:** a szám betöltődik a memóriába, és onnan szól. Ha teljesen bent van, a lemezhez vagy a NAS-hoz a szám
  végéig nem kell nyúlni.
- **Előtöltés NAS-ról:** a sor következő száma is előre betöltődik, így váltáskor nem a hálózatra vár.
- **Memóriarögzítés** (Linuxon mlock vagy a lapozás tiltása, Windowson VirtualLock): azt kérjük a rendszertől, hogy a zenét ne
  tegye ki a memóriából a lemezre. A rendszer ezt korlátozhatja.
- **Szünetelő grafikonok:** amíg szól a zene, a grafikonok és a kivezérlésmérők állnak. A grafikont a
  [Mutasd most](ui:quiet.showNow) gomb hozza vissza.

## Ami kikapcsolva is így van
- **Háttérmunka:** a zenetár magától induló átnézése és a frissítéskeresés megvárja a zene végét, de legfeljebb 2 órát. Amit te
  indítasz el, az zene közben is azonnal fut.
- **Hangszál elsőbbsége:** Linuxon közvetlen ALSA-kimeneten SCHED_FIFO-t, Windowson WASAPI-kimeneten MMCSS-t kérünk. Linuxon
  a megosztott kimeneten a hangszál normál elsőbbségű. Amit a rendszer visszajelez, azt a kapcsoló alatt látod.
- **Önálló hangmotor:** Linuxon és Windowson a hang külön folyamatban készül, ezért a felület bezárása nem állítja le. macOS-en
  a motor és a felület egy alkalmazás.

## Mit ír a kapcsoló alatti sor?
A tényleges állapotot, nem a kapcsoló állását. Ha a rendszer csak a memória egy részét engedi rögzíteni, vagy a hangszál csak
normál elsőbbséget kapott, azt is kiírja. A mód rádiónál, más program hangjánál és szobamérés közben nem hat.

## Mi nincs benne?
- CPU-mag izolálása (egy processzormag elvétele a többi programtól).
- Governor és boost állítása (a processzor órajelének átállítása).
- C-state és DMA-latency tiltása (a processzor pihenésének letiltása).
- PREEMPT_RT kernel (másik rendszermag).
- Szolgáltatások leállítása és a hálózat lekapcsolása.

Az ok: a rendszeredbe nem nyúlunk bele. A telefonos vezérlés, a hálózati lejátszás és a többi programod ugyanúgy működik.

## Ha nem fér be a szám
Nagyon nagy fájlnál vagy kevés szabad memóriánál a szám az eredeti helyéről szól. A többi rész akkor is működik.

## Akkor minek van?
Mert jóleső érzés, hogy ami várhat, az megvárja a zene végét. Úri huncutság. Azt nem állítjuk, hogy jobban szól tőle.
