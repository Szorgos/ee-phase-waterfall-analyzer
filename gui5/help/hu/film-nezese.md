---
id: film-nezese
title: "Filmek nézése"
lang: hu
group: zene
order: 7
platforms: [linux, windows, macos]
keywords: [film, sorozat, epizód, évad, videó, felirat, hangsáv, kép, jelölés, ismétlés, időzítő, kisablak]
phrases: [nem indul el a következő rész, két felirat egyszerre, sötét a film, fekete csík a képen, halk a beszéd a filmben, magától álljon le elalváskor, egy jelenetet ismételni, másik hang a filmhez, nagyobb felirat]
related: [billentyuk, video-kesik, sor-es-lejatszo, kompresszor]
checked: 049115a
---

**Röviden:** a film a [Most szól](ui:nav.cover) lapon megy, a hangján a beállított EQ és korrekció is dolgozik. A képen lévő gombok mögött van minden más.

## Lépések
1. Nyisd meg a filmet az alsó sáv [Megnyitás](ui:video.open) gombjával, vagy húzd az ablakra.
2. Mozdítsd meg az egeret a képen: megjelennek a gombok. Néhány másodperc után eltűnnek.
3. Kattints egy gombra, és a lapján állítsd be, amit szeretnél. Az Esc bezárja a lapot.

Csak azok a sorok látszanak, amelyeket a géped és a motor is tud.

## Sorozat nézése
- **Kattints egy részre:** a mappa többi filmje is bekerül ide: [Lejátszási sor](ui:queue.title), sorrendben.
- **A rész végén magától indul a következő,** ha a fájlnevekből látszik, hogy ugyanannak a sorozatnak a folytatása: például S01E02, 1x02 vagy „2. rész”. Az utolsó tíz másodpercben a kép sarkában egy kártya mutatja, mi jön. A [Lejátszás most](ui:video.playNow) azonnal indítja, a [Mégse](ui:common.cancel) után a program ennek a résznek a végén megáll. Külön filmeknél a végén mindig megáll.
- **Léptetés bármikor:** a [Következő](ui:np.next) és az [Előző](ui:np.prev) gombbal, vagy a Shift+N és a Shift+P billentyűvel.
- **A hang és a felirat nyelve megmarad:** amit az egyik résznél választasz, azt a többi is megkapja, ha van benne ilyen sáv.

## Felirat
- **Kinézet:** három kész stílus közül választhatsz, vagy a [Saját](ui:video.st.custom) gombbal te állítod be a betűt, a színt, a körvonalat és a hátteret. A kinézet minden filmre érvényes; a formázott felirat megtartja a sajátját.
- **[Második felirat](ui:video.sub2):** két nyelv látszik egyszerre. Képes felirat másodiknak nem választható.
- **[Felirat olvasása](ui:video.read):** a film szövege listában, keresővel. Egy sorra kattintva a film odaugrik. Hosszú filmnél a szöveg fokozatosan töltődik be. Ha megszakad, az [Újra](ui:chart.retry) gombbal újrakezdheted. Képes feliratnak nincs olvasható szövege.
- **[Igazítás hallás után](ui:video.alignTitle):** ha a felirat csúszik, kattints arra a sorra, amit épp hallasz.

## Hangsáv
- **[Éjszakai mód](ui:video.night):** a halk beszéd hangosabb, a robbanás halkabb. A [Kompresszor](ui:mod.compressor) modul dolgozik ilyenkor. Ha a [Limiter](ui:mod.limiter) ki volt kapcsolva, a program bekapcsolja, hogy a hang ne torzítson. Minden filmre érvényes, a saját kompresszorbeállításodat nem írja át. Ha film közben a Kompresszorhoz nyúlsz, a mód kikapcsol.
- **[Külön hangfájl a filmhez…](ui:video.audioFile):** például más nyelvű hang egy másik fájlból. Az X visszaadja a film saját hangját. A program ennél a filmnél legközelebb is ezt használja. MP3-fájlnál a hang kb. 25 ezredmásodperccel később szólhat; ha zavar, ebben a sorban igazíthatod: [A hang késik / siet](ui:video.audioDelay).
- **[Csatornák](ui:os.tab):** a [További beállítások](ui:eq.moreMenu) alatt van. Kétnyelvű filmnél itt választhatod a bal vagy a jobb oldalt. A két oldalt fel is cserélheted, vagy [Mono](ui:video.ch.mono) hangot kérhetsz. Többcsatornás hangnál ez a rész nem látszik.
- **[A hang késik / siet](ui:video.audioDelay):** csak hibás filmhez vagy külön hangfájlhoz kell, a program a saját késését magától kiegyenlíti.

