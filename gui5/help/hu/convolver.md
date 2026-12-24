---
id: convolver
title: "Convolver: javítás hangfájlból"
lang: hu
group: hangzas
order: 5
platforms: [linux, pi, windows, macos]
keywords: [konvolver, impulzusválasz, IR, WAV, IRS, szobakorrekció]
phrases: [hangfájl betöltése javításnak, más programban készült szobakorrekció, irs fájl]
related: [varhato-gorbe, elso-szobameres, parametrikus-eq, preamp-tulvezerles]
checked: 8362dfa
---

**Röviden:** a Convolver egy fájlban tárolt, kész hangátalakítást tesz rá a zenére.

## Mire jó?
Egy szoba, egy fejhallgató vagy egy szűrő hatását le lehet írni egy rövid hangfájlban. Ennek a neve **impulzusválasz**,
röviden **IR**. Olyan, mint egy ujjlenyomat. A Convolver ezt a fájlt alkalmazza minden hangra, ami átmegy rajta.

## Mikor használd?
- Ha egy szobamérő programból kész **korrekciós szűrőt** kaptál WAV- vagy IRS-fájlban.
- Ha a fejhallgatódhoz valaki ilyen fájlt készített.

Ha az Aqulify saját szobamérését használod, erre nincs szükséged: az az EQ-ba írja a javítást.

## Lépések
1. Nyisd meg a [Hangzás](ui:view.sound) lapot, és válaszd a [Convolver](ui:mod.convolver) modult.
2. Halkíts le. Ismeretlen fájl meglepően hangos lehet.
3. Nyomd meg a [WAV / IRS Tallózása...](ui:cv.browse) gombot, és válaszd ki a fájlt. A képen megjelenik a tartalma.
4. A modul a betöltéskor magától bekapcsol. A kapcsolójával bármikor kikapcsolhatod.
5. Emeld vissza a hangerőt, és váltogass a [Feldolgozott](ui:ab.processed) és az [Eredeti](ui:ab.original) között.

Ha csak kipróbálnád, a [Példa Szoba (48k)](ui:cv.sampleRoom) és a [Példa Fejhallgató](ui:cv.sampleHp) gomb egy-egy
mintafájlt tölt be. Ezek nem a te szobádhoz és fejhallgatódhoz készültek.

Ha a szűrőt meg szeretnéd tartani, mentsd el profilba a [Mentés új profilként](ui:preset.saveAs) ponttal; erről a
Beállítás mentése és készülékhez kötése cikk szól.

## Mit jelentenek a beállítások?
- [IR szélesség](ui:ctl.irWidth) – mennyire térjen el egymástól a bal és a jobb oldal. A 100% az eredeti.
- **Autogain** – a fájl hangerejét kiegyenlíti, hogy ne legyen túl hangos vagy túl halk. Hagyd bekapcsolva.
- **Dry** és **Wet** – az eredeti és az átalakított hang aránya. Korrekcióhoz csak a Wet szóljon; így indul.

## Mit hallasz tőle?
Azt, ami a fájlban van: korrekciónál egyenletesebb hangot, teremhangzásnál visszhangot.

## Gyakori hibák
- **Visszhangos lett a zene.** Nem korrekciót töltöttél be, hanem a szoba nyers felvételét. A mérőprogramból a javító szűrőt
  mentsd ki.
- **Kétszer javítasz.** Ha a fájl már tartalmazza a javítást, az EQ-ban ne legyen ugyanaz még egyszer.
- **Hiányzó fájlt jelez a program.** Olyan profilt importáltál, amelyik másik fájlra hivatkozik. Töltsd be azt is
  a [WAV / IRS Tallózása...](ui:cv.browse) gombbal.

## Korlátok
- Windowson az 5.3.0-tól a Convolver számításai elsőbbséget kapnak, hogy terhelt gépen se akadjon meg miattuk a hang.
- Egy-, két- és négycsatornás fájlt fogad.
- 48 kHz-en legfeljebb kb. 5,5 másodperces fájl fér bele. Korrekcióhoz ez bőven elég.
- Ha a fájl maga késést tartalmaz, a hang is annyit késik. Videónál ez zavarhat.
