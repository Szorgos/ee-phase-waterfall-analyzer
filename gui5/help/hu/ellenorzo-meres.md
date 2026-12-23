---
id: ellenorzo-meres
title: "Ellenőrző mérés: segített a javítás?"
lang: hu
group: meres
order: 4
platforms: [linux, pi, windows, macos]
keywords: [ellenőrzés, finomítás, kör, szobakorrekció]
phrases: [jobb lett a javítás után, hatott-e a korrekció, újramérés, megmérném mit javult]
related: [elso-szobameres, gorbek-olvasasa, bal-jobb-bekotes]
checked: 8362dfa
---

**Röviden:** a javítás bekapcsolása után újramérsz, és számokban látod, közelebb került-e a hang a célhoz.

## Mire jó?
A javítás számítás, a szoba viszont valóságos. Az ellenőrző mérés megmutatja, mi lett belőle. Ha maradt eltérés, a program
finomítást is ajánlhat.

## Mikor használd?
A szobakorrekció alkalmazása után, még mielőtt elpakolnád a mikrofont.

## Lépések
1. Mérj, és alkalmazd a szobakorrekciót. Enélkül nincs mivel összehasonlítani.
2. A mérés nézetében nyomd meg az [Ellenőrző mérés…](ui:verify.openBtn) gombot.
3. Tedd vissza a mikrofont **ugyanarra a helyre**, ahol az első mérésnél volt. A program kiírja, hányadik hely következik.
4. Nyomd meg az [Ellenőrző mérés indítása](ui:verify.startSweep) gombot, és maradj csendben.
5. Ismételd meg a többi helyen is, majd nyomd meg az [Eredmény megtekintése](ui:verify.viewResult) gombot.
6. Az [Ellenőrzés](ui:verify.sectionTitle) résznél nézd meg, csökkent-e az eltérés a céltól.
7. Ha a program finomítást javasol, alkalmazhatod, és mérhetsz még egy kört.

## Mit hallasz tőle?
A méréstől semmit. A finomítás kis változás: a nagy munkát az első korrekció végezte el.

## Gyakori hibák
- **Máshová tetted a mikrofont.** Így a helyek különbségét méred, nem a javítást.
- **Más mikrofonnal mérsz, mint először.** A program figyelmeztet, mert az összevetés pontatlan lesz.
- **Közben állítottál az EQ-n.** Mérd újra az összes helyet a mostani beállítással.
- **A nullát hajszolod.** Ha az eltérés kisebb, mint a mérési helyek közti különbség, a program is megáll.

## Korlátok
- Ha az ellenőrző mérés telefonnal készült, finomítás nem készül, és a korrekció nem változik.
- Csak a korrekció szól közben. A hangszínező modulok, például a Loudness, ki vannak kapcsolva.
- A mély völgyeket finomítással sem lehet feltölteni. Ezen a hangfal vagy a hely mozgatása segít.
- Fájlból betöltött mérésnél a finomítás nem alkalmazható.