## Kép
- **[Fekete csíkok levágása](ui:video.crop):** a képbe égetett fekete szélek eltüntetése.
- **[Kép finomítása](ui:video.fine):** fényerő, kontraszt, telítettség és gamma. A [Előtte / Utána vonal](ui:video.compareLine) balra az eredetit, jobbra a beállítottat mutatja, és közben megállítja a filmet. A vonalat húzhatod.
- **[Jegyezd meg ennél a filmnél](ui:video.keepPicture):** enélkül a finomítás csak a film végéig él.

## Fejezetek és jelölések
A [Jelölés ide](ui:video.markHere) megjegyzi a helyet. A jelölések a [Fejezetek](ui:video.chapters) gomb alatt vannak, képpel; átnevezheted és törölheted őket. Az idővonalon kis rombusz jelzi mindegyiket.

## Több
- **[Kisablak](ui:video.mini):** a film egy kis, külön ablakban megy, a többi program fölött; a kép helyén lévő gombbal hozod vissza. Néhány Linux-asztalon nem maradhat felül, ilyenkor a program ezt kiírja.
- **[Részlet ismétlése](ui:video.loop):** az első kattintás a részlet kezdete, a második a vége. A két fogantyú az idővonalon húzható. A harmadik kattintás befejezi. A program nem jegyzi meg.
- **[Elalvásidőzítő](ui:video.sleep):** a megadott idő után megáll a lejátszás. Egy perccel előtte szól, és egy gombbal kitolhatod.
- **[Megállás a film végén](ui:video.stopAtEnd):** a sor következő darabja nem indul el.
- **Billentyűk film közben:** Szóköz: szünet, ← és →: 5 másodperc, F: teljes képernyő, K: kisablak, C: felirat, D: második felirat, T: felirat olvasása, E: Előtte / Utána, N: éjszakai mód, J: jelölés, R: ismétlés, M: némítás, S: pillanatkép.
- Mindet átírhatod a [Beállítások](ui:nav.settings) → [Billentyűk](ui:keys.title) lapon.

## Gyakori hibák
- **Nem indul el a következő rész.** A fájlnevekből nem derül ki a sorrend, vagy kimaradt egy rész. A [Következő](ui:np.next) gomb ilyenkor is léptet.
- **Nem tűnik el a fekete csík.** Ha a film szélesebb a képernyőnél, a csík nem a film része. Ilyenkor a [Képarány](ui:video.aspect) sorban a [Kitöltés](ui:video.aspect.fill) segít, de a kép széléből elvesz.
- **A második felirat felül van.** Ha az első formázott vagy képes, a kettő takarná egymást.
- **Ismét a film saját hangja szól.** A külön hangfájlt áthelyezték vagy törölték.
- **Linuxon nem elég folyamatos egy 60 képes film.** A régebbi, X11-es munkamenetben néhány képkocka kimaradhat, a hang közben szinkronban marad. Wayland-munkamenetben simább lehet.

## Videó Macen
- A videó Macen még kísérleti. Egy külön csomag kell hozzá; a zene nélküle is szól.
- Ha a csomag hiányzik, a [Csomag beszerzése…](ui:video.pkg.get) gomb megmutatja a teendőt. Később a [Beállítások](ui:nav.settings) → [Lejátszó](ui:dev.tabPlayer) lapon találod.
- **A film nem indul el, és a keresztváltóról ír.** Az aktív keresztváltó a film hangjára nem hat, ezért a magassugárzó a mély hangokat is megkapná. Előbb csatlakoztass teljes sávú hangszórót vagy fejhallgatót, és válaszd ki a rendszer kimeneteként is. A keresztváltót csak utána kapcsold ki.

## Korlátok
- A jelölések és a megjegyzett beállítások csak ezen a gépen vannak meg.
- Hálózati címről nyitott filmnél a jelölés csak a program bezárásáig él, a beállításokat a program nem jegyzi meg. A felirat ott nem olvasható végig, és a fekete csíkokat sem keresi meg.
- A beállítások a filmfájlt nem változtatják meg.
