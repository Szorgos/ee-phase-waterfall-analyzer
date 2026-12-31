### Újdonságok (5.8.1)

**Letöltés (5.8.1):**
- Windows 10 és 11 (64 bit): [Aqulify-Setup-5.8.1.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.8.1/Aqulify-Setup-5.8.1.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.8.1/Aqulify-Setup-5.8.1.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-5.8.1-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.8.1/Aqulify-5.8.1-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.8.1/Aqulify-5.8.1-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-5.8.1.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.8.1/Aqulify-Linux-5.8.1.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.8.1/Aqulify-Linux-5.8.1.tar.gz.sha256))
- Fedora: [aqulify-5.8.1-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.8.1/aqulify-5.8.1-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_5.8.1-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.8.1/aqulify_5.8.1-1_amd64.deb) · Arch: [aqulify-5.8.1-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.8.1/aqulify-5.8.1-1-x86_64.pkg.tar.zst)
- Raspberry Pi 4 / 5 (Raspberry Pi OS, 64 bit): [aqulify_5.8.1-1.pi1_arm64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.8.1/aqulify_5.8.1-1.pi1_arm64.deb) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.8.1/aqulify_5.8.1-1.pi1_arm64.deb.sha256)) · útmutató: `docs/pi.md`
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

Beszédesebb fejhallgató-görbék, kényelmesebb esti filmezés és könnyedebb Fényjáték. Köszönjük az észrevételeket!

**Fejhallgató a Hangzás lapon**
- **Mért görbe a célhoz képest:** ahol a fejhallgató típusához van mérés, a nyers mért görbe és a célgörbe együtt látszik. A Mért, a Cél, az Eltérés (vonalként vagy sávként), az EQ görbe, az EQ után és a Simított külön kapcsolható, az egér alatt pedig a számok is megjelennek.
- **OPRA-beállításhoz is:** az azonos nevű fejhallgató AutoEq-mérése jelenik meg, a mérő nevével. Ha nincs ilyen mérés, a program kiírja.
- **Látod, melyik célhoz készült a kész EQ:** alapból az a célgörbe látszik; ha nem ismert, vagy a görbéje nem érhető el, a program megmondja, és nem rajzol helyette másikat. Választhatsz másik célt, és egy gombbal saját EQ-t számoltathatsz hozzá. Az OPRA-változatok listájában a cél olvasható néven szerepel.
- A mérés egy másik példányon készült, ezért a saját fejhallgatód eltérhet tőle.

**Kompresszor és Éjszakai mód**
- **Halk jelenet után gyorsan visszaáll a hang:** hosszú halk rész után kb. másfél másodperc alatt tér vissza a rendes szintre. Eddig sokáig halk maradhatott.
- **Szünetes párbeszéd:** a beszéd rövid szünetei már nem adódnak össze, így a hang nem ingadozik miattuk.

**Fényjáték**
- **Jóval kisebb terhelés, ugyanaz a kép:** egy beépített videókártyán, teljes képernyőn mérve az Időcső, a Gyöngyök és a Gyöngycső egy képkocka megrajzolása kevesebb mint fele annyi időt vett igénybe, mint eddig. Más gépen a nyereség eltérhet.
- **Minőségi fokozat:** a Fényjáték beállításai között is választható. Ha a rajz tartósan sok a gépnek, a program magától takarékosabbra vált.

**Feliratok és súgó**
- Az előcsengésről és a mélyvágás és a mono-keverés FIR módjáról szóló szöveg pontosabban mondja, hogy ezek a lineáris fázisból következnek. A görög, finn, portugál, román és török felületen az előcsengés magyarázata most már teljes.

**Telefonos app: Aqulify Remote 2.0.1**
- **Nem kell újra párosítani:** a telefon akkor is megtalálja a már párosított gépet, ha a router új címet ad neki. Egyszer megkérdezi, csatlakozzon-e magától az app megnyitásakor; később a Beállításokban átállítható.
- **Stabilabb kapcsolat:** rövid Wi-Fi-kiesés után magától visszatér.
- **Album és mappa lejátszási listához:** egy lépésben hozzáadható, a visszajelzés pedig akkor jelenik meg, amikor a gép végrehajtotta.
- [Aqulify-Remote-2.0.1.apk](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.8.1/Aqulify-Remote-2.0.1.apk) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.8.1/Aqulify-Remote-2.0.1.apk.sha256)), Android 8 vagy újabb

**Jó tudni**
- **Windowson frissítés után indítsd újra a gépet.**

### Újdonságok (5.8.0)

**Letöltés (5.8.0):**
- Windows 10 és 11 (64 bit): [Aqulify-Setup-5.8.0.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.8.0/Aqulify-Setup-5.8.0.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.8.0/Aqulify-Setup-5.8.0.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-5.8.0-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.8.0/Aqulify-5.8.0-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.8.0/Aqulify-5.8.0-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-5.8.0.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.8.0/Aqulify-Linux-5.8.0.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.8.0/Aqulify-Linux-5.8.0.tar.gz.sha256))
- Fedora: [aqulify-5.8.0-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.8.0/aqulify-5.8.0-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_5.8.0-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.8.0/aqulify_5.8.0-1_amd64.deb) · Arch: [aqulify-5.8.0-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.8.0/aqulify-5.8.0-1-x86_64.pkg.tar.zst)
- Raspberry Pi 4 / 5 (Raspberry Pi OS, 64 bit): [aqulify_5.8.0-1.pi1_arm64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.8.0/aqulify_5.8.0-1.pi1_arm64.deb) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.8.0/aqulify_5.8.0-1.pi1_arm64.deb.sha256)) · útmutató: `docs/pi.md`
- Android-alkalmazás 2.0.0 (változatlan, az 5.7.0-s kiadásban): [Aqulify-Remote-2.0.0.apk](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.7.0/Aqulify-Remote-2.0.0.apk) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.7.0/Aqulify-Remote-2.0.0.apk.sha256))
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

Filmek és sorozatok egy helyen, kényelmesebb listák és megbízhatóbb hangerő. Köszönjük az észrevételeket!

**Filmek és sorozatok (Windows és Linux; macOS-en kísérleti)**
- **Filmek fül a Zenetárban:** egy helyen látod a megadott mappáid filmjeit és sorozatait. Háromféle elrendezésből választhatsz: Polcok, Lista vagy Mappák szerint. Keresni is tudsz köztük, a félbehagyott filmek pedig a Polcok és a Lista nézetben elöl állnak.
- **Sorozatok:** a program a fájlnevekből ismeri fel őket (például S01E02, 1x02 vagy „2. rész”), és évadonként mutatja a részeket. Látod, mi következik, és onnan folytathatod, ahol tartasz.
- **Magától indul a következő rész,** ha a fájlnevekből látszik a sorrend. A teljes képernyő megmarad, és a választott hang- és feliratnyelv is, ha a következő részben van ilyen. Ha egy külön filmet indítasz el, utána a mappa másik filmje nem indul el magától.
- **„Következő rész” kártya:** az utolsó tíz másodpercben a kép sarkában látod, mi jön. A „Lejátszás most” azonnal elindítja; a „Mégse” után a lejátszás ennek a résznek a végén megáll.
- **Megnézettnek jelölés:** a végignézett filmet a program magától megjelöli. A menüből te is megjelölhetsz egy filmet, egy részt vagy egy egész sorozatot, és a jelölést le is veheted.
- **Léptetés billentyűről:** Shift+N a következő, Shift+P az előző elem a sorban. A billentyűzet lejátszás, előző és következő gombja is működik, amíg az Aqulify ablaka aktív.

**Zenetár és listák**
- **Listaszerkesztő:** a saját listáidat húzással vagy az Alt + nyíl billentyűkkel rendezheted, és a mappáidból közvetlenül is bővítheted. A törlést és a többi módosítást a program újraindításáig visszavonhatod (Ctrl+Z). Film is kerülhet a listába, a nem található fájlt pedig a lista jelzi.
- **Több elem egyszerre:** Ctrl vagy Shift + kattintással több albumot, mappát, számot vagy filmet is kijelölhetsz, és együtt elindíthatod, a sor végére teheted vagy listához adhatod őket.
- **Jobb gombos menü:** a mappák, az albumok, a számok, a filmek és a listák elemeinek műveletei jobb gombbal is elérhetők.
- **Zene- és filmmappák:** ez a mappaablak új neve. A „Hálózati mappa…” gomb a rendszeredhez illő példával segít megadni egy hálózati tároló mappáját; a tárolót előbb a rendszerben kell elérhetővé tenni. Ha el nem mentett változással zárnád be az ablakot, a program rákérdez.

**Több fájlformátum, pontosabb hang**
- **Monkey's Audio (.ape):** ezeket a fájlokat is lejátssza a program, a címkékkel, a borítóval és a beágyazott CUE-listával együtt.
- **32 bites egész és 64 bites lebegőpontos felvételek:** a minták kerekítés nélkül jutnak a 32 bites egészt fogadó hangkártyáig, ha közvetlen ALSA-kimeneten, Windowson kizárólagos módban vagy ASIO-n hallgatod őket, és semmi (hangerő, EQ, ReplayGain) nem változtat a jelen. A 64 bites lebegőpontos mintát az ilyen kártya a legközelebbi 32 bites értéken kapja meg.
- **DSD-módú WavPack (.wv):** ugyanúgy szól, mint a többi DSD-fájl, ahol a rendszer engedi, natívan (DoP) is.
- **AAC-ELD és xHE-AAC:** az ilyen hangot tartalmazó, egy- és kétcsatornás M4A-fájlok is megszólalnak.
- **Sérült és összefűzött fájlok:** a hibás rész helyén rövid csend van, a szám többi része a helyén marad. Az összefűzött MP3 végig szól.
- **Tekerés:** MP3-ban pontosan oda ugrik, ahová kéred, és összefűzött FLAC-ban is a jó helyre tér vissza.

**Hangerő-védelem és bitpontosság**
- **Hangerő 384 kHz fölött:** a program hangereje és a némítás a 705,6 és a 768 kHz-es zenére is hat kizárólagos módban, ASIO-n és közvetlen ALSA-kimeneten. Eddig az ilyen zene itt teljes hangerőn szólt. 100%-on a jel továbbra is érintetlenül megy át.
- **Szigorúbb „Bitpontos” felirat:** csak akkor jelenik meg, ha a lejátszó sem változtat a mintákon. Nem látszik ReplayGain mellett, kettőnél több csatorna lekeverésekor, és kizárólagos kimeneten akkor sem, ha a hangkártya kevesebb bitet fogad, mint amennyi a fájlban van. 32 bites egész és 64 bites lebegőpontos fájlnál csak akkor láthatod, ha a kimenet a mintákat kerekítés nélkül viszi. A hang nem változott, csak a felirat lett pontosabb.
- **Sérült hangminta:** kizárólagos módban, ASIO-n és közvetlen ALSA-kimeneten a hibás minta helyén csend van; eddig hangos kattanás lehetett.

**Javítások**
- **Ablak bezárása:** a bezáró gomb akkor is működik, ha a kérdését korábban elvetetted. Ha a motor már nem fut, az ablak kérdés nélkül bezár.
- **Kilépés a tálcáról (Windows és Linux):** a nyitott ablak is bezárul, és előtte elmenti az utolsó állításaidat.
- **Album hozzáadása listához:** eddig hibaüzenetet adott, most az album számai bekerülnek a listába.
- **Telefon rendszergazdai jog nélkül:** a filmek címét nem kapja meg; a sorban, a listákban és a most szóló filmnél a cím helyén „Film” áll.

**Jó tudni**
- **Windowson frissítés után indítsd újra a gépet.**

### Újdonságok (5.7.1)

**Letöltés (5.7.1):**
- Windows 10 és 11 (64 bit): [Aqulify-Setup-5.7.1.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.7.1/Aqulify-Setup-5.7.1.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.7.1/Aqulify-Setup-5.7.1.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-5.7.1-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.7.1/Aqulify-5.7.1-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.7.1/Aqulify-5.7.1-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-5.7.1.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.7.1/Aqulify-Linux-5.7.1.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.7.1/Aqulify-Linux-5.7.1.tar.gz.sha256))
- Fedora: [aqulify-5.7.1-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.7.1/aqulify-5.7.1-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_5.7.1-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.7.1/aqulify_5.7.1-1_amd64.deb) · Arch: [aqulify-5.7.1-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.7.1/aqulify-5.7.1-1-x86_64.pkg.tar.zst)
- Raspberry Pi 4 / 5 (Raspberry Pi OS, 64 bit): [aqulify_5.7.1-1.pi1_arm64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.7.1/aqulify_5.7.1-1.pi1_arm64.deb) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.7.1/aqulify_5.7.1-1.pi1_arm64.deb.sha256)) · útmutató: `docs/pi.md`
- Android-alkalmazás 2.0.0 (változatlan, az 5.7.0-s kiadásban): [Aqulify-Remote-2.0.0.apk](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.7.0/Aqulify-Remote-2.0.0.apk) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.7.0/Aqulify-Remote-2.0.0.apk.sha256))
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

Javító kiadás: a legfontosabb egy összeomlás javítása felmintavételezésnél. Köszönjük a hibajelentéseket!

**Javítások**
- **Összeomlás felmintavételezésnél:** ha a felmintavételezés be volt kapcsolva a libsoxr motorral, és egy szám vége után újat indítottál, a program ASIO-n vagy kizárólagos módban leállhatott. Ritkábban a sor szerkesztése vagy az ismétlés bekapcsolása is kiválthatta a szám végén, bármelyik kimeneten.
- **ALAC-fájlok:** egyes szabályos, a szokásosnál rövidebb csomagokból álló ALAC-fájloktól a program összeomolhatott, a hosszabbaknál torz volt a hang.
- **Többcsatornás fájlok:** az Opus-, az Ogg Vorbis- és az ALAC-fájlok csatornái a helyükre kerülnek (eddig például a középső és a jobb oldali felcserélődhetett), és az 5.1-es Ogg Vorbis nem szól torzan, túl hangosan.
- **WavPack:** ha a zene mellett ott a `.wvc` javítófájl, a program azt is használja, így a hibrid WavPack is veszteségmentesen szól.
- **FLAC ID3-címkével:** az ilyen fájlok is megnyílnak, a borítójukkal együtt.
- **Sérült ALAC-fájl:** a hibás rész helyén rövid csend van, és a zene folytatódik.
- **8 bites WAV és AIFF:** a csend pontosan csend, nincs apró eltolódás. A G.711-es AIFF-C fájlok polaritása is helyes.
- **Számváltás felmintavételezésnél:** a régi szám vége már nem szól át az új szám elejére.
- **Ismétlés:** a hibás hosszúságú fájlok (például egyes MP3-ak) ismétlése nem szakad meg, és a második körtől nincs kattanás.
- **Film vége:** a film utolsó pillanatában megnyomott szünet nem lépteti tovább a sort.
- **Jelölések:** a módosítás a párosított telefonokon is azonnal megjelenik.
- **Kisablak Linuxon:** a kattintásra és a billentyűkre nem vár a következő eseményig.
- **Profil betöltése:** ha egy szükséges fájl hiányzik, a gomb megmondja az okát.

**Hangerő-védelem (Windows)**
- **Kiesett ASIO vagy kizárólagos mód:** eddig a zene a Windows szokásos kimenetén szólt tovább, ahol az Aqulifyban beállított halkítás nem hat, így váratlanul hangosabb lehetett. ASIO-nál mostantól a helyén szünetel; kizárólagos módnál csak akkor szól tovább, ha ott biztosan nem hangosabb. A program kiírja az okot, a Lejátszás gomb újrapróbálja.
- **Kikapcsolás zene közben:** ha te kapcsolod ki az ASIO-t vagy a kizárólagos módot, és a zene hangosabb lehetne, a szám szünetel. A Lejátszás gombbal indul tovább.
- **A hangerő megmarad:** ASIO-n és kizárólagos módban a program újraindítás után is a beállított hangerőn indul. Eddig teljes hangerőn kezdett.
- **Natív DSD:** ha a program hangereje le van halkítva vagy némítva van, a DSD-szám PCM-re alakítva indul, így a beállított hangerőn szól. Eddig ilyenkor teljes hangerőn szólhatott. Natív DSD-hez a program hangereje legyen 100%. A már szóló natív DSD-re a hangerő és a némítás csak a következő számtól hat; addig a DAC-on vagy az erősítőn halkíts.
- **Halk kezdés:** új lejátszásnál az első pár ezredmásodperc sem hangosabb a beállítottnál (Linuxon és macOS-en is).

**Apró újdonság**
- **Látod, mit hallasz:** ha az Equalizerben vagy a Convolverben „Eredeti” állásra váltasz, a görbe a 0 dB-es vonalra simul, „Feldolgozott” állásban visszatér. A beállításodat közben halvány, szaggatott vonal mutatja.

**Jó tudni**
- **Windowson frissítés után indítsd újra a gépet.**

### Újdonságok (5.7.0)

**Letöltés (5.7.0):**
- Windows 10 és 11 (64 bit): [Aqulify-Setup-5.7.0.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.7.0/Aqulify-Setup-5.7.0.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.7.0/Aqulify-Setup-5.7.0.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-5.7.0-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.7.0/Aqulify-5.7.0-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.7.0/Aqulify-5.7.0-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-5.7.0.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.7.0/Aqulify-Linux-5.7.0.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.7.0/Aqulify-Linux-5.7.0.tar.gz.sha256))
- Fedora: [aqulify-5.7.0-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.7.0/aqulify-5.7.0-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_5.7.0-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.7.0/aqulify_5.7.0-1_amd64.deb) · Arch: [aqulify-5.7.0-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.7.0/aqulify-5.7.0-1-x86_64.pkg.tar.zst)
- Raspberry Pi 4 / 5 (Raspberry Pi OS, 64 bit): [aqulify_5.7.0-1.pi1_arm64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.7.0/aqulify_5.7.0-1.pi1_arm64.deb) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.7.0/aqulify_5.7.0-1.pi1_arm64.deb.sha256)) · útmutató: `docs/pi.md`
- Android-alkalmazás 1.9.1 (változatlan, az 5.6.0-s kiadásban): [Aqulify-Remote-1.9.1.apk](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.6.0/Aqulify-Remote-1.9.1.apk) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.6.0/Aqulify-Remote-1.9.1.apk.sha256))
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

Az Aqulify mostantól videót is lejátszik: nézhetsz benne koncertfelvételt vagy filmet, a saját hangzásoddal. Ha a fejhallgatódhoz beállítást töltöttél be, az a koncert hangjára is hat, így a felvétel közelebb kerülhet ahhoz a hangzáshoz, amit zenehallgatáskor szeretsz. Emellett könnyebb megnyitni a fájlokat, és böngészős videónál kisebb lehet a késés. Köszönjük a visszajelzéseket!

**Videólejátszó (új; Windows és Linux, macOS-en kísérleti)**
- **Koncertfelvétel és film a te hangoddal:** a fejhallgatódhoz betöltött beállítás, az Equalizer és a többi hangmodul a koncert és a film hangjára is hat. Hogy mennyit változtat, az a felvételtől és a fejhallgatótól is függhet. A képet a program a hang késéséhez igazítja.
- **Videókártyával dolgozik, ha tudja.** Ha Windowson két kártya van a gépben, a program magától választja azt, amelyik a filmet jobban bírja. Ha a gép nem bírja a filmet, képkockákat hagy ki, hogy a hang folyamatos maradjon.
- **Felirat, hangsávok, fejezetek,** és onnan folytathatod, ahol abbahagytad.
- **Feliratok:** két nyelv egyszerre, három kész stílus és egy saját. A szöveges felirat kereshetően végigolvasható; egy sorra kattintva a film odaugrik.
- **Éjszakai mód:** a halk beszéd hangosabb, a robbanás halkabb. A saját kompresszorbeállításodat nem írja át.
- **Kép:** fényerő, kontraszt, telítettség és gamma, húzható Előtte / Utána vonallal, és a fekete csíkok levágása.
- **Kisablak (Windows és Linux):** a film egy kis, külön ablakban megy tovább, a többi program fölött. Néhány Linux-asztalon nem maradhat felül, ilyenkor a program ezt kiírja.
- **Részlet ismétlése, saját jelölések képpel, külön hangfájl a filmhez.** A helyi filmeknél a program megjegyzi, hol tartottál, és melyik hangot és feliratot választottad.
- **Egy külön videócsomag kell hozzá.** Windowson a telepítő vagy maga a program letölti, ha kéred. Linuxon a dekódereket a rendszer adja; ha egy formátumhoz hiányzik valami, a program jelzi.
- **macOS-en a videó még kísérleti.** Ha valami nem működik jól, írj nekünk.

**Zenehallgatáshoz**
- **Elalvásidőzítő** 15–90 percre, zenéhez, rádióhoz és filmhez. Egy perccel előtte szól, és egy gombbal kitolhatod. A szám vagy a film végén is megállíthatod a lejátszást.
- **Részlet ismétlése:** két húzható pont közt, a hang megszakítása nélkül.
- **Jelölések** a számok kedvenc pontjain. Csak a te gépeden maradnak.
- **Átírható billentyűk:** Beállítások › Billentyűk.

**Szobamérés**
- **Bal–jobb igazítás:** ha a mérés szerint az egyik hangfal később vagy halkabban szól, egy gombbal kiegyenlítheted. A mérés helyén ülve a középre kevert hangok, például az énekes, pontosabban középre kerülhetnek. Hogy mennyit hallasz belőle, az a szobától és az elhelyezéstől is függ.
- **Mérés egyszerű mikrofonnal:** ha a mikrofonodhoz nincs kalibrációs fájl, az új mérés a „Hangzást megőrző” céllal indul, mert ez egyszerű mikrofonnal is megbízhatóbb. Másikat bármikor választhatsz.

**Könnyebb megnyitás**
- **Megnyitás gomb minden lapon,** zenéhez, filmhez és mappához (Ctrl+O, macOS-en Cmd+O).
- **Filmek a Zenetár mappáiban:** kis képpel, hosszal és a hátralévő idővel.
- **„Megnyitás ezzel”** a fájlkezelőből, és zenét is ráhúzhatsz az ablakra (Windows és Linux). Az alapértelmezett lejátszódat nem írjuk át.

**Kisebb késés böngészős videónál**
- **Magától rövid útra vált,** amikor böngésző szól (Windows; macOS-en a 14.2-es rendszertől). „Minden hang” módban, néma linuxos próbán, hosszú szűrővel a teljes késés 905 ms-ról 133 ms-ra csökkent; a te gépeden ettől eltérhet. macOS-en a „Minden hang” mód nem vált rövidre.
- Ilyenkor egyszerűbb szűrő dolgozik. Ha a böngészőben zenét hallgatsz, a **„Zenét hallgatok benne”** gomb visszaadja a beállított szűrőt.
- **Egyetlen késésszám:** a kártyán a teljes ismert késés áll, a Részletekben részekre bontva.

**Nyugodtabb háttér**
- **A szám a memóriából szól:** ha befér, a végéig nem kell hozzá a lemezt vagy a NAS-t olvasni. A CUE-lemezeknél és az SACD ISO-nál ez nem működik.
- **Optimalizált háttérmunka:** amíg szól a zene, a zenetár magától induló átnézése és a frissítés keresése vár, legfeljebb 2 órát.
- **Audiofil úri huncutság (kapcsoló, alapból ki):** zene közben a grafikonok is megállnak, és a program kéri a rendszertől, hogy a zenét ne tegye ki a memóriából. A hangmintákhoz nem nyúl, és nem állítjuk, hogy jobban szól tőle.
- **Tétlenül kevesebbet dolgozik a gép:** a motor kb. tizedannyiszor ébreszti a processzort (Linuxon mérve).

**Javítások**
- Ha zene közben szűrőt váltasz a „Minden hang” módban, a kiírt késés gyorsabban beáll; Linuxon a videólejátszók is a helyes számot kapják.
- A lejátszási listákban a telefonon lévő számok újra elérhetőnek látszanak, amíg a telefon csatlakozik.
- Több szöveg jelenik meg a saját nyelveden, és a szürke gombok megmondják, miért nem használhatók.
- Apple Silicon Macen az Aqulify mostantól mindig natívan indul, Rosetta nélkül.

**Jó tudni**
- **Windowson frissítés után indítsd újra a gépet.**
- Régebbi, X11-es Linux-munkamenetben egy 60 képes filmnél néhány képkocka kimaradhat; a hang közben szinkronban marad.
- Raspberry Pi-n a film kísérleti, és asztali felület kell hozzá.
- Hálózati címről nyitott filmnél a teljes felirat nem olvasható végig, és a jelölések csak a program bezárásáig élnek.

Ha kipróbálod, örülünk a visszajelzésnek.

### Újdonságok (5.6.0)

**Letöltés (5.6.0):**
- Windows 10 és 11 (64 bit): [Aqulify-Setup-5.6.0.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.6.0/Aqulify-Setup-5.6.0.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.6.0/Aqulify-Setup-5.6.0.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-5.6.0-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.6.0/Aqulify-5.6.0-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.6.0/Aqulify-5.6.0-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-5.6.0.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.6.0/Aqulify-Linux-5.6.0.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.6.0/Aqulify-Linux-5.6.0.tar.gz.sha256))
- Fedora: [aqulify-5.6.0-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.6.0/aqulify-5.6.0-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_5.6.0-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.6.0/aqulify_5.6.0-1_amd64.deb) · Arch: [aqulify-5.6.0-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.6.0/aqulify-5.6.0-1-x86_64.pkg.tar.zst)
- Raspberry Pi 4 / 5 (Raspberry Pi OS, 64 bit): [aqulify_5.6.0-1.pi1_arm64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.6.0/aqulify_5.6.0-1.pi1_arm64.deb) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.6.0/aqulify_5.6.0-1.pi1_arm64.deb.sha256)) · útmutató: `docs/pi.md`
- Android-alkalmazás 1.8.0 (változatlan, az 5.1.0-s kiadásban): [Aqulify-Remote-1.8.0.apk](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.1.0/Aqulify-Remote-1.8.0.apk) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.1.0/Aqulify-Remote-1.8.0.apk.sha256))
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

Ez a kiadás a hang alakításáról szól: két új hangmodul, simább csúszkák, és több segítség ahhoz, hogy lásd is, mit állítasz. Sok apró javítás is bekerült, köztük olyan, amelyet ti jeleztetek. Köszönjük!

**Felharmonikusok (új hangmodul)**
- **Hét kész hangulat:** Finom melegség, Meleg középhang, Fényes magas, Telt mélyek, Élénk jelenlét, Sűrű mélyközép és Szalagos telítés. Egy csúszkával adod meg, mennyi legyen belőle.
- **Sávonként is állítható,** és a képen látod, mit tesz hozzá a zenéhez.
- **Csöves modell:** két csöves felépítés számított modellje, nem egy konkrét erősítő hangja. Valósághű beállításnál a hatása finom, sokszor alig hallható.
- **Könnyű összevetni:** az Eredeti és a Feldolgozott azonos hangerőn is váltható.
- Ez ízlés kérdése, ezért alapból ki van kapcsolva.

**Kompresszor (új hangmodul)**
- **Kisebb különbség a halk és a hangos részek között.** Három kész mód: Esti film, Háttérzene és Zajos hely.
- **A felvétel saját átlagához igazodik,** és a képen az utolsó 20 másodpercben követheted, mikor emel és mikor vesz vissza.
- Figyelmes zenehallgatáshoz érdemes kikapcsolni, mert a dinamika is a zene része.

**Simább állítás**
- **Kattogás nélkül:** az Equalizer, a Limiter, a Bass Enhancer, a Stereo Tools, a Loudness, a Crossfeed, a Magic Touch, a Mono, a Mélyvágás és a Csatornák csúszkái húzás közben átúsztatva veszik át az új értéket. Méréseink szerint így nem kattannak, és nem hagynak ki.
- **Húzás közben is hallod** az Equalizer változását, nem csak elengedés után.
- **Dupla kattintás a csúszkán:** visszaáll az alapérték. A Felharmonikusok és a Kompresszor csúszkái mellé számot is beírhatsz.
- **Mélyvágás külön sorban,** saját kapcsolóval. Eddig a Mono modulban volt, és könnyű volt nem észrevenni, hogy működik.

**Fejhallgató és profilok**
- **Mért görbe és célgörbe egyből:** ha az AutoEq listájából töltesz be beállítást, a grafikon a mérést, a célt és a várható eredményt is mutatja, ha az adatok elérhetők. A várható eredmény számított, a te fejhallgatód eltérhet a mért példánytól.
- **Áttekinthetőbb profillista:** ABC-sorrendben, betűfejlécekkel. Minden sor elején látszik, hogy a profil EQ, Convolver vagy mindkettő, és erre szűrni is lehet.
- **Profilváltás után mindig az új profilt hallod,** akkor is, ha előtte „Eredeti” állásban hallgattál.

**Spektrogram (új nézet)**
- **Az utolsó 15 másodperc zenéje felülnézetből:** balról jobbra az idő, lentről fölfelé a hangmagasság, a szín pedig a hangerő. Megállítható és teljes képernyőre is nagyítható.
- Alapból rejtett: a Hangzás lapon, a profilválasztó melletti „…” menüben kapcsolod be.

**Internetrádió**
- **Veszteségmentes kategória:** a FLAC formátumban sugárzó ajánlott adók egy helyen, hat új adóval.

**Linux és Raspberry Pi**
- **Pontosabb kép és hang videónézéskor:** a program jelzi a rendszernek, mennyit késik nála a hang, így a videólejátszó ehhez igazíthatja a képet. Két böngészővel, virtuális kimeneten mérve az eltérés 100 ms fölöttiről 20 ms alá csökkent.
- **Képernyő nélküli gépen** (például Raspberry Pi-n) a mentett hangbeállítás újraindítás után magától visszaáll.

**Kényelem**
- **A szürke gombok megmondják, mi hiányzik** a használatukhoz, ha föléjük viszed az egeret.
- Az üres sávtáblázat összecsukva vár, az első sávnál magától kinyílik. A törlés gombjai távolabb kerültek a többitől.
- A szobamérés eredményénél a program szól, ha túl nagy volt a zaj, vagy ha simítással könnyebben olvasható a görbe.
- A „Fotó – élő” lemezjátszó tányérjának peremén újra mozognak a pöttyök.
- A telepítő, a parancssor, a Windows-tálca, a Linux-fájltallózó és a rendszerüzenetek eddig magyarul vagy angolul maradt szövegei is a te nyelveden jelennek meg.

**Javítások**
- A „Bitpontos” jelzés szigorúbb lett: nem jelenik meg, ha a program nem lehet biztos benne, például mert a kimenet hangereje nem 100%.
- A kapcsolók gyors ki-be kattintásnál sem ugranak vissza.
- Egy profillal érkezett csatornakésleltetés nem marad bent a következő profilnál.
- A szóköz a Hangzás nézetben kijelölt Equalizernél is indítja és megállítja a zenét.
- A dalszöveg hosszú Convolver-szűrőnél sem szalad előre a hanghoz képest (megosztott módban).
- A lánc kijelzett késése magától frissül, ha változtatsz a beállításokon.
- Az egérgörgő nem írja át véletlenül a kijelölt számmezőt.
- A Mélyvágás be- és kikapcsolása és módváltása, a csatornák késleltetésének állítása és a Limiter bekapcsolása nem jár csenddel vagy kattanással.
- Lineáris fázisú (FIR) módban az Equalizer húzása nem torlaszolja el a felületet és a többi csatlakozott eszközt.
- Az „Eredeti” állás az Equalizer és a Convolver közti váltáskor és újraindítás után sem marad bent.
- A hangutankénti EQ görbéje már az ablak megnyitásakor megjelenik.

**Jó tudni**
- A két új modul bekapcsolva szándékosan módosítja a hangot, ezért ilyenkor a lejátszás nem bitpontos. Kikapcsolva a jelet változatlanul engedik át.
- 384 kHz fölött a hangmodulok nem futnak, a jel érintetlenül megy tovább.
- A Limiter „Full” fokozatai a küszöböt legfeljebb kb. 2 dB-lel túlléphetik, ezt mostantól a program is kiírja. A „Half” és a „True Peak” pontosan tartja.
- Az összes külső összetevő licencszövegét egy fájlban, a telepített programmal együtt is megtalálod.
- Az Android-alkalmazás nem változott (1.8.0).

Ha kipróbálod, örülünk a visszajelzésnek.

### Újdonságok (5.5.1)

**Letöltés (5.5.1):**
- Windows 10 és 11 (64 bit): [Aqulify-Setup-5.5.1.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.5.1/Aqulify-Setup-5.5.1.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.5.1/Aqulify-Setup-5.5.1.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-5.5.1-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.5.1/Aqulify-5.5.1-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.5.1/Aqulify-5.5.1-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-5.5.1.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.5.1/Aqulify-Linux-5.5.1.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.5.1/Aqulify-Linux-5.5.1.tar.gz.sha256))
- Fedora: [aqulify-5.5.1-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.5.1/aqulify-5.5.1-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_5.5.1-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.5.1/aqulify_5.5.1-1_amd64.deb) · Arch: [aqulify-5.5.1-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.5.1/aqulify-5.5.1-1-x86_64.pkg.tar.zst)
- Raspberry Pi 4 / 5 (Raspberry Pi OS, 64 bit): [aqulify_5.5.1-1.pi1_arm64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.5.1/aqulify_5.5.1-1.pi1_arm64.deb) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.5.1/aqulify_5.5.1-1.pi1_arm64.deb.sha256)) · útmutató: `docs/pi.md`
- Android-alkalmazás 1.8.0 (változatlan, az 5.1.0-s kiadásban): [Aqulify-Remote-1.8.0.apk](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.1.0/Aqulify-Remote-1.8.0.apk) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.1.0/Aqulify-Remote-1.8.0.apk.sha256))
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

Ez a kiadás a mindennapi zenehallgatást teszi kényelmesebbé: könnyebben találsz rádiót, olvashatod a dalszöveget, és számonként látod az egy fájlba mentett lemezeidet. Több újdonság a ti kéréseitekből született, köszönjük!

**Internetrádió**
- **Felfedezés (új):** ajánlott adók műfajok szerint, elöl a saját országod rádióival. Az ország külön is megadható.
- **A kereső újra megtalálja az állomásokat.** Az 5.5.0-ban sajnos nem hozott találatot; ezt kijavítottuk.
- **Több adó szól:** a szegmentált (HLS, .m3u8) élő adások is, AAC és MP3 hanggal. Ezek lassabban indulnak, és kb. fél perccel az élő mögött járhatnak. A titkosított adás nem játszható le, ezt a program kiírja.
- Néhány AAC-adó (HE-AACv2) elindulás után leállt; ezt is kijavítottuk.

**Dalszöveg (új)**
- **A zenével együtt halad** a Most szól nézetben és teljes képernyőn. Egy sorra kattintva odateker a szám.
- A szöveget a zenefájl melletti .lrc vagy .txt fájlból, illetve a fájl címkéjéből olvassa. Az internetről nem tölt le semmit.
- Időzítés nélküli szöveg is megjelenik, ilyenkor kézzel görgethető.

**Egy fájlba mentett lemezek (CUE, új)**
- **A lemez számonként látszik** a Zenetárban, és a számok szünet nélkül mennek át egymásba. FLAC-, WavPack-, WAV- és más fájlokkal is működik, külön .cue fájllal vagy beágyazott listával.
- Ha a CUE hibás, a lemez egyben marad, ahogy eddig.

**Szobarajz**
- **Pontos távolságok a „Bármilyen alak · 3D” módban:** beírhatod, milyen messze van a hangfal és a hallgató a két legközelebbi faltól és a padlótól. A falak sorszáma a felülnézeten látszik.

**Profilok**
- **Nem vész el a nem mentett hangzás:** ha a program kimenetváltáskor magától profilt vált, az addigi beállításod megmarad, és visszaválthatsz rá.
- A telefonról mentett szűrő újraindítás után is a profilé marad, nem készül belőle másodpéldány.

**Javítások**
- ReplayGain „szám” módban a csak albumértékkel címkézett számoknál is működik a túlvezérlés elleni védelem.

**Jó tudni**
- Nagyon hosszú, egyben mentett MP3-lemez közepéről indítva pár másodperc is eltelhet, mire megszólal.
- Hálózati lejátszóra (UPnP) a CUE-lemez számai nem küldhetők, ezt a program kiírja.
- Az Android-alkalmazás nem változott (1.8.0).

Ha kipróbálod, örülünk a visszajelzésnek.

### Újdonságok (5.5.0)

**Letöltés (5.5.0):**
- Windows 10 és 11 (64 bit): [Aqulify-Setup-5.5.0.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.5.0/Aqulify-Setup-5.5.0.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.5.0/Aqulify-Setup-5.5.0.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-5.5.0-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.5.0/Aqulify-5.5.0-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.5.0/Aqulify-5.5.0-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-5.5.0.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.5.0/Aqulify-Linux-5.5.0.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.5.0/Aqulify-Linux-5.5.0.tar.gz.sha256))
- Fedora: [aqulify-5.5.0-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.5.0/aqulify-5.5.0-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_5.5.0-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.5.0/aqulify_5.5.0-1_amd64.deb) · Arch: [aqulify-5.5.0-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.5.0/aqulify-5.5.0-1-x86_64.pkg.tar.zst)
- Raspberry Pi 4 / 5 (Raspberry Pi OS, 64 bit): [aqulify_5.5.0-1.pi1_arm64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.5.0/aqulify_5.5.0-1.pi1_arm64.deb) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.5.0/aqulify_5.5.0-1.pi1_arm64.deb.sha256)) · útmutató: `docs/pi.md`
- Android-alkalmazás 1.8.0 (változatlan, az 5.1.0-s kiadásban): [Aqulify-Remote-1.8.0.apk](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.1.0/Aqulify-Remote-1.8.0.apk) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.1.0/Aqulify-Remote-1.8.0.apk.sha256))
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

Ez a kiadás a zenehallgatást teszi látványosabbá és kényelmesebbé: új látványok, a teljes hangláncot megjegyző profilok, térben megrajzolható szoba, megmaradó mérések, és minden felirat a saját nyelveden. Köszönjük a visszajelzéseket, több újdonság is ezekből született. Az Android-alkalmazás nem változott (1.8.0).

**Fényjáték (új)**
- **Öt térbeli kép a zenédből:** Időcső, Alagút, Tölcsér, Gyöngyök és Gyöngycső. A Hangzás lapon, a 3D vízesés és az Analóg mellett találod.
- **Tényleg a zenét mutatja:** a mély hang az egyik, a magas a másik végén van, a domb magassága a hangerő. A csöveknél és a Gyöngyöknél felirat jelzi a hangmagasságot.
- **Te állítod be:** hét színskála, állítható átmérő, sebesség és irány. A csövek a zene ütemére is foroghatnak.
- **Forgatható és nagyítható** egérrel vagy billentyűzettel. Magától a nézet nem billeg.
- **Kíméletes:** a „Csökkentett mozgás” rendszerbeállítást követi.

**Teljes képernyő**
- **Az Analóg nézet, az élő 3D vízesés és a Fényjáték** is kitöltheti a képernyőt, csak a lejátszás vezérlőivel. Gomb, F11 vagy dupla kattintás nyitja, Esc zárja.
- **Nagyobb Analóg gépek,** pontosabb tekercsekkel és mutatókkal, videokártyás gyorsítás nélkül is.

**Profilok**
- **A teljes hanglánc is velük megy:** mentéskor választhatsz, hogy a profil csak a hangszínt jegyezze meg, vagy az összes modult is, például az Autogaint, a Limitert és a Crossfeedet. A régi profiljaid ugyanúgy működnek, mint eddig.
- **Lágy átmenet:** láncos profil betöltése után a hang fokozatosan fut fel.
- **Új profillista:** keresővel, csoportokkal és minden profil mellett egy kis görbével, amely a saját EQ-sávjait mutatja. A profilokat helyben átnevezheted.
- **Váltás parancsikonról:** Windowson `Aqulify.exe --profile "Film"`, Linuxon `aqulify-engine --profile "Film"`. A lépéseket a súgó leírja.

**Szobarajz 3D-ben (kísérleti)**
- **Bármilyen alakú szoba:** L alak, beugró, tetszőleges szög, íves fal megadott rádiusszal, és ferde mennyezet bármelyik fal fölött. A téglalap szoba rajza megmaradt.
- **Látod is:** a szobát térben forgathatod, a hangfalakat, a hallgatót és a bútorokat egérrel arrébb teheted.
- **Számol is:** megmutatja, hogyan szólhat a mély hang 20 és 300 Hz között ott, ahol ülsz. Ha a videokártyád alkalmas rá, az végzi a számítást.
- **Bútorok, ablakok, átjárók és anyagok:** a program megbecsüli, mennyi ideig cseng a szoba üresen és bútorozva. A szobát fájlba mentheted.
- **Elnyelés nézet:** látod, ahogy a hang végigmegy a szobán. A pirosan izzó foltok mutatják, honnan verődik vissza a legtöbb hang oda, ahol ülsz.
- **Panel próbára:** válassz anyagot, vagy állíts össze saját panelt vastagsággal, sűrűséggel és légréssel. A program felteszi a falra, újraszámol, és az „Előtte – utána” csúszkával összeveted a kettőt.
- Az anyagok adatai közölt táblázatokból vagy becslésből valók, a megvett panel ettől eltérhet. Kb. 250 Hz alatt a mérés a biztosabb.

**Mérések tára (új)**
- **A régi szobaméréseid megmaradnak,** a részletes felvétellel együtt. Névvel láthatod el őket, kereshetsz köztük, és bármelyiket újra megnyithatod.
- **Mit változtatott?** Két mérést egymásra rajzolva látod a különbséget: hol a legnagyobb a változás, közelebb került-e a görbe a célhoz, és rövidebb lett-e a lecsengés.
- **A program magától egyet sem töröl.** Legfeljebb 200 mérés vagy 1 GB fér el.

**Mélynyomó illesztése (kísérleti)**
- **Mérésből javasol:** a program a hangfalak és a mélynyomó mérése alapján javaslatot ad a mélynyomó szintjére, vágására, fázisára és késleltetésére.
- A Mérés nézet „Mélynyomó” fülén lépésről lépésre végigvezet. **Te állítod be** a mélynyomó saját gombjain, utána ellenőrző méréssel megnézheted az eredményt.
- A hangfalak ilyenkor továbbra is megkapják a mély hangokat, ezért ez a beállítás nem kíméli őket.

**Szoba és mérés**
- **Panelhelyek a Szobarajzon:** megmutatja, hol verődik vissza először a hang a hangfalaktól feléd, és mennyit nyelhet el ott egy panel. A panel vastagságát te adod meg.
- **Mélyvágás kérdése:** a szobamérés végén eldöntheted, kérsz-e mélyvágást. Előbb a grafikonon látod, a hang csak az alkalmazás után változik.
- **Convolver-görbe:** magától kitölti a helyet, nagyíthatod, és a határait be is írhatod.
- A Szobarajz számítása **tájékoztató,** nem helyettesíti a mérőmikrofonos mérést.

**Nyelvek**
- **Mind a 23 nyelv feliratai elkészültek.** Ha furcsa vagy pontatlan fordítást találsz, írd meg nekünk. A súgó cikkei magyarul és angolul olvashatók.

**Javítások**
- A hangkimenet beállításai gyors egymás utáni kattintásnál sem állnak vissza a régi értékre.
- Kilógó és átfedő feliratok igazítása, héberül helyes számirány.
- Az élő 3D vízesés elhagyáskor azonnal felszabadítja a videokártyát.
- A ♥ Támogatás gomb újra a felső sávban van.

**Jó tudni**
- **Mentsd a profiljaidat, mielőtt régebbi verzióra váltanál:** a teljes láncot tároló profilból a korábbi program csak a hangszínt tölti be.
- **macOS:** a parancsikonos profilváltás ott még nincs megvalósítva.

Ha kipróbálod, örülünk a visszajelzésnek.

### Újdonságok (5.4.0)

**Letöltés (5.4.0):**
- Windows 10 és 11 (64 bit): [Aqulify-Setup-5.4.0.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.4.0/Aqulify-Setup-5.4.0.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.4.0/Aqulify-Setup-5.4.0.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-5.4.0-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.4.0/Aqulify-5.4.0-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.4.0/Aqulify-5.4.0-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-5.4.0.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.4.0/Aqulify-Linux-5.4.0.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.4.0/Aqulify-Linux-5.4.0.tar.gz.sha256))
- Fedora: [aqulify-5.4.0-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.4.0/aqulify-5.4.0-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_5.4.0-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.4.0/aqulify_5.4.0-1_amd64.deb) · Arch: [aqulify-5.4.0-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.4.0/aqulify-5.4.0-1-x86_64.pkg.tar.zst)
- Raspberry Pi 4 / 5 (Raspberry Pi OS, 64 bit): [aqulify_5.4.0-1.pi1_arm64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.4.0/aqulify_5.4.0-1.pi1_arm64.deb) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.4.0/aqulify_5.4.0-1.pi1_arm64.deb.sha256)) · útmutató: `docs/pi.md`
- Android-alkalmazás 1.8.0 (változatlan, az 5.1.0-s kiadásban): [Aqulify-Remote-1.8.0.apk](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.1.0/Aqulify-Remote-1.8.0.apk) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.1.0/Aqulify-Remote-1.8.0.apk.sha256))
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

Ez a kiadás új kinézetet ad a programnak, és képeken is megmutatja, mi történik a hanggal a szobádban. Az 5.3.0 óta mintegy 65 változtatás került bele (az összefésüléseket, a teszteket és az újraépített fájlokat nem számolva). Köszönjük a visszajelzéseket, sokat segítettek. Az Android-alkalmazás nem változott (1.8.0).

**Új kinézet**
- **Egységes felület:** minden nézet kerek kártyákból áll, egyforma térközökkel. A felső sáv szöveges füleket kapott, a lejátszósáv pedig egy sorba rendeződött. A keskeny ablakhoz is igazodik.
- **Most szól:** a borító, a cím és az előadó került előtérbe. A borító színe finoman megjelenik a háttérben. A jelút és a hangfeldolgozás kapcsolói egy kinyitható sávban vannak, és itt is válthatsz a „Feldolgozott” és az „Eredeti” között.
- **Zenetár:** az albumok fala mellett rögtön látszik a megnyitott album. Kereshetsz a betöltött albumok között, és rács vagy lista nézetet választhatsz. A Mappák, a Listák, a Sor és a Rádió is ugyanezt a rendet követi.
- **Villámgyors hosszú listák:** egy 10 000 számos lejátszási sor megnyitása a saját mérésünkben az 5.3.0-ban több mint 3 másodpercig tartott, most kevesebb mint 0,1 másodpercig, vagyis nagyjából ötvenszer gyorsabb. A program csak a látható sorokat rajzolja ki. Más gépen más érték jöhet ki.
- **Eszközök:** elöl a szobamérés áll a legutóbbi mérés kis képével, mellette a mentett profiljaid listája keresővel.
- **Beállítások:** öt csoport, mindegyik alatt a mostani állapottal. A gyakori beállítások elöl vannak, a ritkábbak a „További beállítások” alatt nyílnak ki, és kereshetsz is köztük.

**Hangzás**
- **Sávtáblázat:** az EQ sávjait a grafikon alatt, soronként is szerkesztheted. A táblázat magassága húzással állítható.
- **Egysoros EQ-fejléc:** a legfontosabb kapcsolók egy sorban vannak, a ritkábbak két menüben: „További beállítások” és „Nézet”.
- **Csúszkák a kiválasztott sávhoz:** a frekvencia, az erősítés és a szélesség csúszkával is állítható.
- **Látszik, mi szól:** egy állapotsor kiírja, melyik modul és melyik profil működik. Az „Eredeti” és a „Feldolgozott” között egyetlen kapcsolóval válthatsz.
- **Gyorsváltó:** egy kattintással válthatsz a hangfalas és a fejhallgatós profilod között. Ha sok profilod van, keresni is tudsz köztük.
- **A célgörbe a profillal vált:** minden profil megjegyzi a saját célját.
- **A Convolver egy képen:** a betöltött szűrő görbéje mellett a cél-, a mért és a várható görbe is látszik. Az utóbbi kettőhöz szobamérés kell, a célt te választod. A várható görbe számítás, nem visszamérés.
- **Nem marad kétség, mi szól:** a profilválasztó kiírja, ha nem az aktív profil szól, és felajánlja a mentést.
- **Állandó skála a 3D vízesésen:** az élő vízesés mindig 0 Hz és 24 kHz között mutatja a zenét, bárhogyan állítod a görbe nézetét.
- **Egyenletesebb késleltetésgörbe:** a grafikonon a késleltetés vonala már nem lépcsős.

**Szobamérés (kísérleti)**
- **Négy oldal, egyértelmű feladattal:** Eredmény, Elemzés, Lecsengés és Szobarajz. Az Eredmény oldalon egymás mellett látszik az „Előtte” és az „Utána”, és hogy mennyivel lehet halkabb a zene a korrekció miatt. Az „Utána” számított görbe.
- **Részletes korrekció:** legalább három mérési pontból az Egyszerű mellett egy finomabb, szűrőfájlos változat is készülhet. A program kiírja, melyiket ajánlja és miért. Ha arrébb ülve a Részletes nem ad többet, az Egyszerűt javasolja.
- **Meghallgatás döntés előtt:** az Eredeti, az Egyszerű és a Részletes között közel azonos hangerőn válthatsz. Ha a próba egy el nem mentett szűrőt írna felül, a program előre szól, és mentést kínál.
- **Spektrogram:** egy képen látszik, melyik hang mikor és milyen erősen szól a mérésben.
- **Zaj vagy zengés:** a program külön listázza a szoba zengő hangjait és az állandó zajokat, például a hálózati brummot. Ha egy érték bizonytalan, ezt írja ki szám helyett.
- **Forgatható vízesés:** a hangok elhalkulását térben is megnézheted, három rajzmódban.
- **Ajánlott lecsengés:** a mért utózengést nyilvános ajánlásokkal vetheted össze. Ezek kiindulópontok, nem kötelező célok.
- **Állítható tartomány:** a mérési grafikonokon megadhatod a frekvencia, a szint és az idő határait.
- **Óvatosabb javaslat brumm mellett:** ha a brumm nem vonható ki a mérésből, a program azon a környéken nem tesz szűrőt.
- **Hasznosabb hibaüzenet:** túl zajos mérésnél, ha becsülhető, megmondja, mennyivel hangosabban érdemes mérni. Nagy bal–jobb különbségnél is szól.

**Szobarajz**
- **Mikrofon nélkül is kipróbálhatod:** add meg a szoba méreteit, húzd a helyükre a hangfalakat és a hallgatót, és a program kiszámolja a mély hangok görbéjét.
- **Nyílás a falon:** legfeljebb két átjárót vagy hiányzó falszakaszt is megadhatsz.
- **Hangerőtérkép és hullámmozgás:** kiválasztasz egy mély hangot, és a rajzon látod, hol lehet hangosabb vagy halkabb.
- **Számítás, nem mérés:** a görbe számított, a valódi szobádtól eltérhet. A program üres, téglalap alakú szobával számol, és nem ismeri a bútorokat vagy a hangfalad saját hangját. Ha már mértél, a mért görbét is mellé teszi.

**Súgó**
- **Segítség a programban:** 69 cikk magyarul és angolul, internet nélkül is. A kereső a hétköznapi megfogalmazást és az elírást is kezeli.
- **A cikkből a megfelelő helyre:** sok cikk tetején gomb visz a kapcsolódó nézethez.
- **Másolás az AI-mnak:** ha saját AI-asszisztenst használsz, a program összerakja neki a kérdésedet, a hozzá illő cikkeket és a program állapotának rövid összefoglalóját. Előbb megnézheted, és te illeszted be. Az Aqulify nem küldi el sehová.
- **Mérőmikrofon választása:** külön cikk segít, mire érdemes figyelni.

**Megbízhatóság**
- **Folyamatosabb Convolver:** megszűnt a rövid kihagyás, amely bizonyos hangkártya-beállításoknál fordulhatott elő.
- **Szelídebb szűrőváltás:** új szűrő betöltésekor a Convolver nem szól hangosabban, mint a váltás előtt vagy után. Ezt automatikus tesztekkel ellenőriztük.
- **Négycsatornás szűrők:** akkor is működnek, ha a fájl mintavételi frekvenciája eltér a kimenetétől. Eddig ilyenkor a szűrő kimaradt.
- **Élesebb borítók:** ha a borító javítása egyszer nem sikerül, a program újrapróbálja, így a kép nem marad homályos.
- **Windows:** a csendes frissítés után értesítést kapsz, ha a gépet újra kell indítani.
- **Biztonsági javítás a felület és a motor kapcsolatában.** Mindenkinek javasoljuk a frissítést.

**Jó tudni**
- **Pár gomb máshová került.** Ha valamit nem találsz, a „?” gomb nyitja a súgót. Az „Inspektor” új neve „Oldalsó panel”.
- **A célgörbéd:** a frissítés előtt beállított cél az akkor aktív profilodhoz kerül. A többi profilhoz külön választhatsz célt.
- **Részletes korrekció:** legalább három mérési pont kell hozzá, és a Convolvert használja. Telefonos mérésből nem készül.
- **Nyelvek:** az új feliratok és a súgó magyarul és angolul készültek el, a többi nyelven egyelőre angolul jelennek meg.
- **Telefonos alkalmazás:** az 1.8.0-s verziót használd. A 2026 novembere előtti, próbaidős alkalmazás az 5.4.0-hoz már nem csatlakozik.

Ha kipróbálod, örülünk a visszajelzésnek.

### Újdonságok (5.3.0)

**Letöltés (5.3.0):**
- Windows 10 és 11 (64 bit): [Aqulify-Setup-5.3.0.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.3.0/Aqulify-Setup-5.3.0.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.3.0/Aqulify-Setup-5.3.0.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-5.3.0-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.3.0/Aqulify-5.3.0-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.3.0/Aqulify-5.3.0-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-5.3.0.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.3.0/Aqulify-Linux-5.3.0.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.3.0/Aqulify-Linux-5.3.0.tar.gz.sha256))
- Fedora: [aqulify-5.3.0-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.3.0/aqulify-5.3.0-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_5.3.0-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.3.0/aqulify_5.3.0-1_amd64.deb) · Arch: [aqulify-5.3.0-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.3.0/aqulify-5.3.0-1-x86_64.pkg.tar.zst)
- Raspberry Pi 4 / 5 (Raspberry Pi OS, 64 bit): [aqulify_5.3.0-1.pi1_arm64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.3.0/aqulify_5.3.0-1.pi1_arm64.deb) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.3.0/aqulify_5.3.0-1.pi1_arm64.deb.sha256)) · útmutató: `docs/pi.md`
- Android-alkalmazás 1.8.0 (változatlan, az 5.1.0-s kiadásban): [Aqulify-Remote-1.8.0.apk](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.1.0/Aqulify-Remote-1.8.0.apk) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.1.0/Aqulify-Remote-1.8.0.apk.sha256))
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

Ez a kiadás a szobamérést és a hangszórók védelmét viszi előre, és sok apró javítást hoz a mindennapi zenehallgatáshoz. Köszönjük a visszajelzéseket: több változás ezekből született. Az Android-alkalmazás nem változott (1.8.0).

**Szobamérés (kísérleti)**
- **Megbízhatóbb mély basszus:** a mérés 50 Hz alatt pontosabb. Ismert, egyenletes jelúton mérve a legnagyobb eltérés 0,42 dB-ről 0,04 dB-re csökkent.
- **Látod, mit ért a korrekció:** alkalmazás után ellenőrző mérést indíthatsz, és a program ebből finomító szűrőket javasol. A javasolt szűrőket egyenként is ki- és bekapcsolhatod.
- **A hangfalad jellege megmaradhat:** a „Hangzást megőrző” cél csak a szoba hibáit javítja.
- **A mérésed nem vész el:** a program újraindítása után is folytathatod.
- **Tisztább mérés zúgó környezetben:** a program felismeri az állandó hálózati brummot (50 vagy 60 Hz), és kivonja a felvételből. Hosszabb mérőjelet is választhatsz.
- **Összehangolt basszus:** a Basszus-összhang a két hangfal mély hangjait együtt hangolja egy hallgatóhelyre, és előre megmutatja a várható eredményt.
- **Védettebb hangfalak:** a mélyvágás 10 és 60 Hz között 1 Hz-enként állítható, és mérés után a program javaslatot ad rá.
- **Megbízhatóbb mérés késleltetett kimeneteken:** a mérés a kimenet tényleges késéséhez igazodik, és hibát jelez, ha azt nem tudja meghatározni.
- **Pontosabb zajhatár és ellenőrző mérés:** az állandó brumm nem számít szobazajnak, és a részben elkészült ellenőrzés azonos helyeket hasonlít össze.
- **Két halk csippanás a mérésben:** a végigfutó hang előtt és után egy-egy halk csippanás szól. Ezekből a program észreveszi, ha a lejátszás megakadt, és kiegyenlíti a mikrofon és a hangkártya órájának kis eltérését. Egy mérés ezzel kb. 1 másodperccel hosszabb.
- **Érthetőbb teendők:** a program tanácsot ad a brumm forrásának megkereséséhez, és új mérési sorozat előtt kiírja, hány pont törlődik.

**Hangminőség és lejátszás**
- **Pontos mély sávok lineáris fázisnál is:** FIR és FFT módban választhatsz a „Pontos (javasolt)” és a „Végig lineáris” kezelés között. A görbe követi a választásodat.
- **Kevesebb várakozás a lemezre:** a sor következő számát a program előre a gépre másolja (400 MB-ig). Külső lemeznél és NAS-nál hasznos.
- **Lágyabb szünet:** szünetnél a hang elhalkul, folytatáskor felúszik.
- **Kisebb késés videónál:** ismert videólejátszóknál Linuxon a program rövidebb késésre vált. A böngészőben futó videót nem ismeri fel; ott kézzel választhatsz.
- **Megbízhatóbb hálózati lejátszó:** hiba után nem ragad „csatlakozás” állapotban, és megnevezi a kihagyott számot.
- **A szűrőfájl is a profilba kerül:** ha a Convolver szól, a „Mentés új profilként” a betöltött szűrőfájlt is elmenti.
- **Egy összeomlás megszűnt:** régebbi, AVX nélküli processzorokon a program leállhatott, ha az EQ belső túlmintavételezése (Decramp) háromszoros volt, és közben az EQ-n állítottál.

**Hangszóróvédelem (Linux és macOS)**
- **A magassugárzó védelme:** ha bekapcsolt aktív keresztváltónál eltűnik a fő hangkártya, minden kimenet elnémul, amíg az vissza nem jön.
- **Együtt futó kimenetek Linuxon:** a kimenetek a programon belül mintapontosan együtt futnak (virtuális kimeneteken mérve, 0 minta eltéréssel). A hangkártyák saját késése ettől még eltérhet.

**Windows**
- **Egyszerűbb út a rendszerhang felmintavételezéséhez:** a telepítő kérésre letölti a gyártótól és telepíti a VB-CABLE virtuális hangkábelt ([www.vb-cable.com](https://www.vb-cable.com)). VB-CABLE is a donationware, all participations are welcome.
- **Óvatosabb eltávolítás:** az eltávolító a telepítési mappában meghagyja azokat a fájlokat, amelyeket nem az Aqulify tett oda.
- **Biztonságosabb Equalizer APO-telepítés:** a telepítő ellenőrzi a letöltött fájlt, és a meglévő beállításfájl ékezetes betűi is megmaradnak.
- **Egyenletesebb Convolver:** a szűrőfájllal készült hangzás akkor sem akad meg, ha közben más programok terhelik a gépet.

**macOS**
- **Az EQ a beépített lejátszóra is hat,** megosztott módban is.
- **Nyugodtabb indulás:** a program csendben indítva sem jelez hibát, és a zene indulásakor magától dolgozni kezd.
- **Kevesebb engedélykérés:** a mikrofonengedélyt csak akkor kéri, amikor szükség van rá.

**Linux**
- **Két lefagyás megszűnt:** az egyik a lejátszási mód váltásakor, DSD-szám közben, a másik számváltáskor érkező hangbeállításnál fordulhatott elő.
- **Pontosabb visszaállítás:** a program újabb PipeWire-változaton is helyesen adja vissza a rendszer eredeti mintavételi beállítását.

**Felület**
- **Egy, egységes felület:** a korábbi, 4.x-es felület kikerült a programból. Ha azt használtad, a program egyszer szól, és a beállításaid megmaradnak.
- **Élethűbb Analóg nézet:** új, „Fotó – élő” stílus a VU-mérőhöz, az orsós magnóhoz és a lemezjátszóhoz.

**Amit érdemes tudni**
- **Mérj újra:** ha szobakorrekciót használsz, a frissítés után érdemes új mérést készíteni. Régi és új mérési pontokat ne keverj.
- **Telefonos mérőmikrofon – kísérleti, csak nézhető:** a felületen látható lehetőséghez olyan telefonos alkalmazás kell, amely még nem jelent meg; a mostani, 1.8.0-s ezt nem tudja. A telefonnal mért görbe tájékoztató, korrekció nem készül belőle. Korrekcióhoz a számítógéphez csatlakoztatott mérőmikrofonnal mérj.
- **Rövid megakadás a mérés közben:** a néhány ezredmásodperces megakadást a program nem tudja megkülönböztetni az óraeltéréstől, ezért arra nem jelez hibát.
- **Mélyvágás a telefonon:** az 1.8.0-s Android-alkalmazás csak a 10 és 35 Hz közötti, 5 Hz-es lépéseket ismeri. Ha a gépen más értéket állítasz be, a telefon „Ki” állást mutathat, miközben a mélyvágás működik. Ilyenkor a gépen állíts rajta.
- **Kissé halkabb lehet a korrekció:** ha a javaslat emelést is tartalmaz, az előerősítés kissé alacsonyabb lehet, hogy a hang ne torzítson. A hangerővel pótolhatod.
- **„Legjobb” helyett „Egyéni” látszhat:** a „Legjobb” és a „Kis gépigény” szint tartalma változott. A mentett beállításod magától nem módosul; az új változathoz válaszd ki újra a szintet.
- **Linux, bekapcsolt keresztváltó:** a teljes hang egy feldolgozási egységgel később szól, 48 kHz-en és 1024-es méretnél kb. 21 ms-mal. A lejátszó kizárólagos módja ilyenkor szünetel, és a rendszer hangerő-paneljén választott másik kártyára a hang nem vált át.
- **A keresztváltó nem helyettesíti a védőkondenzátort:** kilépéskor és kikapcsolt keresztváltónál teljes sávú hang juthat a magassugárzóra. macOS-en a beépített lejátszóra a keresztváltó nem hat, az teljes sávval szól.
- **Hangkábel Windowson:** a telepítés után újra kell indítani a gépet. ARM64-es gépen nem érhető el. Munkahelyi vagy intézményi használat előtt nézd meg a gyártó licencfeltételeit.
- **macOS, mikrofonengedély:** ha a beépített lejátszó megosztott módban szól, és közben mikrofonos eszköz lesz az alapértelmezett kimenet, a program megállhat, amíg a rendszer kérdésére nem válaszolsz.

**Nem ellenőrizve**

Automatikus tesztekkel és virtuális kimenetekkel ellenőriztük a kiadást. A szobamérést valódi eszközökkel Windowson, egy szobában próbáltuk ki, a számítógéphez csatlakoztatott mérőmikrofonnal és egy USB DAC-kal; a korrekció hatását ott visszamértük. Ezeket nem ellenőriztük teljes körűen:

- a szobamérés más szobában és más eszközökkel, valamint Linuxon, macOS-en és Raspberry Pi-n, a két csippanással együtt;
- a megakadt lejátszás jelzése valódi eszközön (ezt automatikus teszt ellenőrzi);
- valódi Mac: a hangszóróvédelem és a mikrofonengedély egy része;
- valódi Raspberry Pi, benne a kis kijelzős nézet;
- a valódi DAC-ok többsége, és az ASIO- vagy kizárólagos mód ezeken;
- aktív keresztváltó valódi hangkártyákon;
- valódi hálózati lejátszó és Bluetooth-eszköz;
- a hangkábel telepítése frissen telepített Windowson;
- a Basszus-összhang és a Közös fázis nézet valódi mérőmikrofonnal;
- a hibaüzenetek és a sérült fájlok teljes köre.

Ha valamelyiket kipróbálod, örülünk a visszajelzésnek.

### Újdonságok (5.2.3)

**Letöltés (5.2.3):**
- Windows 11: [Aqulify-Setup-5.2.3.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.2.3/Aqulify-Setup-5.2.3.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.2.3/Aqulify-Setup-5.2.3.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-5.2.3-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.2.3/Aqulify-5.2.3-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.2.3/Aqulify-5.2.3-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-5.2.3.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.2.3/Aqulify-Linux-5.2.3.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.2.3/Aqulify-Linux-5.2.3.tar.gz.sha256))
- Fedora: [aqulify-5.2.3-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.2.3/aqulify-5.2.3-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_5.2.3-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.2.3/aqulify_5.2.3-1_amd64.deb) · Arch: [aqulify-5.2.3-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.2.3/aqulify-5.2.3-1-x86_64.pkg.tar.zst)
- Raspberry Pi 4 / 5 (Raspberry Pi OS, 64 bit): [aqulify_5.2.3-1.pi1_arm64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.2.3/aqulify_5.2.3-1.pi1_arm64.deb) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.2.3/aqulify_5.2.3-1.pi1_arm64.deb.sha256)) · útmutató: `docs/pi.md`
- Android-alkalmazás 1.8.0 (változatlan, az 5.1.0-s kiadásban): [Aqulify-Remote-1.8.0.apk](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.1.0/Aqulify-Remote-1.8.0.apk) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.1.0/Aqulify-Remote-1.8.0.apk.sha256))
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

Ez a kiadás a szobamérést teszi megbízhatóbbá és kényelmesebbé. A lejátszás hangfeldolgozása nem változott, az Android-alkalmazás sem (1.8.0). Az 5.2.0 ismert korlátai továbbra is érvényesek (lásd az alábbi 5.2.0 fejezetet).

- **Mérés újraindítás után:** a program újraindítása után a mérési pontok elemzése nem ad többé „nem található” hibát.
- **Mikrofonhibák Windowson:** a hibaüzenet a valódi okot mondja (nem található, foglalt, nincs engedélyezve, nem indult el 10 s alatt), a motor naplója rögzíti az indítás lépéseit, hiba után a mikrofonlista frissül, és a „Lista frissítése” gombbal a visszadugott mikrofon is kiválasztható. Másik mikrofonra a program magától nem vált.
- **Bemelegítés a mérés elején:** minden mérés halk, 1,5 s-os zajjal és rövid csenddel indul, így a kimenet indulásakor hallható pattanás a kiértékelt szakaszon kívül esik. Egy mérés ezzel kb. 2,5 s-mal hosszabb.
- **Grafikonok:** a mérési grafikonok egérgörgővel nagyíthatók, a megjelenítés simítása választható (a mért adat nem változik), és a Táblázat nézet görgethető.

### Újdonságok (5.2.2)

**Letöltés (5.2.2):**
- Windows 11: [Aqulify-Setup-5.2.2.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.2.2/Aqulify-Setup-5.2.2.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.2.2/Aqulify-Setup-5.2.2.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-5.2.2-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.2.2/Aqulify-5.2.2-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.2.2/Aqulify-5.2.2-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-5.2.2.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.2.2/Aqulify-Linux-5.2.2.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.2.2/Aqulify-Linux-5.2.2.tar.gz.sha256))
- Fedora: [aqulify-5.2.2-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.2.2/aqulify-5.2.2-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_5.2.2-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.2.2/aqulify_5.2.2-1_amd64.deb) · Arch: [aqulify-5.2.2-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.2.2/aqulify-5.2.2-1-x86_64.pkg.tar.zst)
- Raspberry Pi 4 / 5 (Raspberry Pi OS, 64 bit): [aqulify_5.2.2-1.pi1_arm64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.2.2/aqulify_5.2.2-1.pi1_arm64.deb) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.2.2/aqulify_5.2.2-1.pi1_arm64.deb.sha256)) · útmutató: `docs/pi.md`
- Android-alkalmazás 1.8.0 (változatlan, az 5.1.0-s kiadásban): [Aqulify-Remote-1.8.0.apk](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.1.0/Aqulify-Remote-1.8.0.apk) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.1.0/Aqulify-Remote-1.8.0.apk.sha256))
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

Ez a kiadás az Analóg nézet rajzait újítja meg, és kényelmesebbé teszi a számmezők kitöltését. A hangfeldolgozás nem változott, az Android-alkalmazás sem (1.8.0). Az 5.2.0 ismert korlátai továbbra is érvényesek (lásd az alábbi 5.2.0 fejezetet).

- **Élethűbb Analóg nézet:** a VU-mérőpár, az orsós magnó és a lemezjátszó új, részletesebb rajzot kapott a Fém, a Fa és a Vonalas stílusban. A Fém világos témán titán, sötét témán grafit színű. A lemezjátszón a hosszú cím és előadó sem lóg ki a címkéről. A VU-mérő alapértelmezett „Tömör kártya” stílusa és a LED-sáv nem változott.
- **Kényelmesebb számbevitel** (egy felhasználói észrevétel alapján): az EQ-sávok (frekvencia, erősítés, Q, szélesség), a kimenetek (keresztváltó, erősítés, késleltetés) és a csúszkák melletti számmezők gépelés közben nem ugranak a tartomány szélére. A tartományon kívüli értéket piros keret jelzi, és a mező elhagyásakor a határhoz igazodik; az Esc visszaállítja az előző értéket.
- **Pontosabb dokumentáció:** a README több állítását a program tényleges működéséhez igazítottuk.
- **Ismert korlát:** keskeny ablakban (telefonméretben) az új VU-mérőpár kicsi; a keskeny elrendezés egy következő kiadásban javul.

### Újdonságok (5.2.1)

**Letöltés (5.2.1):**
- Windows 11: [Aqulify-Setup-5.2.1.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.2.1/Aqulify-Setup-5.2.1.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.2.1/Aqulify-Setup-5.2.1.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-5.2.1-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.2.1/Aqulify-5.2.1-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.2.1/Aqulify-5.2.1-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-5.2.1.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.2.1/Aqulify-Linux-5.2.1.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.2.1/Aqulify-Linux-5.2.1.tar.gz.sha256))
- Fedora: [aqulify-5.2.1-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.2.1/aqulify-5.2.1-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_5.2.1-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.2.1/aqulify_5.2.1-1_amd64.deb) · Arch: [aqulify-5.2.1-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.2.1/aqulify-5.2.1-1-x86_64.pkg.tar.zst)
- Raspberry Pi 4 / 5 (Raspberry Pi OS, 64 bit): [aqulify_5.2.1-1.pi1_arm64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.2.1/aqulify_5.2.1-1.pi1_arm64.deb) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.2.1/aqulify_5.2.1-1.pi1_arm64.deb.sha256)) · útmutató: `docs/pi.md`
- Android-alkalmazás 1.8.0 (változatlan, az 5.1.0-s kiadásban): [Aqulify-Remote-1.8.0.apk](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.1.0/Aqulify-Remote-1.8.0.apk) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.1.0/Aqulify-Remote-1.8.0.apk.sha256))
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

Ez a kiadás a VU-mérőt egészíti ki, néhány felületi részletet csiszol, és egy belső tesztet javít. A hangfeldolgozás nem változott, az Android-alkalmazás sem (1.8.0). Az 5.2.0 ismert korlátai továbbra is érvényesek (lásd az alábbi 5.2.0 fejezetet).

- **VU-mérő:** a referenciaszint választható (−18, −14 vagy −12 dBFS, alapból −14). A piros mező mellett magyarázat áll: a hangos átlagszintet jelzi, nem torzítást.
- **Letisztultabb felület:** az Összevetésben a Mély–Közép–Magas sávcsík pontosan a grafikonhoz igazodik. A Most szól nézetben nagyobb a borító, és kompaktabb a DSP-kártya, összecsukva is. A felső sávban a béta jelzés megszűnt, a pontos verzió a jobb oldali jelvényben látszik.
- **Belső tesztjavítás:** a lejátszó egyik időzítésfüggő belső tesztje terhelés alatt néha tévesen bukott; most állapotra vár. Ez a programot nem érinti.

### Újdonságok (5.2.0)

**Letöltés (5.2.0):**
- Windows 11: [Aqulify-Setup-5.2.0.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.2.0/Aqulify-Setup-5.2.0.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.2.0/Aqulify-Setup-5.2.0.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-5.2.0-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.2.0/Aqulify-5.2.0-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.2.0/Aqulify-5.2.0-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-5.2.0.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.2.0/Aqulify-Linux-5.2.0.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.2.0/Aqulify-Linux-5.2.0.tar.gz.sha256))
- Fedora: [aqulify-5.2.0-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.2.0/aqulify-5.2.0-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_5.2.0-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.2.0/aqulify_5.2.0-1_amd64.deb) · Arch: [aqulify-5.2.0-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.2.0/aqulify-5.2.0-1-x86_64.pkg.tar.zst)
- Raspberry Pi 4 / 5 (Raspberry Pi OS, 64 bit): [aqulify_5.2.0-1.pi1_arm64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.2.0/aqulify_5.2.0-1.pi1_arm64.deb) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.2.0/aqulify_5.2.0-1.pi1_arm64.deb.sha256)) · útmutató: `docs/pi.md`
- Android-alkalmazás 1.8.0 (változatlan, az 5.1.0-s kiadásban): [Aqulify-Remote-1.8.0.apk](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.1.0/Aqulify-Remote-1.8.0.apk) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.1.0/Aqulify-Remote-1.8.0.apk.sha256))
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

> **Ha 5.0.0–5.0.2-es verzióról frissítesz az új, 5.0-s felületen:** ezekben a verziókban az 5.0-s felület frissítés-keresése nem találja meg az új kiadásokat. Kérünk, ezt az egy frissítést töltsd le a weboldalról (https://aqulify.pages.dev/hu/) vagy a fenti linkekről, és telepítsd a meglévő fölé. Az 5.1.0-tól a frissítés-keresés az 5.0-s felületen is magától működik.

Ez a kiadás az 5.0-s felület megújítását és a túlterhelés-érzékelést hozza. A hangfeldolgozás bitpontossági viselkedése nem változott: ahol a DSP nem módosít a jelen, a jel érintetlenül megy át (Linuxon mérve: a bemenet és a kimenet SHA-256 összevetésével, null kimeneten, FLAC 192/24 és 96/24, illetve 48/16-os rendszerhang mellett). A régi (4.x) felületen csak a verziószám változott. Az Android-alkalmazás nem változott (1.8.0).

- **Megújított 5.0-s felület:**
  - Új keret: alsó inspektor, egysoros fejléc, a Hangminőség-oszlop helye (jobbra, balra vagy alul) és mérete állítható, a felső menüsor minden szélességen elfér.
  - Kártyás Beállítások és négy új témacsalád; VU-mérők az Analóg fülön és a lejátszósávban; a Most szól nézet borító- és DSP-kártyával.
  - Hangzás nézet új EQ-grafikonnal, célsávval az EQ-vásznon, és az EQ fázisgrafikonja a futó mód szerint. Eszközök › Összevetés oldal.
  - A felületen a feliratok a tényleges állapotot mondják; több levágott vagy nyers felirat javítva.

- **Túlterhelés-javaslat:** a motor másodpercenként méri a szálak CPU-idejét és a kimenet kihagyásait. Ha a gép nem bírja a beállítást, a felület könnyebb beállítást javasol (Átállítás, Más könnyítés…, Most nem, Ne figyelmeztessen), amely egy kattintással visszavonható. Az új Beállítások › Mintavételezés › Terhelés kártya mutatja az állapotot, a simított tartalékot és az alkalmazott könnyítéseket. A lépést a motor csak akkor fogadja el, ha éppen ajánlott, és a könnyítés nem állíthatja le az EQ-t. Linuxon van végső védőháló is: a rendszerhang felmintavételezése csak tartós hangkimaradásnál kapcsol ki magától, és újrapróbálható.
  - Windowson és macOS-en a figyelő és a vezérlő megvan, de valódi Windows-eszközön, ASIO-n és DAC-on, valamint macOS-en még nem próbáltuk ki; a rendszerhang védőhálója ezeken a rendszereken nincs megvalósítva.

- **EQ:**
  - Az EQ-adatbázis (OPRA) új forrásként használható a kész EQ betöltésében; az adatot kattintásra tölti le, a forrás megjelölésével.
  - A betöltött EQ előerősítése követi a görbét, így a jel kevésbé vezérelhet túl; az EQ-skála betöltés után is igazodik.

- **Mérési grafikon:** a kurzorsor a frekvencia mellett a hangjegyet és az eltérést is mutatja (hangolás 400–480 Hz); sávnév-csík a frekvenciatengelyes grafikonokon; „Kép” gomb a grafikon PNG-ként való mentéséhez. macOS-en natív mentőablak jelenik meg; ezt valódi Macen még nem próbáltuk ki.

- **Élő korlát:** Automatikus módban a 30 ms-os korlát csak ismert videós forrásnál kapcsol be; az ismeretlen forrás, a zene és a felismerés nélküli platform (macOS) a választott módot kapja.

- **Javítások:**
  - A tekerősáv húzott pozíciója nem ragad be Stop vagy számváltás után.
  - Linux: az élő felmintavételezés nem kapcsol ki tartósan, ha a forrás megáll (#118).
  - macOS: ha a kimenet IOProc-ja nem indul el, a motor egyszer újrapróbálja, utána őszinte hibakódot ad (#116). Valódi Macen még nem ellenőrzött.
  - Szobakorrekció visszavonása: a limitert, a késleltetést, a polaritást és az A/B állást is visszaállítja; a Magic és a konvolver kapcsolója a motor állapotát követi.

- **Ismert korlátok:**
  - Több kimenetnél (Linux, macOS) a pozitív útszint és az út EQ-emelése a limiter után hat, ezért bekapcsolt limiter mellett is túlvezérelhet a kimenet. Ez korábbi verziók óta így van; a felület figyelmeztet, ha emelés van. A hangút nem változott.
  - A limiter True Peak túlmintavételezése 176,4 kHz-től nem fut; a panel ezt kiírja.
  - Két zónánál, rendszerhang és saját felmintavételezés mellett a második zóna 48 kHz-en marad: a 192 kHz-es jelet lassabban kapja; ezt a végső teszt találta, javítása nem része ennek a kiadásnak.
  - DSD256 → 768 kHz átalakítás két zónával a próbagépen kihagyott; a túlterhelés-tanácsadó ezt nem minden futásban jelezte.
  - Nem ellenőrizve: valódi DAC, Windows-motor és ASIO, macOS, Raspberry Pi, telefon, Bluetooth.

- **Fordítások:** az új feliratok magyarul és angolul készültek; a többi nyelven egyelőre angolul jelennek meg.

### Újdonságok (5.1.2)

**Letöltés (5.1.2):**
- Windows 11: [Aqulify-Setup-5.1.2.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.1.2/Aqulify-Setup-5.1.2.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.1.2/Aqulify-Setup-5.1.2.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-5.1.2-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.1.2/Aqulify-5.1.2-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.1.2/Aqulify-5.1.2-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-5.1.2.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.1.2/Aqulify-Linux-5.1.2.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.1.2/Aqulify-Linux-5.1.2.tar.gz.sha256))
- Fedora: [aqulify-5.1.2-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.1.2/aqulify-5.1.2-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_5.1.2-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.1.2/aqulify_5.1.2-1_amd64.deb) · Arch: [aqulify-5.1.2-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.1.2/aqulify-5.1.2-1-x86_64.pkg.tar.zst)
- Raspberry Pi 4 / 5 (Raspberry Pi OS, 64 bit): [aqulify_5.1.2-1.pi1_arm64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.1.2/aqulify_5.1.2-1.pi1_arm64.deb) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.1.2/aqulify_5.1.2-1.pi1_arm64.deb.sha256)) · útmutató: `docs/pi.md`
- Android-alkalmazás 1.8.0 (változatlan, az 5.1.0-s kiadásban): [Aqulify-Remote-1.8.0.apk](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.1.0/Aqulify-Remote-1.8.0.apk) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.1.0/Aqulify-Remote-1.8.0.apk.sha256))
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

> **Ha 5.0.0–5.0.2-es verzióról frissítesz az új, 5.0-s felületen:** ezekben a verziókban az 5.0-s felület frissítés-keresése nem találja meg az új kiadásokat. Kérünk, ezt az egy frissítést töltsd le a weboldalról (https://aqulify.pages.dev/hu/) vagy a fenti linkekről, és telepítsd a meglévő fölé. Az 5.1.0-tól a frissítés-keresés az 5.0-s felületen is magától működik.

Ez a kiadás csak az 5.0-s felületet érinti; a hangfeldolgozás nem változott. A macOS-telepítő az 5.1.1-ből kimaradt; ebben a kiadásban benne van.

- **Ébrentartás-kapcsoló:** Windowson és macOS-en, ahol a motor nem támogatja a hangkártya ébrentartását, a kapcsoló le van tiltva, és mellette felirat jelzi, hogy ezen a rendszeren nincs megvalósítva.

- **Hibajelentő ablak:** küldés után az ablak kiürül, tünetváltáskor az előnézet azonnal frissül, és a kiválasztott tünet gombja a sima stílusban is jól látszik.

- **Fordítások:** az új feliratok magyarul és angolul készültek; a többi nyelven egyelőre angolul jelennek meg.

### Újdonságok (5.1.1)

**Letöltés (5.1.1):**
- Windows 11: [Aqulify-Setup-5.1.1.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.1.1/Aqulify-Setup-5.1.1.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.1.1/Aqulify-Setup-5.1.1.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-5.1.1-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.1.1/Aqulify-5.1.1-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.1.1/Aqulify-5.1.1-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-5.1.1.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.1.1/Aqulify-Linux-5.1.1.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.1.1/Aqulify-Linux-5.1.1.tar.gz.sha256))
- Fedora: [aqulify-5.1.1-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.1.1/aqulify-5.1.1-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_5.1.1-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.1.1/aqulify_5.1.1-1_amd64.deb) · Arch: [aqulify-5.1.1-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.1.1/aqulify-5.1.1-1-x86_64.pkg.tar.zst)
- Raspberry Pi 4 / 5 (Raspberry Pi OS, 64 bit): [aqulify_5.1.1-1.pi1_arm64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.1.1/aqulify_5.1.1-1.pi1_arm64.deb) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.1.1/aqulify_5.1.1-1.pi1_arm64.deb.sha256)) · útmutató: `docs/pi.md`
- Android-alkalmazás 1.8.0 (változatlan, az 5.1.0-s kiadásban): [Aqulify-Remote-1.8.0.apk](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.1.0/Aqulify-Remote-1.8.0.apk) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.1.0/Aqulify-Remote-1.8.0.apk.sha256))
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

> **Ha 5.0.0–5.0.2-es verzióról frissítesz az új, 5.0-s felületen:** ezekben a verziókban az 5.0-s felület frissítés-keresése nem találja meg az új kiadásokat. Kérünk, ezt az egy frissítést töltsd le a weboldalról (https://aqulify.pages.dev/hu/) vagy a fenti linkekről, és telepítsd a meglévő fölé. Az 5.1.0-tól a frissítés-keresés az 5.0-s felületen is magától működik.

Ez a kiadás csak az 5.0-s felületet érinti; a hangfeldolgozás és a régi felület nem változott.

- **DSP-lánc lista a teljes sávon:** a jobb oldali sávban a modulok listája a teljes magasságot kapja, a kijelölt modul beállításai pedig a modul sora alatt nyílnak le (egyszerre egy, induláskor mind csukva). A lenyíló részben nincs második név és BE/KI kapcsoló: a modul sora az egyetlen.

- **Állítható sávszélesség:** a jobb oldali sáv széle egérrel húzható, 300 px-től az ablak feléig (alapból 340 px). Billentyűzettel a ←/→ (Shifttel nagyobb lépésben), a Home és az End állítja; dupla kattintás vagy Enter visszaállítja az alapméretet. A választott szélesség megmarad.

- **Mono: visszavonható javasolt beállítások:** a Zenehallgatás, a Bakelit és a Lineáris fázis gomb újabb megnyomása visszavonja a javasolt beállítást, és visszaállítja a megnyomás előtti keverést, határfrekvenciát és módot. A mélyvágás nem része a javasolt beállításnak, ezért nem változik.

- **Crossfeed: visszavonható javasolt beállítások:** az aktív javasolt beállítás gombjának újabb megnyomása visszaállítja a megnyomás előtti határfrekvenciát és erősséget, „Egyéni” jelöléssel; a modul be- vagy kikapcsolt állapota nem változik. Ha az előző állapot nem ismert, a határ és az erősség marad, és csak a jelölés lesz „Egyéni”.
  - Ismert korlát (Mono és Crossfeed): ha a beállítást közben a telefonról vagy egy másik ablakból módosították, a gomb egy korábbi, mentett állapotot hozhat vissza.

- **Fordítások:** az új felirat (a sáv fogantyújáé) magyarul és angolul készült; a többi nyelven egyelőre angolul jelenik meg.

### Újdonságok (5.1.0)

**Letöltés (5.1.0):**
- Windows 11: [Aqulify-Setup-5.1.0.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.1.0/Aqulify-Setup-5.1.0.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.1.0/Aqulify-Setup-5.1.0.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-5.1.0-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.1.0/Aqulify-5.1.0-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.1.0/Aqulify-5.1.0-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-5.1.0.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.1.0/Aqulify-Linux-5.1.0.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.1.0/Aqulify-Linux-5.1.0.tar.gz.sha256))
- Fedora: [aqulify-5.1.0-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.1.0/aqulify-5.1.0-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_5.1.0-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.1.0/aqulify_5.1.0-1_amd64.deb) · Arch: [aqulify-5.1.0-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.1.0/aqulify-5.1.0-1-x86_64.pkg.tar.zst)
- Raspberry Pi 4 / 5 (Raspberry Pi OS, 64 bit): [aqulify_5.1.0-1.pi1_arm64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.1.0/aqulify_5.1.0-1.pi1_arm64.deb) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.1.0/aqulify_5.1.0-1.pi1_arm64.deb.sha256)) · útmutató: `docs/pi.md`
- Android-alkalmazás 1.8.0 (Android 8+, távirányító és helyi lejátszó): [Aqulify-Remote-1.8.0.apk](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.1.0/Aqulify-Remote-1.8.0.apk) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.1.0/Aqulify-Remote-1.8.0.apk.sha256))
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

> **Ha 5.0.0–5.0.2-es verzióról frissítesz az új, 5.0-s felületen:** ezekben a verziókban az 5.0-s felület frissítés-keresése nem találta meg az új kiadásokat, ezért az 5.1.0 megjelenését sem fogja jelezni. Kérünk, ezt az egy frissítést töltsd le a weboldalról (https://aqulify.pages.dev/hu/) vagy a fenti linkekről, és telepítsd a meglévő fölé. Az 5.1.0-tól a frissítés-keresés az 5.0-s felületen is magától működik. A régi felületen a keresés eddig is rendben volt.

- **Hangminőség ablak és fokozatok (kísérleti):** az 5.0-s felület Eszközök lapján és a DSP-lánc inspektorában új Hangminőség kártya. Három fokozat közül lehet választani (Kis gépigény, Kiegyensúlyozott, Legjobb); ha a modulokat kézzel állítod, a fokozat „Egyéni”, és az előző fokozat egy gombbal visszaállítható. A kártya kiírja a rendszerhang és a lejátszó DSP-késleltetését, és azt is, mi nincs megvalósítva az adott gépen.
  - **Rendszerhang (Linux, macOS):** a rendszerhang útja legfeljebb 30 ms DSP-késleltetéssel szól, hogy videónál a hang ne maradjon el a képtől. Ahol egy modul ennél többet kérne, az ezen az úton kisebb késleltetésű módban fut; a mentett beállítás nem változik. Linuxon a korlát a hangforrás szerint magától old: ha legalább 3 másodpercig csak zenelejátszó szól, a hosszabb szűrők is futhatnak, videónál vagy ismeretlen forrásnál azonnal visszaáll a 30 ms. Ez kézzel is rögzíthető (Mindig rövid / Mindig hosszú). macOS-en a forrásfelismerés nincs megvalósítva (ott az Automatikus mód tartja a korlátot); Windowson a korlát nincs megvalósítva.
  - **Beépített lejátszó, kizárólagos mód (Linux, macOS):** a lejátszó saját DSP-láncán a Kiegyensúlyozott fokozat 13-as, a Legjobb 16-os rangú EQ-szűrőt és a leghosszabb Loudness-szűrőt használja. A 16-os rang a mélyben pontosabban követi a beállított görbét: mérve (48 kHz, 35 Hz-es, Q 8-as harangszűrő, SPM mód) 0,08 dB-re, a korábbi 12-es rang 3,3 dB-jével szemben; az ára a nagyobb késleltetés (48 kHz-en magáé az EQ-szűrőé kb. 1,4 s), amit a lejátszó beszámít a pozícióba és a szám végébe. Tekeréskor, szünetkor és kézi számváltáskor a lánc kiürül, így a korábbi hang nem szól bele (hézagmentes váltáskor nem ürül). Osztott módban a lejátszó a rendszerhang útján szól; Windowson a lejátszó hosszú szűrője nincs megvalósítva. Valódi DAC-on és Raspberry Pi-n még nem próbáltuk.

- **EQ: a szűrő a háttérben készül el:** FIR, FFT és SPM módban az EQ szűrőjét sávállításkor, módváltáskor és mintavétel-váltáskor egy háttérszál számolja ki (ha nem készül el időben, a korábbi módon a hangfeldolgozás); sávállításkor a korábbi szűrő szól, amíg az új elkészül. A hangfeldolgozás így sávállításkor kisebb csúcsterhelést kap: mérve (Linuxon, a feldolgozó szál CPU-ideje, 16-os rang, 48 kHz, 1024 mintás blokk) a sávállítás utáni leglassabb blokk FIR és FFT módban 3,4–6,1 ms, SPM módban 1,5–2,1 ms lett, a korábbi 5,6–10 ms (csúcsban 17 ms) helyett. A kimenet bitre megegyezik a korábbi számítással (teszttel ellenőrizve).

- **EQ és Loudness: a mintavételhez igazított szűrőhossz:** a FIR/FFT/SPM EQ és a Loudness szűrőhossza a mintavétellel együtt nő, így a mély felbontása és a késleltetés 88,2–384 kHz-en is nagyjából ugyanakkora, mint 44,1/48 kHz-en. 44,1/48 kHz-en nem változott semmi.

- **Mono és Mélyvágás: IIR vagy lineáris fázisú (FIR) mód (5.0-s felület):** a Mono panelen a Mélyvágás és a Mono külön rész, mindkettőn választható az IIR és a lineáris fázisú FIR mód. A FIR amplitúdója azonos az IIR-ével, fázistorzítás nélkül, cserébe késleltetéssel; a panel kiírja a ténylegesen futó módot és a késleltetést. Új javasolt beállítás: „Lineáris fázis”. A javasolt beállítások mostantól a mélyvágást nem állítják (a Zenehallgatás és a Bakelit eddig 15, illetve 25 Hz-re állította); ezt a súgó írja le.

- **Analóg nézet (5.0-s felület):** új nézet orsós magnóval, lemezjátszóval vagy VU-mérővel, Fém, Fa és Vonalas stílusban. A bal és a jobb csatorna szintje külön látszik (0 VU = −18 dBFS RMS). A pozíciót a saját lejátszó vagy a lejátszó program adja; ha nem ismert, a nézet ezt kiírja, és csak a forgás és a szint valós. A rajzolás legfeljebb 30 kép/s.

- **Nagyobb hangerőcsúszka (5.0-s felület):** a hangerőcsúszka szélesebb, a fogópontja nagyobb, így egérrel pontosabban állítható; az egérgörgő 1 %-onként lépteti.

- **Mérés nézet és új elemzések (kísérleti):** a szobamérés saját oldalt kapott (Eszközök › Mérés), háromlépéses mérőablakkal. A frekvenciamenet mellett megjelenik a fázis, a csoportkésleltetés, a frekvenciafüggő ablakkal (FDW) számolt menet, az energia–idő görbe, a lépésválasz, a vízesés (lecsengés) és a sávonkénti utózengési idők (EDT, T20, T30, C50, C80, D50, Ts). A mért impulzusválasz pontonként megmarad (legfeljebb 10 pont), elmenthető, WAV-ként letölthető, minimálfázisú változatban is, és egy kattintással a konvolverbe tölthető. Új „Zengés mód” a hosszabb lecsengésű termekhez. Az elemzéseket szimulált teremmel és digitális hurokkal ellenőriztük; valódi mérőmikrofonnal még nem. Raspberry Pi-n a harmadoktávos számítás tovább tarthat.

- **True-stereo konvolúció (kísérleti):** a konvolver 4 csatornás impulzusválaszt (bal→bal, bal→jobb, jobb→bal, jobb→jobb) is fogad. A 3 és az 5 vagy több csatornás fájlt a program érthető üzenettel elutasítja. Valódi 4 csatornás IR-fájllal még nem próbáltuk.

- **Pontosabb EQ-import és -export:**
  - A 24, 36 és 48 dB/oktávos felül- és aluláteresztő mostantól valóban ekkora meredekséggel szól (eddig 12 dB/oktávval szólt, miközben az előnézet a megadottat mutatta).
  - Amit a program nem tud hűen átvenni (6 és 18 dB/oktávos felül- vagy aluláteresztő, egyedi jóságú meredek szűrő, 6 dB-es polc, „Copy: L=R R=L” sor), az a sor okkal kimarad, és a felület ezt meg is írja; az 5.0-s felület mappás importja fájlonként is.
  - Ha a túlvezérlés elleni védelem a fájl előerősítésénél kisebbet állít be, a visszajelzés a ténylegesen beállított értéket írja ki.
  - Az APO-formátumú export a meredek felül- és aluláteresztőt pontos, többsoros alakban írja ki, és visszaimportáláskor újra egyetlen sáv lesz belőle; ami nem írható ki pontosan, arra az export figyelmeztet.
  - Biztonság: a `C:x`, `\x` és `\\gép\megosztás` alakú Include-útvonalakat az import elutasítja.

- **Bluetooth-kimenet és eszközönkénti profil (kísérleti):** a motor Windowson, Linuxon és macOS-en felismeri a Bluetooth-kimenetet; ilyenkor a jelút „Bluetooth: tömörített átvitel” sort mutat, és nem állít érintetlen átvitelt. Az 5.0-s felület automatikus profilváltójában negyedik kategória a Bluetooth, alatta pedig eszközönként is rendelhető profil. A váltást a motor végzi, nyitott ablak nélkül is; megszűnt egy kettős betöltés, amelynél a felület felülírhatta a motor választását. Valódi Bluetooth-eszközzel még nem próbáltuk.

- **Lejátszás hálózati lejátszón (kísérleti):** a Beállítások › Hangkimenet „Hálózati lejátszók” része (mindkét felületen) megkeresi a helyi hálózat UPnP/DLNA és OpenHome lejátszóit. Az 5.0-s felület lejátszósávján a „Hol szóljon?” gombbal a zenetár lejátszási sora egy vezérelhető lejátszón szólaltatható meg, hangerővel, némítással (ha a lejátszó tudja), szünettel, léptetéssel és (ha a lejátszó engedi) tekeréssel. A lejátszó az eredeti fájlt tölti le erről a gépről, és maga dekódolja: az Aqulify hangbeállításai ilyenkor nem hatnak rá, és a felület ezt ki is írja (a „Most szól” nézetben „Eredeti fájl” jelvény). Ha a lejátszó nem kéri le a fájlt (például tűzfal miatt), a felület hibasávot mutat, Linuxon a szükséges paranccsal. A letöltés a helyi hálózaton, titkosítatlanul megy (TCP 47825); a gép csak a kiválasztott lejátszót engedi be, kulccsal védve. Linuxon a csomagok „aqulify” firewalld-szolgáltatása, Windowson a telepítő tűzfalszabálya nyitja a portot. Csak szimulált lejátszóval próbáltuk.
  - Ismert korlátok: a rádió csak ezen a gépen szól (amíg hálózati lejátszó a cél, nem indítható); nincs borítókép; a választás újraindítás után nem marad meg; a lejátszón közvetlenül állított hangerő nem mindig látszik a felületen. Ha a lejátszó egy számot nem tud lejátszani, azt jelzés nélkül átugorhatja, hiba után pedig a kapcsolódás elakadhat; ilyenkor az „Újra” gomb indítja újra.

- **Profilmentés javítva:** a csak a jobb csatornát érintő EQ-módosítás eddig nem mentődött a profilba (az 5.0-s és a régi felületen sem); most mentődik. Importált vagy AutoEq-profilnál ilyenkor „– egyedi” másolat készül, az eredeti változatlan marad. Az 5.0-s felület az EQ-módot és (a késleltetést tároló profilban) a késleltetést is menti. Több kimenetnél a zóna szerkesztése közben a módosítás már nem íródik a fő kimenet profiljába; az 5.0-s felületen ezért a zóna sávjainak módosítása nem mentődik automatikusan profilba, hanem a „Mentés új profilként” gombbal menthető. IR-profil választásakor a jelút kártya nem mutat tévesen „Nincs aktív DSP”-t.

- **Frissítés-keresés az 5.0-s felületen:** a keresés a megfelelő helyen nézi az új kiadásokat, és csak a valóban újabb verziót ajánlja. Bekapcsolva indulás után naponta egyszer magától is keres; a „Kihagyom” megmarad, más nyitott ablak fölé nem ugrik fel, és a beállítás közös a régi felülettel. A telepítés lépései lefordítva látszanak, sikertelen telepítés után pedig a gomb a kiadás oldalát nyitja meg.

- **Megbízhatóság:** a motor hálózati portjait és belső csöveit a motor által indított segédprogramok nem öröklik, így azok nem tarthatják foglalva a portot. Windowson a futás közben kért kézi hibajelentésből ritkán hiányozhatott a motor állapota; most nem. A célgörbe szöveges exportjának végződése mostantól `.house-curve.txt`.

- **Android-alkalmazás 1.8.0:**
  - **Helyi lejátszás:** új mód a távirányító mellett. A telefon a saját zenéit (a Zene és a Letöltések mappából, albumonként) is lejátssza, a telefonon futó, legfeljebb 32 sávos EQ-val. A gép EQ-profiljai egy gombbal átvehetők a telefonra; ami a telefonon nem valósítható meg, azt az átvétel okkal együtt kiírja. A profil a telefon kimenetéhez (beépített hangszóró, vezetékes, USB vagy Bluetooth) rendelhető, és váltáskor magától betöltődik. A DSD-fájlokat a telefonos lejátszó még nem játssza le.
  - **Vezérlés a háttérből:** távirányító módban a gép lejátszása az értesítésből, a médiagombokkal és a zárolt képernyőről is vezérelhető, akkor is, ha az alkalmazás a háttérben van.
  - **Több hely a zenetárnak:** lejátszás közben az EQ kártya egy sorra csukódik, koppintásra kinyílik.
  - **Pontos felirat:** kikapcsolt EQ-nál a felirat azt mondja, ami történik: „Kikapcsolva: az EQ nem módosítja a hangot.”, 24 bites forrásnál pedig „Kikapcsolva. A 24 bites forrás 16 biten szól.”
  - Telefonon kipróbálva (Android 14): helyi lejátszás, EQ, profilátvétel, háttér- és zárképernyős vezérlés. Valódi Bluetooth-, vezetékes és USB-kimenettel a kimenethez rendelést még nem próbáltuk.

- **Fordítások:** az új szövegek magyarul és angolul készültek; a többi nyelven egyelőre angolul jelennek meg.

### Újdonságok (5.0.2)

**Letöltés (5.0.2):**
- Windows 11: [Aqulify-Setup-5.0.2.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.0.2/Aqulify-Setup-5.0.2.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.0.2/Aqulify-Setup-5.0.2.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-5.0.2-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.0.2/Aqulify-5.0.2-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.0.2/Aqulify-5.0.2-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-5.0.2.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.0.2/Aqulify-Linux-5.0.2.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.0.2/Aqulify-Linux-5.0.2.tar.gz.sha256))
- Fedora: [aqulify-5.0.2-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.0.2/aqulify-5.0.2-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_5.0.2-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.0.2/aqulify_5.0.2-1_amd64.deb) · Arch: [aqulify-5.0.2-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.0.2/aqulify-5.0.2-1-x86_64.pkg.tar.zst)
- Raspberry Pi 4 / 5 (Raspberry Pi OS, 64 bit): [aqulify_5.0.2-1.pi1_arm64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.0.2/aqulify_5.0.2-1.pi1_arm64.deb) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.0.2/aqulify_5.0.2-1.pi1_arm64.deb.sha256)) · útmutató: `docs/pi.md`
- Android-távirányító (Android 8+): [Aqulify-Remote-1.7.1.apk](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.0.2/Aqulify-Remote-1.7.1.apk) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.0.2/Aqulify-Remote-1.7.1.apk.sha256))
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

- **Windows – „Minden hang” és energiatakarékosság:** a rendszerhang-híd 10 s teljes csend után megállítja a DAC-kimenetét, és az első hallható hangra azonnal újraindítja, így csendben nem tartja ébren a gépet (alvás, hibernálás, Modern Standby). Alváskor a híd és a vízesés lehallgatása leáll, ébredéskor újraindul; tartós csendben ritkábban kérdez le, és az őrszem ritkábban ír a lemezre. A beépített lejátszó működése nem változott.

- **Linux – mappás EQ-import:** a linuxos ablakban a „Mappa hozzáadása” most valóban mappát választ, és a mappa (almappáival együtt) importálható EQ- és IR-fájljai profilként betöltődnek.

- **macOS – mappás EQ-import:** a macOS-ablak fájlválasztója a „Mappa hozzáadása” gombnál most mappát enged választani (eddig csak fájlt), így a mappás import macOS-en is a mappa fájljaival dolgozik. Más fájlválasztóknál nem változott semmi.

- **Linux – tálcaikon és távvezérlés:** a tálcáról indított felület a grafikus munkamenet környezetével indul (akkor is, ha a motor az asztal előtt indult el); a felület nem foglalja tovább a motor hálózati portját, így a motor újraindítása után sem jelenik meg tévesen a „másik Aqulify-motor is fut” figyelmeztetés; a tálcamenü „Kilépés” pontja a nyitott felületablakot is bezárja. A csomagok (RPM, deb, Arch) „aqulify” firewalld-szolgáltatást hoznak a telefonos távvezérléshez; ezt nem kapcsolják be maguktól, a bekapcsolás módja a README-ben van.

- **Felület 5.0 – fém gombok:** a fém stílusú gombok a telefonos alkalmazás gombjaihoz igazodnak (lekerekítés, csiszolt alumínium, a kiválasztott elem LED-del, félig benyomva); a LED középre került, és kiválasztáskor nem ugrik el a felirat. A sima stílus nem változott.

- **Android-távirányító 1.7.1:** − és + léptetőgomb a DSP-csúszkák, az EQ-előerősítés és a haladó felmintavételezés csúszkái mellett (nyomva tartva ismétel, a gép a végső értéket kapja); az online adatbázisból alkalmazott EQ-profil 10 másodpercig visszavonható a Profilok lap alján.

### Újdonságok (5.0.1)

**Letöltés (5.0.1):**
- Windows 11: [Aqulify-Setup-5.0.1.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.0.1/Aqulify-Setup-5.0.1.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.0.1/Aqulify-Setup-5.0.1.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-5.0.1-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.0.1/Aqulify-5.0.1-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.0.1/Aqulify-5.0.1-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-5.0.1.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.0.1/Aqulify-Linux-5.0.1.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.0.1/Aqulify-Linux-5.0.1.tar.gz.sha256))
- Fedora: [aqulify-5.0.1-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.0.1/aqulify-5.0.1-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_5.0.1-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.0.1/aqulify_5.0.1-1_amd64.deb) · Arch: [aqulify-5.0.1-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.0.1/aqulify-5.0.1-1-x86_64.pkg.tar.zst)
- Raspberry Pi 4 / 5 (Raspberry Pi OS, 64 bit): [aqulify_5.0.1-1.pi1_arm64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.0.1/aqulify_5.0.1-1.pi1_arm64.deb) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.0.1/aqulify_5.0.1-1.pi1_arm64.deb.sha256)) · útmutató: `docs/pi.md`
- Android-távirányító (Android 8+): [Aqulify-Remote-1.7.0.apk](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.0.1/Aqulify-Remote-1.7.0.apk) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.0.1/Aqulify-Remote-1.7.0.apk.sha256))
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

- **Mono modul – fázishelyes mélyösszevonás:** a mélytartomány mono-összevonása most mindenpasszos fáziskiegyenlítéssel történik (M = AP(M), S = AP(S) − a·LP(S)), így az összevonás bármely mértékénél egyenletes és kiegyensúlyozott a mély. 0 %-on a jel változatlanul megy át, a modul nem ad késleltetést. Két javasolt beállítás került a Mono panelre: **Zenehallgatás** (szubszonikus szűrő 15 Hz, mono 80 Hz alatt) és **Bakelit** (25 Hz, mono 150 Hz alatt).

- **Felület 5.0 – Támogatás gomb a felső sávban:** a Támogatás gomb a felső sávba került, a 4.x-ből ismert pulzáló fénnyel; a „Vissza a régi felületre” a ⋯ menübe költözött.

- **Android-távirányító 1.7.0:** átrendezett Párosítás lap; külön töltés-, üres-, hiba- és kapcsolat nélküli állapot a zenetárban és a DSP-nél; kapcsolat nélkül a vezérlők letiltva látszanak; a gép eltávolítása megerősítést kér; a lejátszón megjelenik a gép neve, és a „Hangút” sor összecsukható; jobb akadálymentesség (nevek a gombokon és csúszkákon, 48 dp-s érintési felületek, élő régiók).

### Újdonságok (5.0.0)

**Letöltés (5.0.0):**
- Windows 11: [Aqulify-Setup-5.0.0.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.0.0/Aqulify-Setup-5.0.0.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.0.0/Aqulify-Setup-5.0.0.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-5.0.0-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.0.0/Aqulify-5.0.0-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.0.0/Aqulify-5.0.0-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-5.0.0.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.0.0/Aqulify-Linux-5.0.0.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.0.0/Aqulify-Linux-5.0.0.tar.gz.sha256))
- Fedora: [aqulify-5.0.0-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.0.0/aqulify-5.0.0-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_5.0.0-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.0.0/aqulify_5.0.0-1_amd64.deb) · Arch: [aqulify-5.0.0-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.0.0/aqulify-5.0.0-1-x86_64.pkg.tar.zst)
- Raspberry Pi 4 / 5 (Raspberry Pi OS, 64 bit): [aqulify_5.0.0-1.pi1_arm64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.0.0/aqulify_5.0.0-1.pi1_arm64.deb) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v5.0.0/aqulify_5.0.0-1.pi1_arm64.deb.sha256)) · útmutató: `docs/pi.md`
- Android-távirányító (Android 8+, változatlan): [Aqulify-Remote-1.6.0.apk](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.1.0/Aqulify-Remote-1.6.0.apk) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.1.0/Aqulify-Remote-1.6.0.apk.sha256))
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

- **Új, 5.0-s kezelőfelület (béta):** teljesen újraírt, letisztultabb felület, az alkalmazás alapból ezzel indul. Benne van a DSP-lánc inspektorral, interaktív EQ-grafikon élő spektrummal, 3D vízesés, zenetár, rádió, eszközök (AutoEq-kereső, importálás, szobakorrekció, burn-in, automatikus profilváltó) és 10 téma. A régi felület a Beállítások / Általános fülön továbbra is választható (Windows, macOS, Linux).

- **Most szól nézet:** nagyobb borító keskeny vezérlőoszloppal, a borító színeit követő háttér, és a kis felbontású borítók élesebb felskálázása. Kérésre online borítókeresés (MusicBrainz + Cover Art Archive), alapból kikapcsolva; videós forrásnál az „Előadó - Dal” címből is keres. Külső lejátszó (pl. böngésző) léptetésekor nem villan fel egy másik lap képe, és a csúszka az új dal megjelenéséig áll.

- **Fejhallgató-korrekció saját célgörbéhez:** a fejhallgató mérését a választott célgörbéhez igazítja (PEQ-illesztés). Betölthető a saját bal/jobb mérésed is, választható mérőfej, közös vagy csatornánkénti korrekcióval. Új célgörbe-szerkesztő és saját célgörbe-tár.

- **DST-tömörített DSDIFF (.dff) és SACD ISO lejátszás (kísérleti):** a DST-tömörített .dff fájlok és a SACD ISO-képfájlok sztereó területe lejátszható PCM-ként vagy DoP-pal (macOS-en PCM-ként), tekeréssel. A többcsatornás terület nincs megvalósítva; valódi lemezképpel még nem próbáltuk.

- **Megbízhatóbb működés alvás és leállítás körül:** alvásból ébredve (Modern Standby is) nincs téves lefagyásjelzés, Windowson pedig a beállítások gépleállításkor biztosan lemezre kerülnek, és a rendszer szabályos leállításai nem okoznak téves hibajelentést.

- **Fordítások:** a szobamérés angolul maradt feliratai lefordítva.

### Újdonságok (4.0.2)

**Letöltés (4.0.2):**
- Windows 11: [Aqulify-Setup-4.0.2.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v4.0.2/Aqulify-Setup-4.0.2.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v4.0.2/Aqulify-Setup-4.0.2.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-4.0.2-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v4.0.2/Aqulify-4.0.2-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v4.0.2/Aqulify-4.0.2-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-4.0.2.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v4.0.2/Aqulify-Linux-4.0.2.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v4.0.2/Aqulify-Linux-4.0.2.tar.gz.sha256))
- Fedora: [aqulify-4.0.2-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v4.0.2/aqulify-4.0.2-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_4.0.2-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v4.0.2/aqulify_4.0.2-1_amd64.deb) · Arch: [aqulify-4.0.2-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v4.0.2/aqulify-4.0.2-1-x86_64.pkg.tar.zst)
- Raspberry Pi 4 / 5 (Raspberry Pi OS, 64 bit): [aqulify_4.0.2-1.pi1_arm64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v4.0.2/aqulify_4.0.2-1.pi1_arm64.deb) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v4.0.2/aqulify_4.0.2-1.pi1_arm64.deb.sha256)) · útmutató: `docs/pi.md`
- Android-távirányító (Android 8+, változatlan): [Aqulify-Remote-1.6.0.apk](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.1.0/Aqulify-Remote-1.6.0.apk) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.1.0/Aqulify-Remote-1.6.0.apk.sha256))
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

- **Linux – nincs téves „két példány” figyelmeztetés bejelentkezés után:** a csomag globálisan engedélyezett felhasználói szolgáltatása (`aqulify.service`) eddig a bejelentkezőképernyő háttér-rendszerfelhasználóinál (`plasmalogin`, `gdm`, `sddm`) is elindította a motort, ami bejelentkezéskor 1–2 másodpercre foglalhatta a 47810-es portot, és a felhasználó példányát a 47811-es tartalékportra kényszerítette. A `[Unit]` szekcióba bekerült a `ConditionUser=!@system` feltétel, így a motor csak rendes felhasználóknál indul el.

### Újdonságok (4.0.1)

**Letöltés (4.0.1):**
- Windows 11: [Aqulify-Setup-4.0.1.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v4.0.1/Aqulify-Setup-4.0.1.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v4.0.1/Aqulify-Setup-4.0.1.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-4.0.1-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v4.0.1/Aqulify-4.0.1-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v4.0.1/Aqulify-4.0.1-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-4.0.1.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v4.0.1/Aqulify-Linux-4.0.1.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v4.0.1/Aqulify-Linux-4.0.1.tar.gz.sha256))
- Fedora: [aqulify-4.0.1-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v4.0.1/aqulify-4.0.1-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_4.0.1-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v4.0.1/aqulify_4.0.1-1_amd64.deb) · Arch: [aqulify-4.0.1-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v4.0.1/aqulify-4.0.1-1-x86_64.pkg.tar.zst)
- Raspberry Pi 4 / 5 (Raspberry Pi OS, 64 bit): [aqulify_4.0.1-1.pi1_arm64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v4.0.1/aqulify_4.0.1-1.pi1_arm64.deb) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v4.0.1/aqulify_4.0.1-1.pi1_arm64.deb.sha256)) · útmutató: `docs/pi.md`
- Android-távirányító (Android 8+, változatlan): [Aqulify-Remote-1.6.0.apk](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.1.0/Aqulify-Remote-1.6.0.apk) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.1.0/Aqulify-Remote-1.6.0.apk.sha256))
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

- **Linux – a böngésző hangja szünet után is azonnal szól:** Brave-ben (és más böngészőkben) a szüneteltetett videó folytatásakor tartósan elmaradhatott a hang, csak az oldal újratöltése segített. Oka: az Aqulify virtuális eszköze (`aqulify_sink`) üresjáratban felfüggesztette magát (`node.suspend-on-idle`), és a gyors szünet → folytatás után a PipeWire keverője aktív kapcsolat mellett is csak csendet adott tovább. A beállítás kikerült; biztonsági hálóként a motor észleli, ha futó forrás mellett csak üres (csendes) adat érkezik, és ilyenkor újraindítja a bemenetet.

- **Linux – a vízesés frekvenciaskálája megmarad:** más nézetből a Hangzás nézetbe visszatérve a frekvenciaskála nem tűnik el (a WebKitGTK eldobta a rejtett vászon tartalmát; a skála most minden méretezéskor újrarajzolódik).

### Újdonságok (4.0.0)

**Letöltés (4.0.0):**
- Windows 11: [Aqulify-Setup-4.0.0.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v4.0.0/Aqulify-Setup-4.0.0.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v4.0.0/Aqulify-Setup-4.0.0.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-4.0.0-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v4.0.0/Aqulify-4.0.0-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v4.0.0/Aqulify-4.0.0-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-4.0.0.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v4.0.0/Aqulify-Linux-4.0.0.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v4.0.0/Aqulify-Linux-4.0.0.tar.gz.sha256))
- Fedora: [aqulify-4.0.0-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v4.0.0/aqulify-4.0.0-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_4.0.0-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v4.0.0/aqulify_4.0.0-1_amd64.deb) · Arch: [aqulify-4.0.0-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v4.0.0/aqulify-4.0.0-1-x86_64.pkg.tar.zst)
- Raspberry Pi 4 / 5 (Raspberry Pi OS, 64 bit): [aqulify_4.0.0-1.pi1_arm64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v4.0.0/aqulify_4.0.0-1.pi1_arm64.deb) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v4.0.0/aqulify_4.0.0-1.pi1_arm64.deb.sha256)) · útmutató: `docs/pi.md`
- Android-távirányító (Android 8+, változatlan): [Aqulify-Remote-1.6.0.apk](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.1.0/Aqulify-Remote-1.6.0.apk) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.1.0/Aqulify-Remote-1.6.0.apk.sha256))
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

- **Új kezelőfelület:** bal oldali menü öt munkaterülettel (Hangzás, Zenetár, Most szól, Eszközök, Beállítások), Alt+1…Alt+5 gyorsbillentyűkkel. A DSP-modulok a Hangzás alatt egy listában vannak, soronként egy kattintásos BE/KI kapcsolóval. Nagyobb, hangsúlyosabb 3D vízesés, rendezett eszköztárak, legördülő sávválasztó az EQ sávszerkesztőjében (Windows, macOS, Linux).

- **Megjelenés ízlés szerint:** 10 téma (új: Obsidian Reference), szálcsiszolt fém vagy sima modern gombok a Beállítások → Általános → Megjelenés alatt. Új Most szól nézet nagy borítóval, a borító színeiből elmosott háttérrel. Minden felirat 23 nyelven, héberül jobbról balra.

- **Windows „Minden hang” – választható kábel-mintavétel és folyamatos hang:** a virtuális kábel mintavétele választható (44,1–192 kHz); az ilyen mintavételű zene átalakítás nélkül jut a DAC-ra. A hang akkor is folyamatos, ha a DAC-ot közben más program (például a böngésző) is használja.

- **Linux és Raspberry Pi – rögzített mintavétel:** felmintavételezéskor a lejátszó a választott motorral alakít a rögzített mintavételre, így a hangerő ugyanaz, mint a többi módban.

### Újdonságok (3.1.0)

**Letöltés (3.1.0):**
- Windows 11: [Aqulify-Setup-3.1.0.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.1.0/Aqulify-Setup-3.1.0.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.1.0/Aqulify-Setup-3.1.0.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-3.1.0-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.1.0/Aqulify-3.1.0-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.1.0/Aqulify-3.1.0-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-3.1.0.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.1.0/Aqulify-Linux-3.1.0.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.1.0/Aqulify-Linux-3.1.0.tar.gz.sha256))
- Fedora: [aqulify-3.1.0-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.1.0/aqulify-3.1.0-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_3.1.0-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.1.0/aqulify_3.1.0-1_amd64.deb) · Arch: [aqulify-3.1.0-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.1.0/aqulify-3.1.0-1-x86_64.pkg.tar.zst)
- Raspberry Pi 4 / 5 (Raspberry Pi OS, 64 bit): [aqulify_3.1.0-1.pi1_arm64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.1.0/aqulify_3.1.0-1.pi1_arm64.deb) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.1.0/aqulify_3.1.0-1.pi1_arm64.deb.sha256)) · útmutató: `docs/pi.md`
- Android-távirányító (Android 8+, változatlan): [Aqulify-Remote-1.5.4.apk](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.0/Aqulify-Remote-1.5.4.apk) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.0/Aqulify-Remote-1.5.4.apk.sha256))
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

- **Konvolver – pontos szint minden mintavételen:** ha a lejátszás magasabb mintavételen fut, mint az IR-fájl (például felmintavételezéskor), az impulzusválasz a mintavétel-átalakítás után is pontosan a fájl szerinti szinten szól, kikapcsolt automatikus előerősítés mellett is (Windows, macOS, Linux, Raspberry Pi).

### Újdonságok (3.0.9)

**Letöltés (3.0.9):**
- Windows 11: [Aqulify-Setup-3.0.9.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.9/Aqulify-Setup-3.0.9.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.9/Aqulify-Setup-3.0.9.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-3.0.9-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.9/Aqulify-3.0.9-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.9/Aqulify-3.0.9-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-3.0.9.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.9/Aqulify-Linux-3.0.9.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.9/Aqulify-Linux-3.0.9.tar.gz.sha256))
- Fedora: [aqulify-3.0.9-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.9/aqulify-3.0.9-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_3.0.9-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.9/aqulify_3.0.9-1_amd64.deb) · Arch: [aqulify-3.0.9-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.9/aqulify-3.0.9-1-x86_64.pkg.tar.zst)
- Raspberry Pi 4 / 5 (Raspberry Pi OS, 64 bit): [aqulify_3.0.9-1.pi1_arm64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.9/aqulify_3.0.9-1.pi1_arm64.deb) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.9/aqulify_3.0.9-1.pi1_arm64.deb.sha256)) · útmutató: `docs/pi.md`
- Android-távirányító (Android 8+, változatlan): [Aqulify-Remote-1.5.4.apk](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.0/Aqulify-Remote-1.5.4.apk) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.0/Aqulify-Remote-1.5.4.apk.sha256))
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

- **Zenei mappák – a törölt mappa törölve marad:** a kuka és a kézi hozzáadás azonnal elmenti a listát (mint a tallózás); eddig a futó bejárás frissítése visszaírta a törölt mappát. Ha minden mappát törölsz, az üres lista üres marad: az alapértelmezett Zene mappa csak akkor kerül be, ha még soha nem volt mentett lista (Windows, macOS, Linux, Raspberry Pi).

### Újdonságok (3.0.8)

**Letöltés (3.0.8):**
- Windows 11: [Aqulify-Setup-3.0.8.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.8/Aqulify-Setup-3.0.8.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.8/Aqulify-Setup-3.0.8.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-3.0.8-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.8/Aqulify-3.0.8-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.8/Aqulify-3.0.8-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-3.0.8.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.8/Aqulify-Linux-3.0.8.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.8/Aqulify-Linux-3.0.8.tar.gz.sha256))
- Fedora: [aqulify-3.0.8-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.8/aqulify-3.0.8-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_3.0.8-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.8/aqulify_3.0.8-1_amd64.deb) · Arch: [aqulify-3.0.8-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.8/aqulify-3.0.8-1-x86_64.pkg.tar.zst)
- Raspberry Pi 4 / 5 (Raspberry Pi OS, 64 bit): [aqulify_3.0.8-1.pi1_arm64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.8/aqulify_3.0.8-1.pi1_arm64.deb) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.8/aqulify_3.0.8-1.pi1_arm64.deb.sha256)) · útmutató: `docs/pi.md`
- Android-távirányító (Android 8+, változatlan): [Aqulify-Remote-1.5.4.apk](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.0/Aqulify-Remote-1.5.4.apk) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.0/Aqulify-Remote-1.5.4.apk.sha256))
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

- **Konvolver – automatikus előerősítés IR-fájlnál is:** ha a betöltött IR-fájl bármely frekvencián 0 dB fölé emel, az Aqulify magától annyival halkít (a frekvenciamenet csúcsa alapján, true stereo IR-nél a két út összegével), így teljes hangerőn sem vezérlődik túl a hang. Az eddigi szint- és energia-igazítás megmaradt; hangosabb semmi nem lesz, a kiemelő IR-ek a kiemelés mértékével halkabbak.

### Újdonságok (3.0.7)

**Letöltés (3.0.7):**
- Windows 11: [Aqulify-Setup-3.0.7.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.7/Aqulify-Setup-3.0.7.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.7/Aqulify-Setup-3.0.7.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-3.0.7-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.7/Aqulify-3.0.7-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.7/Aqulify-3.0.7-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-3.0.7.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.7/Aqulify-Linux-3.0.7.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.7/Aqulify-Linux-3.0.7.tar.gz.sha256))
- Fedora: [aqulify-3.0.7-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.7/aqulify-3.0.7-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_3.0.7-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.7/aqulify_3.0.7-1_amd64.deb) · Arch: [aqulify-3.0.7-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.7/aqulify-3.0.7-1-x86_64.pkg.tar.zst)
- Raspberry Pi 4 / 5 (Raspberry Pi OS, 64 bit): [aqulify_3.0.7-1.pi1_arm64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.7/aqulify_3.0.7-1.pi1_arm64.deb) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.7/aqulify_3.0.7-1.pi1_arm64.deb.sha256)) · útmutató: `docs/pi.md`
- Android-távirányító (Android 8+, változatlan): [Aqulify-Remote-1.5.4.apk](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.0/Aqulify-Remote-1.5.4.apk) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.0/Aqulify-Remote-1.5.4.apk.sha256))
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

- **Windows „Minden hang” – a streaming zene (pl. TIDAL) átalakítás nélkül, 44,1 kHz-en érkezik:** a virtuális kábel (VB-Cable) mindkét oldalát az Aqulify 44,1 kHz-re állítja (kilépéskor visszaállítja), így a Windows már nem alakítja 48 kHz-re a zenét a felmintavételezés előtt; 96 kHz-es DAC-on 44,1 → 88,2 kHz (szinkron ×2) szól. Kizárólagos módban szóló lejátszót (TIDAL Exclusive Mode a kábelen) automatikusan követ a kábel rögzítő oldaláról, számváltáskor nem nyitja újra a DAC-ot, és a beépített lejátszó szüneteltetett száma már nem kapcsolja ki a hidat.
- **Windows – kimeneti eszköz (DAC) választó:** az Eszköz panelen kiválasztható, melyik DAC-ra szóljon a beépített lejátszó és a „Minden hang” (a virtuális kábelek nélkül); a választás megmarad, és ha az eszköz nincs csatlakoztatva, az alapértelmezettre esik vissza.
- **Átláthatóbb felmintavételezés:** a Mintavételezés fül két részre vált – *a kimeneten* (DAC felé) és *feldolgozáshoz* (DSP, pl. EQ Decramp) –, a tetején egy sor mutatja a hang útját (pl. „forrás 44,1 kHz → DSP 88,2 kHz → DAC 88,2 kHz · szinkron ×2”). A „Szinkron: a DAC legnagyobb azonos családú rátája” az ajánlott szabály (új telepítésnél ez az alapérték), nem egész arányú átalakításnál figyelmeztetés jelenik meg; a meglévő beállítások nem változnak.
- **Most szól – helyes kijelzés külső lejátszónál:** a szüneteltetett vagy véget ért helyi szám már nem takarja el a közben szóló külső lejátszót (pl. TIDAL), a gombok is azt vezérlik; Windowson számváltáskor a késve frissülő borító is megjelenik.

### Újdonságok (3.0.6)

**Letöltés (3.0.6):**
- Windows 11: [Aqulify-Setup-3.0.6.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.6/Aqulify-Setup-3.0.6.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.6/Aqulify-Setup-3.0.6.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-3.0.6-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.6/Aqulify-3.0.6-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.6/Aqulify-3.0.6-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-3.0.6.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.6/Aqulify-Linux-3.0.6.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.6/Aqulify-Linux-3.0.6.tar.gz.sha256))
- Fedora: [aqulify-3.0.6-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.6/aqulify-3.0.6-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_3.0.6-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.6/aqulify_3.0.6-1_amd64.deb) · Arch: [aqulify-3.0.6-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.6/aqulify-3.0.6-1-x86_64.pkg.tar.zst)
- Raspberry Pi 4 / 5 (Raspberry Pi OS, 64 bit): [aqulify_3.0.6-1.pi1_arm64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.6/aqulify_3.0.6-1.pi1_arm64.deb) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.6/aqulify_3.0.6-1.pi1_arm64.deb.sha256)) · útmutató: `docs/pi.md`
- Android-távirányító (Android 8+, változatlan): [Aqulify-Remote-1.5.4.apk](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.0/Aqulify-Remote-1.5.4.apk) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.0/Aqulify-Remote-1.5.4.apk.sha256))
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

- **Linux PipeWire – stabil felmintavételezés (`44,1 → 96 kHz`), drift-szabályzás és ALSA kizárólagos szinkron:** megszűnt a széteső, lassuló és pattogó hang, amikor a hangkimenet mintavétele nincs fixre rögzítve, de a felmintavételezési szabály magasabb (pl. `96 kHz`) célrátát kér; a `libsoxr` (Referencia 32 bit / 99,7% is) és az Aqulify FFT-DD nagy blokklökései többé nem dobnak el kereteket és nem okoznak alulcsordulást, a finom órajel-kompenzátor átmenete kattanásmentes, a `node.latency` külön-külön a bemeneti és kimeneti mintavételhez igazodik, és a kizárólagos ALSA mód nyitása/zárása szinkronban tartja a PipeWire élő felmintavételező szálát.
- **Külső lejátszók automatikus szüneteltetése helyi zene indításakor (Linux, Windows, macOS):** a beépített lejátszó helyi fájl, folyam vagy szüneteltetett szám elindítása előtt automatikusan szünetelteti az éppen szóló külső médialejátszókat (Linuxon MPRIS, Windowson SMTC, macOS-en MediaRemote útján) és megszakítja a folyamatban lévő internetrádió-csatlakozást, így két zene nem szólhat egymásra; hibás fájl megnyitása vagy a már szüneteltetett külső lejátszók érintetlenek maradnak.

### Újdonságok (3.0.5)

**Letöltés (3.0.5):**
- Windows 11: [Aqulify-Setup-3.0.5.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.5/Aqulify-Setup-3.0.5.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.5/Aqulify-Setup-3.0.5.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-3.0.5-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.5/Aqulify-3.0.5-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.5/Aqulify-3.0.5-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-3.0.5.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.5/Aqulify-Linux-3.0.5.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.5/Aqulify-Linux-3.0.5.tar.gz.sha256))
- Fedora: [aqulify-3.0.5-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.5/aqulify-3.0.5-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_3.0.5-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.5/aqulify_3.0.5-1_amd64.deb) · Arch: [aqulify-3.0.5-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.5/aqulify-3.0.5-1-x86_64.pkg.tar.zst)
- Raspberry Pi 4 / 5 (Raspberry Pi OS, 64 bit): [aqulify_3.0.5-1.pi1_arm64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.5/aqulify_3.0.5-1.pi1_arm64.deb) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.5/aqulify_3.0.5-1.pi1_arm64.deb.sha256)) · útmutató: `docs/pi.md`
- Android-távirányító (Android 8+, változatlan): [Aqulify-Remote-1.5.4.apk](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.0/Aqulify-Remote-1.5.4.apk) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.0/Aqulify-Remote-1.5.4.apk.sha256))
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

- **Helyi lejátszó és mappaindexelés (macOS, Windows, Linux):** macOS-en is natív mappaválasztó (`NSOpenPanel`) és teljes rendszerszintű mappajogosultság-leírás (`Documents`, `Desktop`, `Downloads`, külső és hálózati kötetek) gondoskodik a hozzáférésről; a könyvtárbejárás kivételbiztos lett, csendes 0 találat helyett egyértelmű hibajelzést ad (hozzáférés megtagadva / nem található / kihagyott almappák) és a mappaböngésző sem ragad be; támogatottak a `~` és `file:///` útvonalak, a szimbolikus linkek ciklusvédelemmel, a bejárás végén pedig automatikusan frissül a zenetár.
- **Helyi AAC-lejátszás (`.m4a` és `.aac`):** a beépített lejátszó a meglévő FAAD2 dekóderrel immár az AAC kódolású `.m4a` (ISO MP4 és QuickTime `wave` konténer, sávszétválasztással és hézagmentes vágással) és ADTS `.aac` fájlokat is indexeli és lejátssza címkékkel, borítóképpel és pontos tekeréssel.
- **Szobakorrekció (kísérleti) – első valódi mérés utáni javítások:** mikrofonváltáskor megmarad a betöltött kalibrációs fájl (ha az új eszközhöz nincs mentett), a nem elérhető mikrofonnál figyelmeztetés jelenik meg, a használt kalibráció látszik a 3–4. lépésben és a mentett JSON-ban; csak vágó sávoknál 0 dB marad az előerősítés tartalék nélkül, az A/B kapcsolónál megjelenik a középtartományi hangerő-eltérés tájékoztatója, és a visszajelzés mind a 23 nyelven a beépített hibajelentő gombra mutat.
- **Linux PipeWire 1.0.x – natív suspend-on-idle és `SPA_NODE_COMMAND_Suspend` kimenetváltáskor:** különböző mintavételű hangkártyák (pl. 44,1 kHz → fix 48 kHz USB DAC) közötti váltáskor az `aqulify_sink` csomópont natív felfüggesztéssel azonnal törli a régi formátumot és átáll az új kimenet mintavételére, a későbbi rátaváltások blokkolása nélkül.

### Újdonságok (3.0.4)

**Letöltés (3.0.4):**
- Windows 11: [Aqulify-Setup-3.0.4.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.4/Aqulify-Setup-3.0.4.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.4/Aqulify-Setup-3.0.4.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-3.0.4-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.4/Aqulify-3.0.4-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.4/Aqulify-3.0.4-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-3.0.4.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.4/Aqulify-Linux-3.0.4.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.4/Aqulify-Linux-3.0.4.tar.gz.sha256))
- Fedora: [aqulify-3.0.4-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.4/aqulify-3.0.4-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_3.0.4-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.4/aqulify_3.0.4-1_amd64.deb) · Arch: [aqulify-3.0.4-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.4/aqulify-3.0.4-1-x86_64.pkg.tar.zst)
- Raspberry Pi 4 / 5 (Raspberry Pi OS, 64 bit): [aqulify_3.0.4-1.pi1_arm64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.4/aqulify_3.0.4-1.pi1_arm64.deb) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.4/aqulify_3.0.4-1.pi1_arm64.deb.sha256)) · útmutató: `docs/pi.md`
- Android-távirányító (Android 8+, változatlan): [Aqulify-Remote-1.5.4.apk](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.0/Aqulify-Remote-1.5.4.apk) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.0/Aqulify-Remote-1.5.4.apk.sha256))
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

- **Raspberry Pi és Linux – teljes működés `pactl` / `pipewire-pulse` nélkül is:** a motor natív PipeWire regiszterből (`pw_node_events::info` és `SPA_PARAM_EnumFormat`) olvassa a fizikai hangkártyák listáját, a kártyaszámot (`/proc/asound/cardN/stream0`), a csomópont engedélyezett mintavételeit és a nem-USB (I2S HAT / alaplapi HDA / fix rátás) eszközök támogatott rátáit; a kimenetváltás közvetlenül PipeWire-en, az alapértelmezett kimenet és a hangerő/némítás pedig `wpctl` tartalékkal is működik (a Debian/Pi csomag ajánlja a `wireplumber` csomagot). Fej nélküli Raspberry Pi-n 48 kHz-es USB DAC-kal a felmintavételezés immár pontosan „szűrő a DAC rátáján” (`filter_only`) módra áll felesleges 88,2 kHz-es átalakítás nélkül.
- **Linux PipeWire – hibátlan rátaváltás kimenetváltás és újracsatlakozás után:** amikor a kimeneti stream új hangkártyára épül újra, a virtuális bemenet (`aqulify_sink`) formátuma is azonnal újratárgyalódik (`pw_stream_update_params`), így különböző mintavételű DAC-ok közötti váltáskor sem ragad a régi rátán és nem lép fel szakadozás.

### Újdonságok (3.0.3)

**Letöltés (3.0.3):**
- Windows 11: [Aqulify-Setup-3.0.3.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.3/Aqulify-Setup-3.0.3.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.3/Aqulify-Setup-3.0.3.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-3.0.3-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.3/Aqulify-3.0.3-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.3/Aqulify-3.0.3-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-3.0.3.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.3/Aqulify-Linux-3.0.3.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.3/Aqulify-Linux-3.0.3.tar.gz.sha256))
- Fedora: [aqulify-3.0.3-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.3/aqulify-3.0.3-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_3.0.3-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.3/aqulify_3.0.3-1_amd64.deb) · Arch: [aqulify-3.0.3-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.3/aqulify-3.0.3-1-x86_64.pkg.tar.zst)
- Raspberry Pi 4 / 5 (Raspberry Pi OS, 64 bit): [aqulify_3.0.3-1.pi1_arm64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.3/aqulify_3.0.3-1.pi1_arm64.deb) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.3/aqulify_3.0.3-1.pi1_arm64.deb.sha256)) · útmutató: `docs/pi.md`
- Android-távirányító (Android 8+, változatlan): [Aqulify-Remote-1.5.4.apk](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.0/Aqulify-Remote-1.5.4.apk) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.0/Aqulify-Remote-1.5.4.apk.sha256))
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

- **Linux PipeWire – rendszerhang saját motoros felmintavételezése:** a bemeneti (`aqulify_sink`) és a kimeneti (`aqulify_sink_output`) hangfolyam két független PipeWire órajel-szigetre került (a bemenet a `Dummy-Driver` csoportjában a forrás natív mintavételén marad, a kimenet a célmintavételen fut). Megszűnt a félsebességű, egy oktávval mélyebb lejátszás, működik a futás közbeni élő kimenetváltás (pl. beépített hangszóró és USB DAC között), és hiányzó `Dummy-Driver` vagy eltérő mintavétel esetén az őrző tisztán visszalép közvetlen módba.
- **Linux PipeWire – valós hardveres mintavétel-figyelés és őszinte visszajelzés:** natív PipeWire `pw_node` figyelő olvassa a cél hangkártya tényleges mintavételét (az alaplapi hangszóróknál is), így ha az eszköz nem támogatja a kért mintavételt, a felület pontosan a közvetlen módra való visszalépést jelzi kettős átalakítás nélkül.
- **Linux és Raspberry Pi – csendes ébren tartás és stabil mintavétel-követés:** forrást követő módban a hangkártya ébren tartása csendesen szünetel a beépített lejátszó, az aktív felmintavételezés és a külső hangfolyamok idején (biztonsági felső határral), így megszűnt a 48 ↔ 96 kHz rángatás és a számváltáskori naplózaj.

### Újdonságok (3.0.2)

**Letöltés (3.0.2):**
- Windows 11: [Aqulify-Setup-3.0.2.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.2/Aqulify-Setup-3.0.2.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.2/Aqulify-Setup-3.0.2.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-3.0.2-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.2/Aqulify-3.0.2-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.2/Aqulify-3.0.2-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-3.0.2.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.2/Aqulify-Linux-3.0.2.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.2/Aqulify-Linux-3.0.2.tar.gz.sha256))
- Fedora: [aqulify-3.0.2-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.2/aqulify-3.0.2-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_3.0.2-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.2/aqulify_3.0.2-1_amd64.deb) · Arch: [aqulify-3.0.2-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.2/aqulify-3.0.2-1-x86_64.pkg.tar.zst)
- Raspberry Pi 4 / 5 (Raspberry Pi OS, 64 bit): [aqulify_3.0.2-1.pi1_arm64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.2/aqulify_3.0.2-1.pi1_arm64.deb) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.2/aqulify_3.0.2-1.pi1_arm64.deb.sha256)) · útmutató: `docs/pi.md`
- Android-távirányító (Android 8+, változatlan): [Aqulify-Remote-1.5.4.apk](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.0/Aqulify-Remote-1.5.4.apk) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.0/Aqulify-Remote-1.5.4.apk.sha256))
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

A 3.0.2 tartalmazza a 3.0.1 minden Linux / Raspberry Pi PipeWire- és USB DAC-javítását (a 3.0.1-ből a Fedora/Arch csomagolási teszt hibája miatt nem készült bináris kiadás), valamint:

- **Felmintavételezés (`libsoxr` záró sáv korlát):** extrém szűk átmeneti sávnál (`passbandEnd > 0.9985`) vagy érvénytelen paraméterpárnál megszüntettük a `std::clamp` tartomány-inverzióját (`_GLIBCXX_ASSERTIONS` alatti leállást Fedora / Arch rendszereken), és bővítettük az egységteszteket (`0.999` / `0.9995`).

### Újdonságok (3.0.1)

**Letöltés (3.0.1):**
- Windows 11: [Aqulify-Setup-3.0.1.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.1/Aqulify-Setup-3.0.1.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.1/Aqulify-Setup-3.0.1.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-3.0.1-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.1/Aqulify-3.0.1-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.1/Aqulify-3.0.1-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-3.0.1.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.1/Aqulify-Linux-3.0.1.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.1/Aqulify-Linux-3.0.1.tar.gz.sha256))
- Fedora: [aqulify-3.0.1-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.1/aqulify-3.0.1-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_3.0.1-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.1/aqulify_3.0.1-1_amd64.deb) · Arch: [aqulify-3.0.1-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.1/aqulify-3.0.1-1-x86_64.pkg.tar.zst)
- Raspberry Pi 4 / 5 (Raspberry Pi OS, 64 bit): [aqulify_3.0.1-1.pi1_arm64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.1/aqulify_3.0.1-1.pi1_arm64.deb) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.1/aqulify_3.0.1-1.pi1_arm64.deb.sha256)) · útmutató: `docs/pi.md`
- Android-távirányító (Android 8+, változatlan): [Aqulify-Remote-1.5.4.apk](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.0/Aqulify-Remote-1.5.4.apk) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.0/Aqulify-Remote-1.5.4.apk.sha256))
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

- **Linux és Raspberry Pi, PipeWire stabilitás:** javítottuk azt az összeomlást (SIGSEGV), amely a „Hangkártya ébren tartása” (`keepAwake`) és a rendszerhang-felmintavételezés („Minden hang”) együttes bekapcsolásakor vagy a felmintavételező szűrőinek módosításakor fordulhatott elő; a kimeneti stream leállítása és cseréje mostantól szálbiztosan megvárja a valós idejű szál végét.
- **Automatikus visszacsatlakozás valódi hangkártyára (Linux / Raspberry Pi):** ha a PipeWire kimeneti stream hibára fut (például újraindulás vagy DAC-váltás után), a motor a rendszer prioritása (`priority.session`) alapján automatikusan a valódi hangkártyára csatlakozik vissza, és kiszűri az álkimeneteket (`auto_null` / `Dummy Output`).
- **Kizárólagos ALSA és megosztott PipeWire mód közötti váltás:** ha a beépített lejátszó kizárólagos ALSA módból megosztott PipeWire módra vált (például 48 kHz-es USB DAC-on 96 kHz-es szám indításakor), a váltás megvárja, míg a PipeWire visszaveszi az eszközt – nem marad néma a DAC, és megszűntek a kizárólagos lejátszás közbeni téves őrszem-riasztások.
- **Felmintavételezés (`libsoxr` záró sáv és 48 kHz-es DAC-ok):** felmintavételezésnél a `libsoxr` záró sáv (`stopband`) értéke automatikusan a könyvtár által támogatott tartományban marad (szélsőséges csúszkaértéknél sem esik vissza hibával), valamint pontosabb lett a legfeljebb 48 kHz-es USB DAC-ok mintavételeinek felismerése.

### Újdonságok (3.0.0)

**Letöltés (3.0.0):**
- Windows 11: [Aqulify-Setup-3.0.0.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.0/Aqulify-Setup-3.0.0.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.0/Aqulify-Setup-3.0.0.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-3.0.0-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.0/Aqulify-3.0.0-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.0/Aqulify-3.0.0-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-3.0.0.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.0/Aqulify-Linux-3.0.0.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.0/Aqulify-Linux-3.0.0.tar.gz.sha256))
- Fedora: [aqulify-3.0.0-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.0/aqulify-3.0.0-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_3.0.0-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.0/aqulify_3.0.0-1_amd64.deb) · Arch: [aqulify-3.0.0-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.0/aqulify-3.0.0-1-x86_64.pkg.tar.zst)
- Raspberry Pi 4 / 5 (Raspberry Pi OS, 64 bit): [aqulify_3.0.0-1.pi1_arm64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.0/aqulify_3.0.0-1.pi1_arm64.deb) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.0/aqulify_3.0.0-1.pi1_arm64.deb.sha256)) · útmutató: `docs/pi.md`
- Android-távirányító (Android 8+): [Aqulify-Remote-1.5.4.apk](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.0/Aqulify-Remote-1.5.4.apk) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v3.0.0/Aqulify-Remote-1.5.4.apk.sha256))
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

Az Aqulify 3.0 a 2.x sorozat érett, stabil lezárása: a funkciókészlet nem bővült, a kiadás a 2.x alatt elkészült lejátszó, felmintavételező, távvezérlő és mérőrész csiszolását és javítását hozza.

- **Szobakorrekció (kísérleti) – mérés csiszolása:** a mérés eleji kattanást és a mikrofon DC-eltolását a kiértékelés kiszűri (eddig téves hibát adhatott); a több mérési pontot a motor teljesítményben átlagolja, a rossz pont törölhető; a célcsúszkák és a simítás a motorban számolják újra a korrekciót; alkalmazáskor a korrekció beállítja az előerősítést (az összegzett EQ-csúcs és a tartalék alapján), az A/B és a Visszavonás ezt is visszaállítja.
- **Korrekciós határok:** teljes erejű korrekció 500 Hz alatt, fölötte csak széles (Q ≤ 1) és kis (±2,5 dB) sáv; a hangszóró alsó határa (−6 dB pont) alatt nincs emelés; mély, keskeny kioltást nem tölt fel (jelzi); az összegzett emelés legfeljebb +3 dB; változó simítás (1/24 oktáv mélyen, 1/3 oktáv magasan). A „Csatornaillesztés” cél kikerült.
- **Csatornánkénti korrekció:** két csatornás mérésnél a bal és a jobb hangfal külön sávkészletet kap (alapból „Csatornánként”, választható „Közös”); mindkét csatorna a saját 300 Hz–3 kHz-es átlagához igazodik, a szintkülönbséget a felület csak kiírja; az előerősítés közös. Egycsatornás alkalmazásnál a felület és a motor állapota egyezik, a másik csatorna megtartja a korábbi sávokat.
- **Mérőmikrofon:** a kalibrációs fájl olvasása robusztusabb (`Sens Factor`, UTF-8 BOM, számokat tartalmazó fejléc, harmadik fázisoszlop, rendezetlen / ismétlődő sorok), a 0° / 90° fájl felismerése pontos; a szintpróba jelzi az automatikus erősítést (AGC); Windowson a felvevő 48 kHz-et kér automatikus átalakítással.
- **Felmintavételezés (beépített lejátszó), szűrő a DAC rátáján:** ha a DAC a forrásnál nagyobb mintavételt nem tud, a lejátszó a választott szűrővel 2×-re, majd átlátszó lépéssel vissza alakít (állapot: „szűrő a DAC rátáján”); kikapcsolt felmintavételezéssel a lejátszás bit-perfect marad. Ha a DAC a célrátát nem tudja, a felirat jelzi, hogy az EQ belső túlmintavételezése (Decramp) ettől függetlenül működik.
- **Telefonos távirányító 1.5.4:** a felmintavételezés kijelzése az új „szűrő a DAC rátáján” állapotot is mutatja.

### Újdonságok (2.9.9)

**Letöltés (2.9.9):**
- Windows 11: [Aqulify-Setup-2.9.9.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.9/Aqulify-Setup-2.9.9.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.9/Aqulify-Setup-2.9.9.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-2.9.9-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.9/Aqulify-2.9.9-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.9/Aqulify-2.9.9-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-2.9.9.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.9/Aqulify-Linux-2.9.9.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.9/Aqulify-Linux-2.9.9.tar.gz.sha256))
- Fedora: [aqulify-2.9.9-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.9/aqulify-2.9.9-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_2.9.9-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.9/aqulify_2.9.9-1_amd64.deb) · Arch: [aqulify-2.9.9-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.9/aqulify-2.9.9-1-x86_64.pkg.tar.zst)
- Raspberry Pi 4 / 5 (Raspberry Pi OS, 64 bit): [aqulify_2.9.9-1.pi1_arm64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.9/aqulify_2.9.9-1.pi1_arm64.deb) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.9/aqulify_2.9.9-1.pi1_arm64.deb.sha256)) · útmutató: `docs/pi.md`
- Android-távirányító (Android 8+): [Aqulify-Remote-1.5.3.apk](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.9/Aqulify-Remote-1.5.3.apk) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.9/Aqulify-Remote-1.5.3.apk.sha256))
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

- **Raspberry Pi, bejelentkezés nélküli futás:** a Pi-csomag telepítéskor bekapcsolja a lingeringet (`loginctl enable-linger`) a telepítő felhasználónak (`SUDO_USER`, különben az 1000-es azonosítójú felhasználónak), ha ki volt kapcsolva; eltávolításkor csak ezt vonja vissza. Eddig képernyő nélküli Pi-n a systemd az utolsó SSH-munkamenet bezárásakor leállította az `aqulify.service` felhasználói szolgáltatást, és a Pi a következő bejelentkezésig elérhetetlen volt. Ha a lingering ki van kapcsolva, a motor fej nélküli módban figyelmeztet a naplóban.
- **`aqulify-tune` (Raspberry Pi / Linux):** a Wi-Fi-csatolókon kikapcsolja az energiatakarékosságot (`iw … set power_save off`, NetworkManagerben `wifi.powersave = 2`), mert bekapcsolva elnyelheti a hálózati felderítés (UPnP / DLNA, mDNS) csomagjait; a `disable` visszaállítja az eredetit. Továbbra is választható, alapból ki.
- **Windows, „Minden hang” (rendszerhang-híd):** indításkori visszaállításnál a motor DSP-lánca is megkapja a mentett beállításokat (eddig az első módosításig átlátszóan szólt); a hangerő-kezelés a híd alatt a valódi kimeneti eszközt nézi a `CABLE In 16ch` helyett; a naplóban megjelennek a kimeneti eszköz gyártói hangfeldolgozói (APO), amelyeket a kizárólagos mód megkerül. Új paritásteszt (`test_hid_paritas`).
- **Telefonos távirányító 1.5.3:** a Kimenetek fülön a UPnP / DLNA lejátszó be- és kikapcsolható, a név, a fix hangerő és az engedélyezett címek állíthatók, az állapot (cím, utolsó vezérlő, hiba) látszik. Képernyő nélküli Pi-n eddig nem lehetett bekapcsolni.

### Újdonságok (2.9.8)

**Letöltés (2.9.8):**
- Windows 11: [Aqulify-Setup-2.9.8.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.8/Aqulify-Setup-2.9.8.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.8/Aqulify-Setup-2.9.8.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-2.9.8-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.8/Aqulify-2.9.8-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.8/Aqulify-2.9.8-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-2.9.8.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.8/Aqulify-Linux-2.9.8.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.8/Aqulify-Linux-2.9.8.tar.gz.sha256))
- Fedora: [aqulify-2.9.8-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.8/aqulify-2.9.8-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_2.9.8-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.8/aqulify_2.9.8-1_amd64.deb) · Arch: [aqulify-2.9.8-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.8/aqulify-2.9.8-1-x86_64.pkg.tar.zst)
- Raspberry Pi 4 / 5 (Raspberry Pi OS, 64 bit): [aqulify_2.9.8-1.pi1_arm64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.8/aqulify_2.9.8-1.pi1_arm64.deb) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.8/aqulify_2.9.8-1.pi1_arm64.deb.sha256)) · útmutató: `docs/pi.md`
- Android-távirányító (Android 8+): [Aqulify-Remote-1.5.2.apk](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.8/Aqulify-Remote-1.5.2.apk) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.8/Aqulify-Remote-1.5.2.apk.sha256))
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

- **Frissítési ablak:** a saját verzió (frissítés után: a legutóbb látott verzió) óta megjelent összes kiadás pontjait mutatja, verziónként csoportosítva, a legújabb elöl; 10 pont fölött verziónként az első pontot és a többi számát. Eddig csak a legutolsó kiadás pontjai látszottak.
- **FFT-DD kijelzése:** a rendszerhang-felmintavételezés állapota (Windows, Linux, macOS) a 106 bites FFT-DD motornál „Aqulify FFT-DD”-t ír. Eddig „Aqulify FFT64”-et írt, bár a motor FFT-DD-vel futott (a napló helyesen írta).
- **Hibajelentés (Linux, Raspberry Pi):** a motor-szakaszban a fő kimenet céleszköze (`output_target`), a kimeneti stream állapota (`output_state`) és a legutóbbi nem néma bejövő rendszerhang kora (`input_signal_age_ms`), hogy a „nincs hang” jelentésekből látsszon, hol akad el a hang.
- **Telefonos távirányító 1.5.2:** a lejátszó a rendszerhang felmintavételezését is helyesen mutatja (eddig „nincs felmintavételezés” villogott), a Kimenetek fül gombjai egyforma rácsban, a felület a téma színeit használja (lila maradványok nélkül).
- A 2.9.7 változásnaplója közérthetőbb, előnyközpontú megfogalmazást kapott 23 nyelven.

### Újdonságok (2.9.7)

**Letöltés (2.9.7):**
- Windows 11: [Aqulify-Setup-2.9.7.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.7/Aqulify-Setup-2.9.7.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.7/Aqulify-Setup-2.9.7.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-2.9.7-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.7/Aqulify-2.9.7-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.7/Aqulify-2.9.7-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-2.9.7.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.7/Aqulify-Linux-2.9.7.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.7/Aqulify-Linux-2.9.7.tar.gz.sha256))
- Fedora: [aqulify-2.9.7-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.7/aqulify-2.9.7-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_2.9.7-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.7/aqulify_2.9.7-1_amd64.deb) · Arch: [aqulify-2.9.7-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.7/aqulify-2.9.7-1-x86_64.pkg.tar.zst)
- Raspberry Pi 4 / 5 (Raspberry Pi OS, 64 bit): [aqulify_2.9.7-1.pi1_arm64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.7/aqulify_2.9.7-1.pi1_arm64.deb) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.7/aqulify_2.9.7-1.pi1_arm64.deb.sha256)) · útmutató: `docs/pi.md`
- Android-távirányító (Android 8+, változatlan): [Aqulify-Remote-1.5.1.apk](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.2/Aqulify-Remote-1.5.1.apk) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.2/Aqulify-Remote-1.5.1.apk.sha256))
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

- **Windows, rendszerhang felmintavételezése:** a DSP-lánc (EQ, limiter és a többi modul) eddig kétszer futott le: egyszer a virtuális kábelen (Equalizer APO plugin), egyszer a felmintavételező hídban. Mostantól a híd alatt csak a motorban fut, a kábelen a plugin változatlanul átengedi a hangot.
- A felület a híd alatt a helyes forrást mutatja („System audio bridge”, élő DSP) a „Készenlét” / „csak analízis” helyett.
- **Foglalt kimeneti eszköz:** ha egy másik program kizárólagosan használja a DAC-ot / hangkártyát, a rendszerhang addig felmintavételezés nélkül, normál módon szól (eddig a híd megosztott módba esett vissza, ahol a DSP kétszer futott, vagy a hang a kábelben maradt), a Mintavételezés lap ezt ki is írja, és a felszabadulás után a híd 10 másodpercen belül magától elindul.
- **Beállítások szinkronja:** ha a hangkimenet / felmintavételezés beállítását a telefonról vagy egy másik ablakból módosítod, a gépen nyitott felület is azonnal az új értéket mutatja. Eddig a régit mutatta, és a következő ottani módosítás visszaírhatta.

### Újdonságok (2.9.6)

**Letöltés (2.9.6):**
- Windows 11: [Aqulify-Setup-2.9.6.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.6/Aqulify-Setup-2.9.6.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.6/Aqulify-Setup-2.9.6.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-2.9.6-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.6/Aqulify-2.9.6-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.6/Aqulify-2.9.6-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-2.9.6.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.6/Aqulify-Linux-2.9.6.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.6/Aqulify-Linux-2.9.6.tar.gz.sha256))
- Fedora: [aqulify-2.9.6-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.6/aqulify-2.9.6-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_2.9.6-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.6/aqulify_2.9.6-1_amd64.deb) · Arch: [aqulify-2.9.6-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.6/aqulify-2.9.6-1-x86_64.pkg.tar.zst)
- Raspberry Pi 4 / 5 (Raspberry Pi OS, 64 bit): [aqulify_2.9.6-1.pi1_arm64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.6/aqulify_2.9.6-1.pi1_arm64.deb) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.6/aqulify_2.9.6-1.pi1_arm64.deb.sha256)) · útmutató: `docs/pi.md`
- Android-távirányító (Android 8+, változatlan): [Aqulify-Remote-1.5.1.apk](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.2/Aqulify-Remote-1.5.1.apk) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.2/Aqulify-Remote-1.5.1.apk.sha256))
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

- Kezelőfelület javítása.

### Újdonságok (2.9.5)

**Letöltés (2.9.5):**
- Windows 11: [Aqulify-Setup-2.9.5.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.5/Aqulify-Setup-2.9.5.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.5/Aqulify-Setup-2.9.5.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-2.9.5-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.5/Aqulify-2.9.5-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.5/Aqulify-2.9.5-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-2.9.5.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.5/Aqulify-Linux-2.9.5.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.5/Aqulify-Linux-2.9.5.tar.gz.sha256))
- Fedora: [aqulify-2.9.5-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.5/aqulify-2.9.5-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_2.9.5-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.5/aqulify_2.9.5-1_amd64.deb) · Arch: [aqulify-2.9.5-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.5/aqulify-2.9.5-1-x86_64.pkg.tar.zst)
- Raspberry Pi 4 / 5 (Raspberry Pi OS, 64 bit): [aqulify_2.9.5-1.pi1_arm64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.5/aqulify_2.9.5-1.pi1_arm64.deb) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.5/aqulify_2.9.5-1.pi1_arm64.deb.sha256)) · útmutató: `docs/pi.md`
- Android-távirányító (Android 8+, változatlan): [Aqulify-Remote-1.5.1.apk](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.2/Aqulify-Remote-1.5.1.apk) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.2/Aqulify-Remote-1.5.1.apk.sha256))
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

- **Új: UPnP / DLNA lejátszó minden platformon (Windows, macOS, Linux, Raspberry Pi).** A telefonos és számítógépes UPnP / DLNA vezérlőalkalmazások az Aqulify-t lejátszóként látják, és a hálózati zeneszerver számait a beépített lejátszón, a teljes DSP-láncon át szólaltatják meg: hi-res, kizárólagos kimeneten és fix hangerővel bitpontos, DSD-fájl DoP-pal / natív DSD-ként. Szünetmentes váltás (a következő szám előre letöltődik), mintapontos tekerés. Saját, függőség nélküli megvalósítás a UPnP-szabványokból.
- **Hálózati biztonság:** alapból kikapcsolva; csak a helyi (magán)hálózaton hirdet és fogad vezérlést. A vezérlő által megadott címről csak a saját alhálózatból vagy nyilvános címről tölt le (loopback, link-local, multicast mindig tiltva). A UPnP-nek nincs jelszava: a helyi hálózaton bárki vezérelheti; a „Csak ezekről a címekről” lista ezt szűkíti. Bekapcsolás: Eszköz ablak → Hangkimenet → Hálózati vevő → UPnP / DLNA lejátszó. Részletek: `docs/halozati-vevo.md`.

### Újdonságok (2.9.4)

**Letöltés (2.9.4):**
- Windows 11: [Aqulify-Setup-2.9.4.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.4/Aqulify-Setup-2.9.4.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.4/Aqulify-Setup-2.9.4.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-2.9.4-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.4/Aqulify-2.9.4-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.4/Aqulify-2.9.4-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-2.9.4.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.4/Aqulify-Linux-2.9.4.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.4/Aqulify-Linux-2.9.4.tar.gz.sha256))
- Fedora: [aqulify-2.9.4-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.4/aqulify-2.9.4-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_2.9.4-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.4/aqulify_2.9.4-1_amd64.deb) · Arch: [aqulify-2.9.4-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.4/aqulify-2.9.4-1-x86_64.pkg.tar.zst)
- Raspberry Pi 4 / 5 (Raspberry Pi OS, 64 bit): [aqulify_2.9.4-1.pi1_arm64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.4/aqulify_2.9.4-1.pi1_arm64.deb) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.4/aqulify_2.9.4-1.pi1_arm64.deb.sha256)) · útmutató: `docs/pi.md`
- Android-távirányító (Android 8+, változatlan): [Aqulify-Remote-1.5.1.apk](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.2/Aqulify-Remote-1.5.1.apk) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.2/Aqulify-Remote-1.5.1.apk.sha256))
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

- **Új (Linux): az „Aqulify” magától a rendszer alapértelmezett kimenete lesz.** Így minden alkalmazás hangja (és a vízesés, az EQ) a DSP-láncon át szól. Ha a rendszer hangerő-paneljén hangkártyát választasz (pl. a laptop hangszóróját), az lesz a DSP kimenete, az alapértelmezett pedig visszaáll az Aqulify-ra – a választás többé nem kerüli meg a programot.
- **Új: választható lefelé alakítás (minden platformon).** Ha a hangfájl mintavétele nagyobb, mint amit a kimenet tud (pl. 192 kHz-es fájl 96 kHz-es DAC-on), a Mintavételezés fül „Lefelé alakítás” beállításával a libsoxr, az Aqulify FFT64 vagy az Aqulify FFT-DD motor alakítja le; „Rendszer” (alapértelmezett): a hangrendszer keverője, mint eddig. Az egyéni táblázatban lefelé irányú cél is választható.
- **Változás: megosztott módban a lejátszó a rendszer keverőjének mintavételére alakít.** Windowson a megosztott formátum, macOS-en a hangeszköz névleges, Linuxon az engedélyezett (rögzítettnél a beállított) mintavétel a cél, így a felmintavételezett hangot nem alakítja át még egyszer a rendszer.
- **Új: átszervezett Eszköz ablak.** Fülek (Eszköz, Hangkimenet, Lejátszó, Mintavételezés, Általános), egyszerre egy panel, egységes szélességű vezérlők.

### Újdonságok (2.9.3)

**Letöltés (2.9.3):**
- Windows 11: [Aqulify-Setup-2.9.3.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.3/Aqulify-Setup-2.9.3.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.3/Aqulify-Setup-2.9.3.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-2.9.3-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.3/Aqulify-2.9.3-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.3/Aqulify-2.9.3-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-2.9.3.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.3/Aqulify-Linux-2.9.3.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.3/Aqulify-Linux-2.9.3.tar.gz.sha256))
- Fedora: [aqulify-2.9.3-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.3/aqulify-2.9.3-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_2.9.3-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.3/aqulify_2.9.3-1_amd64.deb) · Arch: [aqulify-2.9.3-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.3/aqulify-2.9.3-1-x86_64.pkg.tar.zst)
- Raspberry Pi 4 / 5 (Raspberry Pi OS, 64 bit): [aqulify_2.9.3-1.pi1_arm64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.3/aqulify_2.9.3-1.pi1_arm64.deb) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.3/aqulify_2.9.3-1.pi1_arm64.deb.sha256)) · útmutató: `docs/pi.md`
- Android-távirányító (Android 8+, változatlan): [Aqulify-Remote-1.5.1.apk](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.2/Aqulify-Remote-1.5.1.apk) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.2/Aqulify-Remote-1.5.1.apk.sha256))
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

- **Javítva (Windows): a „Minden hang (rendszerhang is)” kikapcsolása után nem némul el a gép.** Eddig a Windows hangkimenete a virtuális kábelen maradt, ha a felmintavételezést kikapcsolták vagy kiléptek a programból, így semmi nem szólt. Most a program a híd indulásakor maga állítja a kimenetet a kábelre (és megjegyzi a valódi eszközt), kikapcsoláskor, hibánál és kilépéskor pedig visszaállítja. Ha a program összeomlik, a következő indulás állítja vissza. Ha a DAC nem tud nagyobb mintavételt a kábelnél, a rendszerhang változatlanul (1:1) szól tovább; ha a kábel mintavételét sem tudja, normál üzem marad, kábel nélkül.
- **Javítva (Linux): a közvetlen ALSA-kimenet megnyitása nem akad el, ha a hangkártyát más program foglalja.** A megnyitás legfeljebb kb. 3 másodpercig próbálkozik, utána „foglalt” hibát ad, a lejátszó nem fagy le.
- **Új: az A/B összehasonlítás kétállású kapcsoló** („Hallod: Feldolgozott | Eredeti”), így mindig látszik, melyik szól.
- A beépített hibajelentő a 3 tagú gépazonosítót (gyártó, termékkód, terméknév) is kiszűri a jelentésből.

### Újdonságok (2.9.2)

**Letöltés (2.9.2):**
- Windows 11: [Aqulify-Setup-2.9.2.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.2/Aqulify-Setup-2.9.2.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.2/Aqulify-Setup-2.9.2.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-2.9.2-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.2/Aqulify-2.9.2-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.2/Aqulify-2.9.2-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-2.9.2.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.2/Aqulify-Linux-2.9.2.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.2/Aqulify-Linux-2.9.2.tar.gz.sha256))
- Fedora: [aqulify-2.9.2-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.2/aqulify-2.9.2-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_2.9.2-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.2/aqulify_2.9.2-1_amd64.deb) · Arch: [aqulify-2.9.2-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.2/aqulify-2.9.2-1-x86_64.pkg.tar.zst)
- Raspberry Pi 4 / 5 (Raspberry Pi OS, 64 bit): [aqulify_2.9.2-1.pi1_arm64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.2/aqulify_2.9.2-1.pi1_arm64.deb) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.2/aqulify_2.9.2-1.pi1_arm64.deb.sha256)) · útmutató: `docs/pi.md`
- Android-távirányító (Android 8+): [Aqulify-Remote-1.5.1.apk](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.2/Aqulify-Remote-1.5.1.apk) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.2/Aqulify-Remote-1.5.1.apk.sha256))
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

- **Új: a 106 bites `Aqulify FFT-DD` (Double-Double) felmintavételező motor közvetlenül választható az asztali programban és a telefonos távirányítóban (1.5.1).** A HydrogenAudio SRC-mérésén 99,85 %-ot elért 106 bites Double-Double (~31 értékes jegyű) FFT + Kaiser-sinc motor mostantól nem csak a parancssori fájlátalakítóban (`aqulify-src`), hanem a felületen is egy kattintással kiválasztható a `libsoxr` és a 64 bites `Aqulify FFT64` mellett – a beépített lejátszóban és a „Minden hang (rendszerhang is)” módban egyaránt, választható fázissal (minimum, köztes, lineáris). A telefonos távirányító 1.5.1-es változatában a Kimenetek fülön ugyancsak választható mindhárom átalakító motor, és kapcsolható a „Minden hang (rendszerhang is)” mód.

### Újdonságok (2.9.0)

**Letöltés (2.9.0):**
- Windows 11: [Aqulify-Setup-2.9.0.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.0/Aqulify-Setup-2.9.0.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.0/Aqulify-Setup-2.9.0.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-2.9.0-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.0/Aqulify-2.9.0-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.0/Aqulify-2.9.0-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-2.9.0.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.0/Aqulify-Linux-2.9.0.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.0/Aqulify-Linux-2.9.0.tar.gz.sha256))
- Fedora: [aqulify-2.9.0-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.0/aqulify-2.9.0-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify-2.9.0-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.0/aqulify-2.9.0-1_amd64.deb) · Arch: [aqulify-2.9.0-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.0/aqulify-2.9.0-1-x86_64.pkg.tar.zst)
- Raspberry Pi 4 / 5 (Raspberry Pi OS, 64 bit): [aqulify_2.9.0-1.pi1_arm64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.0/aqulify_2.9.0-1.pi1_arm64.deb) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.0/aqulify_2.9.0-1.pi1_arm64.deb.sha256)) · útmutató: `docs/pi.md`
- Android-távirányító (Android 8+): [Aqulify-Remote-1.5.0.apk](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.0/Aqulify-Remote-1.5.0.apk) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.9.0/Aqulify-Remote-1.5.0.apk.sha256))
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

- **Új: internetrádió a beépített lejátszóban (minden rendszeren) és a telefonos távirányítón (1.5.0).** A Zenetár új Rádió füle: saját állomáslista (név és cím), indítás és leállítás, a „most szól” (állomás, előadó és cím) a hallott helyen, élő adásnál tekerősáv nélkül. Támogatott formátumok: MP3, Ogg Vorbis, Opus, FLAC és AAC (ADTS; AAC-LC, HE-AAC, HE-AACv2) a beépített FAAD2 dekóderrel (GPL-2.0 vagy újabb, a licenc minden csomagban benne van). A hang a szokásos úton, az EQ-n és a feldolgozáson át szól. Szakadás után a lejátszó magától újracsatlakozik. A hálózati cím szűrője védi a helyi hálózatot (a saját gép, a magánhálózatok és az átirányítások is ellenőrizve). Az állomáskereső a közösségi katalógusban **alapból ki van kapcsolva**, csak a tájékoztató elfogadása után kapcsolható; ilyenkor csak a keresés megy ki a hálózatra. Nem támogatott: HLS és MP4-konténeres AAC. Radio Paradise-szal élőben kipróbáltuk; Mac-en, valódi Pi-n és DAC-on nem. A telefonos távirányító 1.5.0-s változatában a Zenetár Rádió füle, a Kimenetek fülön a Hálózati vevő kapcsolója, külső lejátszónál a `toggle` (Lejátszás/Szünet) parancs és a 23 nyelvű lejátszó-feliratok is benne vannak.
- **Javítás: láncolt Ogg FLAC rádióadás.** Az olyan FLAC-adásnál, amely számonként új folyamot kezd, a dekóder az új szakasz lapjait kihagyta, és az adás az első szám után elnémult. Ez a javítás minden változatban benne van.
- **Új: hálózati vevő Linuxon és Raspberry Pi-n.** A telefon vagy a számítógép a hálózati hangkimenetek listájában látja az Aqulify-t, és a hang az EQ-n át szól. A beállítások haladó részében kapcsolható be, alapból ki van, a megjelenő név állítható. A hang kb. CD-minőségű (44,1 kHz / 16 bit): nem bitpontos és nem hi-res. Működéséhez a `shairport-sync` csomag kell (az `install.sh` és a felület jelzi a telepítő parancsot). Windowson és macOS-en ez a funkció nem érhető el (részletek: `docs/halozati-vevo.md`). Valódi telefonról valódi gépre még nem próbáltuk; az automatikus teszt hamis programmal ellenőrzi az indítást, az újraindítást és a leállítást.
- **Új: Bluetooth-tartalék Linuxon és Raspberry Pi-n.** A telefon Wi-Fi nélkül is elérheti a gépet Bluetoothon, a Windowson már meglévő protokollal és párosítási móddal. Előfeltétel a rendszerszintű párosítás (`bluetoothctl pair` / `trust`); az Aqulify nem regisztrál saját párosító ügynököt. A kódolás és az állapotgép hamis szolgáltatással és valódi `dbus-daemon`-nal tesztelt, **valódi BlueZ-zal, Bluetooth-rádióval és telefonnal még nem próbáltuk**. Ha a telefon nem találná meg a szolgáltatást, a javítás egy sor (explicit szolgáltatás-rekord).
- **Javítás: a 3D vízesés „Folyás: lefelé” módjának éle.** A legrégebbi sorok eddig függőleges falba ütközve tűntek el; most ívesen lebuknak a peremen, és az amplitúdójuk és színük a háttérbe olvad (világos és sötét témában is). A felfelé folyás és a többi nézet változatlan. Valódi hanggal még nem néztük, csak próbaspektrummal.
- **Új: saját felmintavételezők (64 bites FFT64 és 106 bites FFT-DD) és „Minden hang” mód.** Két új, a felületen is közvetlenül választható átalakító a `libsoxr` mellett a beépített lejátszóhoz, a rendszerhanghoz és a parancssori fájlátalakítóhoz (`aqulify-src`): az **Aqulify FFT64** (64 bites, egylépcsős FFT és Kaiser-sinc szűrő) és az **Aqulify FFT-DD** (106 bites Double-Double FFT + Kaiser-sinc, ~31 értékes jegy). Mindkét saját motorhoz választható a fázis (minimum, köztes, lineáris), a sávszélesség és a fejtér. Új kapcsoló: „Minden hang (rendszerhang is)”: Linuxon (PipeWire), Windowson (virtuális hangkábel) és macOS-en (Core Audio Tap / BlackHole) a más programok hangját is a választott motorral (`libsoxr`, `Aqulify FFT64` vagy `Aqulify FFT-DD`) mintavételezi fel a DAC célmintavételére. Alapból ki van kapcsolva; kikapcsolva a rendszerhang útja a korábbival azonos. Az alkalmazás Infó panelje elmagyarázza, mikor érdemes bekapcsolni (és hogy ha valaki nem hall különbséget, nyugodtan kikapcsolva hagyhatja). Valódi USB DAC-on, Windowson (virtuális hangkábellel) és macOS-en (Core Audio Tap / BlackHole) hallgatásos próba még nem volt; az automatikus tesztek és a négyplatformos CI zöldek.
- **Mérés: HydrogenAudio SRC-összehasonlítás.** Az Aqulify FFT-DD (106 bites, 99,66 % áteresztősáv, lineáris fázis) **99,85 %** összpontszámot ért el (Overall Balanced Quality, 2026-11-22): a rangsorolt lista 7. sora, a közzétett (két tizedesre kerekített) pontszám szerint holtversenyben az 5. hellyel; az élen 99,87 % áll. A mérés módja: az oldal hivatalos 96 kHz-es Float64 tesztfájlja 96 → 44,1 → 96 kHz átalakítással, amit az oldal szervere értékelt. Az oldal saját megjegyzése szerint a 90 % fölötti pontszámok hallhatóan megkülönböztethetetlenek, a különbség inkább matematikai tisztaság. Az eredmény a kiadás előtti „2.8.5” néven szerepel az oldalon: https://src.hydrogenaudio.org/compareresults?id1=1e745780-027e-4323-9f8d-212c349e715c&id2=0

### Újdonságok (2.8.4)

**Letöltés (2.8.4):**
- Windows 11: [Aqulify-Setup-2.8.4.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.4/Aqulify-Setup-2.8.4.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.4/Aqulify-Setup-2.8.4.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-2.8.4-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.4/Aqulify-2.8.4-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.4/Aqulify-2.8.4-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-2.8.4.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.4/Aqulify-Linux-2.8.4.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.4/Aqulify-Linux-2.8.4.tar.gz.sha256))
- Fedora: [aqulify-2.8.4-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.4/aqulify-2.8.4-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify-2.8.4-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.4/aqulify-2.8.4-1_amd64.deb) · Arch: [aqulify-2.8.4-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.4/aqulify-2.8.4-1-x86_64.pkg.tar.zst)
- Raspberry Pi 4 / 5 (Raspberry Pi OS, 64 bit): [aqulify_2.8.4-1.pi1_arm64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.4/aqulify_2.8.4-1.pi1_arm64.deb) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.4/aqulify_2.8.4-1.pi1_arm64.deb.sha256)) · útmutató: `docs/pi.md`
- Android-távirányító (Android 8+), változatlan, a 2.8.2-ből: [Aqulify-Remote-1.4.0.apk](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.2/Aqulify-Remote-1.4.0.apk) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.2/Aqulify-Remote-1.4.0.apk.sha256))
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

- **Linux (PipeWire): automatikus újracsatlakozás elveszett kimenetnél.** Ha a hangkártya vagy Bluetooth-kimenet átmenetileg eltűnt („no target node available”), a motor eddig csak újraindítás után szólalt meg újra. Most a PipeWire fő hurkában időzítve magától újracsatlakozik a választott (vagy alapértelmezett) kimenetre.
- **Linux: két párhuzamos telepítés és dupla motor megelőzése.** A motor `flock`-zárral akadályozza meg a dupla példányt; ha csomag (RPM/DEB/COPR) és `install.sh` egyszerre van a gépen, vagy régi (zár nélküli) motor fut mellette, a felület sávban jelzi a pontos eltávolítási paranccsal. Az `install.sh` rákérdez, ha már csomagból telepített Aqulify van jelen.
- **Linux: telefonos párosítás javítása.** Asztali Linuxon és HDMI-kijelzős Raspberry Pi-n már nem indul el a fej nélküli (hangos kódos) mód; a QR-kód elé a valódi Wi-Fi/LAN címek kerülnek (a virtuális interfészek hátra, `169.254.*` kiszűrve); a Távirányító panel Linuxon jelzi, hogy a Bluetooth-tartalék jelenleg csak Windowson érhető el, és másolható Fedora/Ubuntu tűzfal-parancsot ad a `47820/tcp` porthoz.
- **Linux: külső lejátszók Lejátszás/Szünet vezérlése.** Külső MPRIS lejátszóknál a felület a `PlayPause` (`toggle`) parancsot küldi rövid tartási ablakkal és nem-blokkoló állapotfrissítéssel, valamint PII-mentes diagnosztikai naplósorral.
- **Windows: tiszta leállás és beépített lejátszó eszköz-követése.** Kijelentkezéskor, ablakbezáráskor és tálcáról kilépve sem megy el téves „rendellenes leállás” jelentés; a beépített lejátszó automatikusan követi az alapértelmezett kimeneti eszköz váltását.
- **Adatvédelem és tisztább naplók (minden rendszeren).** A hibajelentések naplószűrője a párosított/távoli eszközneveket és a gép DMI-azonosítóit is eltávolítja, miközben az USB-útvonalak olvashatók maradnak. Linuxon eltűnt az átmeneti `keepAwake` be/ki naplózaj (a tényleges mintavétel-váltás egy sorban naplózódik), Windowson a rövid `EQ APO` ↔ `WASAPI loopback` átbillenések nem szemetelik tele a naplót.

### Újdonságok (2.8.3)

**Letöltés (2.8.3):**
- Windows 11: [Aqulify-Setup-2.8.3.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.3/Aqulify-Setup-2.8.3.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.3/Aqulify-Setup-2.8.3.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-2.8.3-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.3/Aqulify-2.8.3-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.3/Aqulify-2.8.3-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-2.8.3.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.3/Aqulify-Linux-2.8.3.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.3/Aqulify-Linux-2.8.3.tar.gz.sha256))
- Fedora: [aqulify-2.8.3-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.3/aqulify-2.8.3-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_2.8.3-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.3/aqulify_2.8.3-1_amd64.deb) · Arch: [aqulify-2.8.3-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.3/aqulify-2.8.3-1-x86_64.pkg.tar.zst)
- Raspberry Pi 4 / 5 (Raspberry Pi OS, 64 bit), változatlan, a 2.8.2-ből: [aqulify_2.8.2-1.pi1_arm64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.2/aqulify_2.8.2-1.pi1_arm64.deb) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.2/aqulify_2.8.2-1.pi1_arm64.deb.sha256)) · útmutató: `docs/pi.md`
- Android-távirányító (Android 8+), változatlan, a 2.8.2-ből: [Aqulify-Remote-1.4.0.apk](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.2/Aqulify-Remote-1.4.0.apk) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.2/Aqulify-Remote-1.4.0.apk.sha256))
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

- **Windows: frissítéskor nem megy el téves hibajelentés.** Önfrissítéskor a telepítő a leállás közben kilőtte a motort, ezért a frissített program a következő indításkor „rendellenes leállást” jelentett, pedig nem történt hiba. Most a motor a leállás legelején jelzi, hogy rendben áll le, a telepítő pedig legfeljebb 10 másodpercig megvárja a kilépését.

### Újdonságok (2.8.2)

**Letöltés (2.8.2):**
- Windows 11: [Aqulify-Setup-2.8.2.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.2/Aqulify-Setup-2.8.2.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.2/Aqulify-Setup-2.8.2.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-2.8.2-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.2/Aqulify-2.8.2-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.2/Aqulify-2.8.2-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-2.8.2.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.2/Aqulify-Linux-2.8.2.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.2/Aqulify-Linux-2.8.2.tar.gz.sha256))
- Fedora: [aqulify-2.8.2-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.2/aqulify-2.8.2-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_2.8.2-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.2/aqulify_2.8.2-1_amd64.deb) · Arch: [aqulify-2.8.2-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.2/aqulify-2.8.2-1-x86_64.pkg.tar.zst)
- Raspberry Pi 4 / 5 (Raspberry Pi OS, 64 bit): [aqulify_2.8.2-1.pi1_arm64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.2/aqulify_2.8.2-1.pi1_arm64.deb) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.2/aqulify_2.8.2-1.pi1_arm64.deb.sha256)) · útmutató: `docs/pi.md`
- Android-távirányító (Android 8+): [Aqulify-Remote-1.4.0.apk](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.2/Aqulify-Remote-1.4.0.apk) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.2/Aqulify-Remote-1.4.0.apk.sha256))
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

- **Linux és Raspberry Pi: a felmintavételezés az élő úton is működik.** Eddig csak a beépített lejátszó használta; ha más program (például MPD) játszott az Aqulify eszközre, a távirányítóról bekapcsolt felmintavételezés semmit nem csinált (egy Pi + USB DAC felhasználó jelezte). Most a motor másodpercenként figyeli a bejövő hang mintavételét és a hangkártya tudott mintavételeit, és a PipeWire-gráf mintavételét a célra emeli; a forrást a PipeWire saját átalakítója hozza fel. Ezért a libsoxr szűrőbeállításai (fázis, áteresztősáv stb.) itt nem érvényesek, a felület ezt kiírja. A szabály és a felső korlát ugyanaz, mint a beépített lejátszónál; rögzített mintavételnél és amíg a beépített lejátszó szól, nincs kényszer; a hangkártya által nem tudott célra nem kényszerít; leálláskor visszaáll. Windowson és macOS-en nincs ilyen élő út. Valódi Pi-n és USB DAC-on még nem próbáltuk; az egységtesztek helyben zöldek.
- **Új: a gép naplója és a hibajelentés a távirányítóról (minden rendszeren).** A PC-s felület „Napló” gombja (a távoli gép vezérlésekor annak a gépnek) megmutatja a motor tisztított naplóját (utolsó 500 sor, másolható), és a „Hibát jelentek” ilyenkor a vezérelt gépről küld. Csak rendszergazda eszköz használhatja. Képernyő nélküli Raspberry Pi-nél ez az egyetlen mód a naplóhoz. A telefonos alkalmazás ezt az 1.4.0 verziótól tudja (Kimenetek fül alja: automatikus jelentés kapcsoló, „Hibát jelentek”, „Napló”); a kiadáshoz csatolt APK már az 1.4.0. A jelentés előnézetében a sortörések is megmaradnak (eddig szóközzé váltak). Valódi Pi-n és telefonnal még nem próbáltuk; az egységtesztek, a telefonos modell tesztje és egy élő socketes teszt (tulajdonos látja, nem admin eszköz elutasítva) zöldek.

### Újdonságok (2.8.1)

**Letöltés (2.8.1):**
- Windows 11: [Aqulify-Setup-2.8.1.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.1/Aqulify-Setup-2.8.1.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.1/Aqulify-Setup-2.8.1.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-2.8.1-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.1/Aqulify-2.8.1-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.1/Aqulify-2.8.1-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-2.8.1.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.1/Aqulify-Linux-2.8.1.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.1/Aqulify-Linux-2.8.1.tar.gz.sha256))
- Fedora: [aqulify-2.8.1-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.1/aqulify-2.8.1-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_2.8.1-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.1/aqulify_2.8.1-1_amd64.deb) · Arch: [aqulify-2.8.1-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.1/aqulify-2.8.1-1-x86_64.pkg.tar.zst)
- Raspberry Pi 4 / 5 (Raspberry Pi OS, 64 bit): [aqulify_2.8.1-1.pi1_arm64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.1/aqulify_2.8.1-1.pi1_arm64.deb) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.1/aqulify_2.8.1-1.pi1_arm64.deb.sha256)) · útmutató: `docs/pi.md`
- Android-távirányító (Android 8+): [Aqulify-Remote-1.3.0.apk](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.1/Aqulify-Remote-1.3.0.apk) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.1/Aqulify-Remote-1.3.0.apk.sha256))
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

- **Windows, ASIO: lefagyás és összeomlás javítása.** Egyes USB DAC-oknál ASIO-kimeneten (például mintavétel-váltás vagy DSD be- és kikapcsolása után) a felület és a lejátszó másodpercekre megállhatott, majd a motor összeomolhatott. Az okot egy beküldött névtelen hibajelentés mutatta meg: a státuszlekérdezés más szálról hívott be a meghajtóba, és a hangszál-visszahívás zár nélkül nyúlt a meghajtóhoz lezárás közben. Most a meghajtót csak a saját szála hívja, a visszahívás pedig a leállításig érvényes mutatót használ. A fordítás és az ASIO-tesztek zöldek; a hibát jelző USB DAC-on még nem próbáltuk ki.

### Újdonságok (2.8.0)

**Letöltés (2.8.0):**
- Windows 11: [Aqulify-Setup-2.8.0.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.0/Aqulify-Setup-2.8.0.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.0/Aqulify-Setup-2.8.0.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-2.8.0-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.0/Aqulify-2.8.0-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.0/Aqulify-2.8.0-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-2.8.0.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.0/Aqulify-Linux-2.8.0.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.0/Aqulify-Linux-2.8.0.tar.gz.sha256))
- Fedora: [aqulify-2.8.0-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.0/aqulify-2.8.0-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_2.8.0-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.0/aqulify_2.8.0-1_amd64.deb) · Arch: [aqulify-2.8.0-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.0/aqulify-2.8.0-1-x86_64.pkg.tar.zst)
- Raspberry Pi 4 / 5 (Raspberry Pi OS, 64 bit): [aqulify_2.8.0-1.pi1_arm64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.0/aqulify_2.8.0-1.pi1_arm64.deb) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.0/aqulify_2.8.0-1.pi1_arm64.deb.sha256)) · útmutató: `docs/pi.md`
- Android-távirányító (Android 8+): [Aqulify-Remote-1.3.0.apk](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.0/Aqulify-Remote-1.3.0.apk) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.8.0/Aqulify-Remote-1.3.0.apk.sha256))
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

- **Új: Raspberry Pi képernyő nélkül, párosítás a telefonról.** Az első beállításhoz nem kell SSH, sem terminál. A telefonos app megtalálja a még gazdátlan eszközt, a Beállítás gombra a Pi a hangkártyán felmond egy 4 jegyű kódot, ezt beírod az appba, és a telefonod lesz a tulajdonos. A kód egyszeri, 2 percig érvényes, 5 hibás próba után a párosítás 10 percre zárol. További telefonokat a tulajdonos telefonja hagy jóvá az appban, ugyanitt kezelhető az eszközlista és a távoli admin kapcsoló. Ha a tulajdonos telefon elveszett, az SD-kártya boot partíciójára tett üres `aqulify-reset` fájl visszaállítja az eszközt gazdátlan állapotba. Ha a Pi-n nincs hangkimenet, kód nélküli átvétel csak akkor lehetséges, ha a boot partíción előre létrehoztál egy `aqulify-claim-no-audio` fájlt. A felület a 23 nyelven megvan. Valódi Raspberry Pi-n és valódi hangszórón még nem próbáltuk ki, az automatikus tesztek és az élő hálózati próbák zöldek.
- **Külön Stop gomb a lejátszósávban** (PC és telefon): a beépített lejátszót leállítja és elengedi a kimenetet, más lejátszót szüneteltet.
- **A szóló fájl formátuma látszik** (bitmélység, mintavétel vagy DSD) a PC-s sávban és a telefonon. A felmintavételezés legnagyobb célja mostantól 88,2 vagy 96 kHz is lehet. Az admin jog változása azonnal eljut a telefonra, és a borítónézetben nem marad bent a beépített lejátszó régi borítója, ha más lejátszó szól.
- **Stabil eszközmenü:** a Kizárólagos mód kikapcsolása és a felmintavételezés „i” súgója már nem rendezi át az oszlopokat.
- **DSD→DSD számváltás:** az azonos DSD-fokozatú számok között a kimenet nem nyílik újra, a váltás rövid (60 ms), érvényes DSD-csenden át történik, ASIO-n a csend érvényes DoP-jelölőket tartalmaz. Valódi DSD DAC-on hallgatással még nem próbáltuk ki.

### Újdonságok (2.7.0)

**Letöltés (2.7.0):**
- Windows 11: [Aqulify-Setup-2.7.0.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.7.0/Aqulify-Setup-2.7.0.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.7.0/Aqulify-Setup-2.7.0.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-2.7.0-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.7.0/Aqulify-2.7.0-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.7.0/Aqulify-2.7.0-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-2.7.0.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.7.0/Aqulify-Linux-2.7.0.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.7.0/Aqulify-Linux-2.7.0.tar.gz.sha256))
- Fedora: [aqulify-2.7.0-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.7.0/aqulify-2.7.0-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_2.7.0-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.7.0/aqulify_2.7.0-1_amd64.deb) · Arch: [aqulify-2.7.0-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.7.0/aqulify-2.7.0-1-x86_64.pkg.tar.zst)
- Raspberry Pi 4 / 5 (Raspberry Pi OS, 64 bit): [aqulify_2.7.0-1.pi1_arm64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.7.0/aqulify_2.7.0-1.pi1_arm64.deb) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.7.0/aqulify_2.7.0-1.pi1_arm64.deb.sha256)) · útmutató: `docs/pi.md`
- Android-távirányító (Android 8+, változatlan): [Aqulify-Remote-1.1.0.apk](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.7.0/Aqulify-Remote-1.1.0.apk) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.7.0/Aqulify-Remote-1.1.0.apk.sha256))
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

- **Új: névtelen hibajelentés (alapból kikapcsolva).** Az első indításkor a program megkérdezi, küldhet-e névtelen hibajelentést; a beállítás bármikor átállítható. A „Hibát jelentek” ablakban a tünet kiválasztása után pontosan látszik, mi menne el (kötelező előnézet), és a jelentés el is menthető fájlba küldés helyett. Ha a program előző futása nem állt le rendesen, egy sáv felajánlja az összefoglaló átnézését és elküldését. A jelentés a program verzióját, a rendszeradatokat, a lejátszási utat, a hangkártyák gyári típusát és a motor utolsó naplósorait tartalmazza; nevet, gépnevet, útvonalat, IP-, MAC- vagy e-mail-címet nem (a program küldés előtt, a szerver tárolás előtt még egyszer kitörli ezeket). A jelentés a projekt saját, privát szerverére megy, 90 napig tároljuk, nyilvános helyre nem kerül. Hozzájárulás nélkül a program semmit nem küld. Az ablak egyelőre magyarul és angolul van meg, a többi nyelven angolul.
- **Linux és Raspberry Pi: DSD-lejátszás közben nem ragad be többé a vezérlés.** A 2.2.0–2.6.1 verziókban DSD-fájl lejátszásakor, natív DSD-nél és DoP-nál is, a Lejátszás / Szünet és a léptető gombok nem hatottak, és a program nem állt le rendesen (a hang közben szólt). A motor belső hanglehúzó ciklusa nem ért véget; most DSD alatt nincs mit lehúznia, és egy ciklus legfeljebb a valós időben keletkezett hang kétszeresét húzza le, legfeljebb 20 ms-ig, így semmi nem tudja többé kiéheztetni a parancsfeldolgozást és a leállítást. Windows és macOS nem érintett. A hibát egy tesztelő jelezte, valódi DAC-on (natív DSD256).
- **Fordítás:** kilenc új felirat előkészítve a telefonos app következő verziójához (magyarul és angolul; a többi nyelven egyelőre angol).

### Újdonságok (2.6.1)

**Letöltés (2.6.1):**
- Windows 11: [Aqulify-Setup-2.6.1.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.6.1/Aqulify-Setup-2.6.1.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.6.1/Aqulify-Setup-2.6.1.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-2.6.1-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.6.1/Aqulify-2.6.1-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.6.1/Aqulify-2.6.1-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-2.6.1.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.6.1/Aqulify-Linux-2.6.1.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.6.1/Aqulify-Linux-2.6.1.tar.gz.sha256))
- Fedora: [aqulify-2.6.1-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.6.1/aqulify-2.6.1-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_2.6.1-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.6.1/aqulify_2.6.1-1_amd64.deb) · Arch: [aqulify-2.6.1-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.6.1/aqulify-2.6.1-1-x86_64.pkg.tar.zst)
- Raspberry Pi 4 / 5 (Raspberry Pi OS, 64 bit): [aqulify_2.6.1-1.pi1_arm64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.6.1/aqulify_2.6.1-1.pi1_arm64.deb) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.6.1/aqulify_2.6.1-1.pi1_arm64.deb.sha256)) · útmutató: `docs/pi.md`
- Android-távirányító (Android 8+, változatlan): [Aqulify-Remote-1.1.0.apk](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.6.1/Aqulify-Remote-1.1.0.apk) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.6.1/Aqulify-Remote-1.1.0.apk.sha256))
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

- **Az Eszköz menü áttekinthető ablakban.** A kimeneti eszköz, a fejhallgató-profil és a haladó hangkimenet egy középre nyíló, több oszlopos ablakban, görgetés nélkül; Esc-re vagy kívül kattintva bezárul.
- **Windows: figyelmeztetés, ha a hang olyan eszközön szól, amelyen nincs bekapcsolva az Equalizer APO** (pl. új USB DAC vagy másik USB-port). Eddig ilyenkor az EQ csendben nem hatott, és a vízesés állt; most a felület megmondja, melyik eszközt kell bekapcsolni az Equalizer APO Configuratorában, és a vízesés ilyenkor is a valódi hangot mutatja.
- **Javítás:** hiányzó ikonok miatt több gomb felirata elcsúszott (Szobakorrekció, Export APO, Auto Profil, Sávcsökkentő); a távirányító párosított eszközeinek listájában a név és a dátum összenyomódott.

### Újdonságok (2.6.0)

**Letöltés (2.6.0):**
- Windows 11: [Aqulify-Setup-2.6.0.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.6.0/Aqulify-Setup-2.6.0.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.6.0/Aqulify-Setup-2.6.0.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-2.6.0-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.6.0/Aqulify-2.6.0-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.6.0/Aqulify-2.6.0-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-2.6.0.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.6.0/Aqulify-Linux-2.6.0.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.6.0/Aqulify-Linux-2.6.0.tar.gz.sha256))
- Fedora: [aqulify-2.6.0-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.6.0/aqulify-2.6.0-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_2.6.0-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.6.0/aqulify_2.6.0-1_amd64.deb) · Arch: [aqulify-2.6.0-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.6.0/aqulify-2.6.0-1-x86_64.pkg.tar.zst)
- Raspberry Pi 4 / 5 (Raspberry Pi OS, 64 bit): [aqulify_2.6.0-1.pi1_arm64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.6.0/aqulify_2.6.0-1.pi1_arm64.deb) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.6.0/aqulify_2.6.0-1.pi1_arm64.deb.sha256)) · útmutató: `docs/pi.md`
- Android-távirányító (Android 8+, változatlan): [Aqulify-Remote-1.1.0.apk](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.6.0/Aqulify-Remote-1.1.0.apk) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.6.0/Aqulify-Remote-1.1.0.apk.sha256))
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

- **Nagy felbontás: 352,8–768 kHz bitpontosan.** A beépített lejátszó a 352,8 / 384 és a 705,6 / 768 kHz-es PCM-fájlokat is bitpontosan játssza (FLAC, WAV, és mostantól AIFF is). A bitpontosság mért adat: az élő teszt egy 768 kHz-es, 24 bites fájl lejátszásakor visszarögzíti a hangkártyának átadott digitális adatfolyamot, és bitre összeveti a fájllal (100 000 keret, 0 eltérés) – minden változtatás után automatikusan. 384 kHz fölött a DSP-lánc nem hat, ezt a felület jelzi. Útmutató: `docs/nagy-felbontas.md`.
- **DSD512 és DSD1024** (DSF és DFF). Linuxon kizárólagos (ALSA) módban **natív DSD** is, ha a DAC és a meghajtója felajánlja; ha nem, a lejátszó magától DoP-ra, végül PCM-re vált. A natív DSD még kevés DAC-on kipróbált – visszajelzést szívesen fogadunk. DSD512 / DSD1024-nél a DSD→PCM átalakítás új, kétfokozatú szűrővel kétszer gyorsabb, változatlan minőséggel.
- **ASIO-kimenet Windowson** a DAC gyártójának ASIO-meghajtóján át (a Steinberg ASIO SDK-val, GPLv3). Natív DSD, ha a meghajtó tudja; különben DoP vagy PCM. Ha az ASIO nem indul, a zene WASAPI-n szól tovább, és a jelút megmondja, miért. Útmutató: `docs/asio.md`.
- **Felmintavételezés a beépített lejátszóban** (libsoxr), alapból kikapcsolva: ×2, legnagyobb ×2ⁿ, a kimenet maximuma vagy egyéni táblázat; lineáris, köztes, minimumfázisú és **Referencia** előbeállítás (99,7 % sávszélesség, 32 bit, lineáris fázis); fejtér. A terhelés-tanácsadó szól, ha a gép nem bírja, és könnyítést ajánl – magától soha nem vált. Útmutató: `docs/felmintavetelezes.md`.
- **Útonkénti EQ az aktív keresztváltóban:** hangszórónként külön EQ a keresztváltó szűrői után, útonként legfeljebb 10 sávval. Útmutató: `docs/keresztvalto.md`.
- **Javítás:** hosszú felmintavételező szűrőnél (pl. egyéni 99,5 % + 32 bit) a szám vége levágódhatott – a lejátszó most a szűrőt a szám végén teljesen kiüríti.

### Újdonságok (2.5.0)

**Letöltés (2.5.0):**
- Windows 11: [Aqulify-Setup-2.5.0.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.5.0/Aqulify-Setup-2.5.0.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.5.0/Aqulify-Setup-2.5.0.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-2.5.0-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.5.0/Aqulify-2.5.0-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.5.0/Aqulify-2.5.0-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-2.5.0.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.5.0/Aqulify-Linux-2.5.0.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.5.0/Aqulify-Linux-2.5.0.tar.gz.sha256))
- Fedora: [aqulify-2.5.0-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.5.0/aqulify-2.5.0-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_2.5.0-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.5.0/aqulify_2.5.0-1_amd64.deb) · Arch: [aqulify-2.5.0-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.5.0/aqulify-2.5.0-1-x86_64.pkg.tar.zst)
- Raspberry Pi 4 / 5 (Raspberry Pi OS, 64 bit): [aqulify_2.5.0-1.pi1_arm64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.5.0/aqulify_2.5.0-1.pi1_arm64.deb) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.5.0/aqulify_2.5.0-1.pi1_arm64.deb.sha256)) · útmutató: `docs/pi.md`
- Android-távirányító (Android 8+, változatlan): [Aqulify-Remote-1.1.0.apk](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.5.0/Aqulify-Remote-1.1.0.apk) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.5.0/Aqulify-Remote-1.1.0.apk.sha256))
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

- **Szobamérés és szobakorrekció – kísérleti funkció.** Mérőmikrofonnal a varázsló megméri a hangszórók és a szoba átvitelét, és korrekciós javaslatot ad, amely egy kattintással bekapcsolható és visszavonható. A mikrofon kalibrációs fájlja betölthető (mikrofononként megjegyezve). A szintpróba élőben mutatja a mikrofon szintjét. „Mindkettő” mérésnél a bal–jobb érkezési különbséget és az eltérő bekötést (polaritást) is jelzi. Mérés közben az Aqulify saját effektjei kikapcsolnak, a keresztváltó és a limiter védelemként bekapcsolva marad. Linuxon, Raspberry Pi-n, Windowson és macOS-en. **Visszajelzést szívesen fogadunk a GitHubon (Issues).**
- **Külön bal és jobb csatorna:** saját EQ, késleltetés és polaritás csatornánként.
- **Bővebb import és export:** csatornánként eltérő EQ-beállítás, késleltetés, konvolúciós fájlok (a hiányzókat a program megnevezi és bekéri), CamillaDSP YAML, mérési (CSV / FRD) és kalibrációs fájlok, tizedesvesszős táblázatok is.
- Útmutató: `docs/szobakorrekcio.md`.

### Újdonságok (2.4.0)

**Letöltés (2.4.0):**
- Windows 11: [Aqulify-Setup-2.4.0.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.4.0/Aqulify-Setup-2.4.0.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.4.0/Aqulify-Setup-2.4.0.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-2.4.0-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.4.0/Aqulify-2.4.0-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.4.0/Aqulify-2.4.0-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-2.4.0.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.4.0/Aqulify-Linux-2.4.0.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.4.0/Aqulify-Linux-2.4.0.tar.gz.sha256))
- Fedora: [aqulify-2.4.0-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.4.0/aqulify-2.4.0-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_2.4.0-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.4.0/aqulify_2.4.0-1_amd64.deb) · Arch: [aqulify-2.4.0-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.4.0/aqulify-2.4.0-1-x86_64.pkg.tar.zst)
- Raspberry Pi 4 / 5 (Raspberry Pi OS, 64 bit): [aqulify_2.4.0-1.pi1_arm64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.4.0/aqulify_2.4.0-1.pi1_arm64.deb) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.4.0/aqulify_2.4.0-1.pi1_arm64.deb.sha256)) · útmutató: `docs/pi.md`
- Android-távirányító (Android 8+): [Aqulify-Remote-1.1.0.apk](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.4.0/Aqulify-Remote-1.1.0.apk) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.4.0/Aqulify-Remote-1.1.0.apk.sha256)); aláíró tanúsítvány SHA-256 (ugyanaz, mint eddig, így frissítésként települ, a párosítás megmarad): `cf97c16a47e3ea1486f901c818e8478d724fba6f8d4af52e223112c171e3b1f5`
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

- **Verzióellenőrzés minden eszközön.** A gép (a monitor nélküli Raspberry Pi is) 6 óránként maga megnézi, van-e frissebb Aqulify, és ezt a telefonnak és a vezérlő gépnek is jelzi; a `aqulify-engine --pair` kiírja. A telefon és a vezérlő gép látja a párosított társ verzióját, és szól, ha valamelyik oldalon van frissebb. A jelzés egy elrejthető sáv, felugró ablak nincs; hálózat nélkül az ellenőrzés csendben kimarad. Kikapcsolható: `AQULIFY_NO_UPDATE_CHECK=1`.
- **Android-távirányító 1.1.0.** Elküldi a gépnek a verzióját; a kezdőoldalon szól, ha frissebb app érhető el (a kiadás oldalára visz), és a gép kártyáján, ha a gépen régebbi Aqulify fut.
- **Raspberry Pi-csomag RNNoise-modellel.** A beszéd-zajcsökkentés betanított modellje a Pi-csomagba is bekerül (a 2.3.0-2 csomagtól), és a Pi-csomag natív arm64-es gépen, a közös tesztekkel együtt épül.
- **Javítás:** a zenetár a „bejárás kész” jelzést csak a gyorsítótár mentése után adja.

### Újdonságok (2.3.0)

**Letöltés (2.3.0):**
- Windows 11: [Aqulify-Setup-2.3.0.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.3.0/Aqulify-Setup-2.3.0.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.3.0/Aqulify-Setup-2.3.0.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-2.3.0-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.3.0/Aqulify-2.3.0-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.3.0/Aqulify-2.3.0-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-2.3.0.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.3.0/Aqulify-Linux-2.3.0.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.3.0/Aqulify-Linux-2.3.0.tar.gz.sha256))
- Fedora: [aqulify-2.3.0-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.3.0/aqulify-2.3.0-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_2.3.0-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.3.0/aqulify_2.3.0-1_amd64.deb) · Arch: [aqulify-2.3.0-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.3.0/aqulify-2.3.0-1-x86_64.pkg.tar.zst)
- Raspberry Pi 4 / 5 (Raspberry Pi OS, 64 bit): [aqulify_2.3.0-2.pi1_arm64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.3.0/aqulify_2.3.0-2.pi1_arm64.deb) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.3.0/aqulify_2.3.0-2.pi1_arm64.deb.sha256)) · útmutató: `docs/pi.md`
- Android-távirányító (Android 8+): változatlan, [Aqulify-Remote-1.0.1.apk](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.2.1/Aqulify-Remote-1.0.1.apk) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.2.1/Aqulify-Remote-1.0.1.apk.sha256))
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

- **Másik gép vezérlése a gépről.** Az asztali Aqulify egy másik gépet is vezérelhet (PC → laptop, laptop → Raspberry Pi): a fejlécben választható ki a vezérelt gép. A helyi hálózaton futó Aqulify-gépeket a program magától megkeresi; a párosítás a másik gép 6 jegyű kódjával megy (Távirányító panel, fej nélküli gépen `aqulify-engine --pair`). A kapcsolat titka a saját gépen marad.
- **Teljes jogú távirányító.** A gazdagépen eszközönként megadható, hogy egy párosított gép a zenei mappákat és a hangbeállításokat is kezelhesse; fej nélküli Pi-n: `aqulify-engine --pair --admin`. Így egy monitor nélküli Pi is beállítható egy másik gépről.
- **Mappák tallózása, zene NAS-ról.** A Zenei mappák ablakban „Tallózás” gomb: a mappát a vezérelt gépen lehet kiválasztani, távolról is. Hálózati megosztás (NAS) is lehet zenei mappa; ehhez előbb a rendszerben kell felcsatolni (Windows: hálózati meghajtó vagy `\\gép\mappa`; Pi: `docs/pi.md`, „Zene NAS-ról”).

### Újdonságok (2.2.1)

**Letöltés (2.2.1):**
- Windows 11: [Aqulify-Setup-2.2.1.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.2.1/Aqulify-Setup-2.2.1.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.2.1/Aqulify-Setup-2.2.1.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-2.2.1-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.2.1/Aqulify-2.2.1-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.2.1/Aqulify-2.2.1-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-2.2.1.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.2.1/Aqulify-Linux-2.2.1.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.2.1/Aqulify-Linux-2.2.1.tar.gz.sha256))
- Fedora: [aqulify-2.2.1-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.2.1/aqulify-2.2.1-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_2.2.1-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.2.1/aqulify_2.2.1-1_amd64.deb) · Arch: [aqulify-2.2.1-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.2.1/aqulify-2.2.1-1-x86_64.pkg.tar.zst)
- Raspberry Pi 4 / 5 (Raspberry Pi OS, 64 bit): változatlan, [aqulify_2.2.0-1.pi1_arm64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.2.1/aqulify_2.2.0-1.pi1_arm64.deb) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.2.1/aqulify_2.2.0-1.pi1_arm64.deb.sha256)) · útmutató: `docs/pi.md`
- Android-távirányító (Android 8+): [Aqulify-Remote-1.0.1.apk](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.2.1/Aqulify-Remote-1.0.1.apk) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.2.1/Aqulify-Remote-1.0.1.apk.sha256)); aláíró tanúsítvány SHA-256 (ugyanaz, mint az 1.0.0-é, így frissítésként települ, a párosítás megmarad): `cf97c16a47e3ea1486f901c818e8478d724fba6f8d4af52e223112c171e3b1f5`
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

- **Windows: telefonos távirányító nyilvános Wi-Fi-n is.** A Windows sok otthoni Wi-Fit nyilvánosnak vesz fel, és ilyenkor a telefon nem érte el a gépet. A telepítő tűzfal-engedélye (TCP 47820–47824 és mDNS) most minden hálózattípusra érvényes, de csak a helyi hálózatról, az internet felől nem. A gép továbbra is csak párosított telefont vagy érvényes párosító kódot fogad el. A javítás a 2.2.1 telepítésekor (vagy a programon belüli frissítéskor) lép életbe.
- **Android-távirányító 1.0.1.** A kezdőoldal Wi-Fi nélkül is jelzi, ha a gép Bluetooth-on elérhető (kék pötty, „BT”); a kapcsolat a képernyők közti váltáskor nem bomlik (a lejátszóból visszalépve és újra megnyitva nincs újrakapcsolódás); Wi-Fi nélkül a Bluetooth azonnal indul, a Wi-Fi visszatérésekor pár másodperc alatt visszavált; a lejátszóban Bluetoothon kék a pötty.
- A többi rendszeren a 2.2.1 tartalma azonos a 2.2.0-val.

### Újdonságok (2.2.0)

**Letöltés (2.2.0):**
- Windows 11: [Aqulify-Setup-2.2.0.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.2.0/Aqulify-Setup-2.2.0.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.2.0/Aqulify-Setup-2.2.0.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-2.2.0-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.2.0/Aqulify-2.2.0-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.2.0/Aqulify-2.2.0-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-2.2.0.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.2.0/Aqulify-Linux-2.2.0.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.2.0/Aqulify-Linux-2.2.0.tar.gz.sha256))
- Fedora: [aqulify-2.2.0-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.2.0/aqulify-2.2.0-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_2.2.0-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.2.0/aqulify_2.2.0-1_amd64.deb) (Arch-csomag ebben a kiadásban nincs; a `bash install.sh` Archon is működik)
- Raspberry Pi 4 / 5 (Raspberry Pi OS, 64 bit): [aqulify_2.2.0-1.pi1_arm64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.2.0/aqulify_2.2.0-1.pi1_arm64.deb) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.2.0/aqulify_2.2.0-1.pi1_arm64.deb.sha256)) · útmutató: `docs/pi.md`
- Android-távirányító (Android 8+): [Aqulify-Remote-1.0.0.apk](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.2.0/Aqulify-Remote-1.0.0.apk) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.2.0/Aqulify-Remote-1.0.0.apk.sha256)); aláíró tanúsítvány SHA-256: `cf97c16a47e3ea1486f901c818e8478d724fba6f8d4af52e223112c171e3b1f5`
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

- **DSD.** A DSD-fájlok (.dsf, .dff) lejátszhatók. Kizárólagos módban natívan, DoP-pal is a DAC-ra küldhetők (Windows, Linux); a beállítás alapból ki van kapcsolva, bekapcsoláskor figyelmeztet. Ha a DAC nem fogadja el, a lejátszás PCM-re alakítva szól.
- **Kizárólagos mód Linuxon és macOS-en.** Linuxon közvetlen ALSA-kimenet, macOS-en hog mode, mindkettő a DSP-lánccal. Kizárólagos módban a számok közti váltás kattanásmentes.
- **Telefonos távirányító.** Új Távirányító panel QR-kódos párosítással; Bluetooth-tartalék Windowson, ha a Wi-Fi nem éri el a gépet; párosítás kijelző nélkül: `aqulify-engine --pair`.
- **Új DSP-modulok.** Loudness és Stereo Tools; a mélyvágás a Bass Enhancer előtt fut, így a hallható tartomány alatti zörejből nem keletkezik felharmonikus.
- **Raspberry Pi.** arm64 csomag (`tools/pi/pi_deb_build.sh`) és választható, visszavonható rendszerhangoló (`aqulify-tune`); útmutató: `docs/pi.md`.
- **Felület.** Hifi-előlap stílusú vezérlők, egyszerűbb vízesés-fokozatok.
### Újdonságok (2.1.7)

**Letöltés (2.1.7):**
- Windows 11: [Aqulify-Setup-2.1.7.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.7/Aqulify-Setup-2.1.7.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.7/Aqulify-Setup-2.1.7.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-2.1.7-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.7/Aqulify-2.1.7-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.7/Aqulify-2.1.7-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-2.1.7.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.7/Aqulify-Linux-2.1.7.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.7/Aqulify-Linux-2.1.7.tar.gz.sha256))
- Fedora: [aqulify-2.1.7-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.7/aqulify-2.1.7-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_2.1.7-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.7/aqulify_2.1.7-1_amd64.deb) · Arch: [aqulify-2.1.7-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.7/aqulify-2.1.7-1-x86_64.pkg.tar.zst)
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

- **23 nyelv.** A felület 23 nyelven érhető el (18 új nyelv: német, olasz, holland, lengyel, orosz, portugál, román, görög, török, finn, dán, norvég, svéd, héber, japán, koreai, cseh, ukrán). A nyelv a fejléc nyelvválasztójából állítható.
- **Modulnevek nyelvfüggők.** A modulfülek és kártyacímek (Equalizer, Crossfeed, Convolver, Limiter, Bass Enhancer, Mono, Autogain, Magic Touch) nyelvváltáskor átállnak.
- **Lejátszósáv és zenetár 23 nyelven.** A telefonos lejátszósáv és a zenetár szövegei minden támogatott nyelven megjelennek.
### Újdonságok (2.1.6)

**Letöltés (2.1.6):**
- Windows 11: [Aqulify-Setup-2.1.6.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.6/Aqulify-Setup-2.1.6.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.6/Aqulify-Setup-2.1.6.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-2.1.6-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.6/Aqulify-2.1.6-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.6/Aqulify-2.1.6-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-2.1.6.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.6/Aqulify-Linux-2.1.6.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.6/Aqulify-Linux-2.1.6.tar.gz.sha256))
- Fedora: [aqulify-2.1.6-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.6/aqulify-2.1.6-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_2.1.6-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.6/aqulify_2.1.6-1_amd64.deb) · Arch: [aqulify-2.1.6-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.6/aqulify-2.1.6-1-x86_64.pkg.tar.zst)
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

- **Kimenet menü.** A menü kis ablakban is görgethető, és a „most szól” sáv már nem takarja el az alját (Windows, Linux, macOS).
- **Hangkártyák neve a felület nyelvén.** A Kimenet menüben és a „Kimenetek” fülön a hangkártya a rendszer szerinti nevével jelenik meg (Linuxon a PipeWire leírása, macOS-en a Core Audio neve), a fajtája („Hangszóró”, „USB”, „HDMI”, „Bluetooth”) a választott nyelven; a nyers azonosító a buboréksúgóban.
- **Saját ablakikon Linuxon.** Waylanden (pl. KDE Plasma) a felület ablaka az Aqulify ikonját mutatja a Wayland általános ikonja helyett. A `bash install.sh` menübejegyzése `io.github.szorgos.Aqulify.desktop` néven készül (a régi `aqulify.desktop` törlődik). A linkek megnyitása Linuxon javítva.
- **Javítás: hangkártya választása a Kimenetek fülön.** A háttérben érkező állapotfrissítés nem írja felül a választást, és nem zárja be a nyitott listát.

### Újdonságok (2.1.5)

**Letöltés (2.1.5):**
- Windows 11: [Aqulify-Setup-2.1.5.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.5/Aqulify-Setup-2.1.5.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.5/Aqulify-Setup-2.1.5.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-2.1.5-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.5/Aqulify-2.1.5-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.5/Aqulify-2.1.5-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-2.1.5.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.5/Aqulify-Linux-2.1.5.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.5/Aqulify-Linux-2.1.5.tar.gz.sha256))
- Fedora: [aqulify-2.1.5-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.5/aqulify-2.1.5-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_2.1.5-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.5/aqulify_2.1.5-1_amd64.deb) · Arch: [aqulify-2.1.5-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.5/aqulify-2.1.5-1-x86_64.pkg.tar.zst)
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

- **Frissítés és letöltés (Windows).** A frissítés és az Equalizer APO letöltési megszakítása szálbiztos (`std::atomic<bool>`), és 15 másodperces időkorlát védi a folyamatot a megakadt hálózati kapcsolatok ellen.
- **Kiadási csomagellenőrzés (Linux).** A kiadási munkafolyamat automatikusan ellenőrzi a Debian (`deb`) és Arch csomagok elkészültét, és figyelmeztetést ad a kiadás összesítőjében, ha valamelyik disztribúciós csomag hiányzik.
- **Tesztek és stabilitás.** Megbízhatóbbá vált a több kimenetet vizsgáló élő felületi teszt, valamint a kezelőfelület menüpont-elnevezései pontosítva lettek az asztali környezetekhez.

### Újdonságok (2.1.4)

**Letöltés (2.1.4):**
- Windows 11: [Aqulify-Setup-2.1.4.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.4/Aqulify-Setup-2.1.4.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.4/Aqulify-Setup-2.1.4.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-2.1.4-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.4/Aqulify-2.1.4-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.4/Aqulify-2.1.4-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-2.1.4.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.4/Aqulify-Linux-2.1.4.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.4/Aqulify-Linux-2.1.4.tar.gz.sha256))
- Fedora: [aqulify-2.1.4-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.4/aqulify-2.1.4-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_2.1.4-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.4/aqulify_2.1.4-1_amd64.deb) · Arch: [aqulify-2.1.4-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.4/aqulify-2.1.4-1-x86_64.pkg.tar.zst)
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

- **Tálcaikon Linuxon.** A motor tálcaikont kap a KDE/Plasma tálcán (GNOME-on az AppIndicator-kiterjesztéssel), jobb klikkes menüvel: *Megnyitás* és *Kilépés*. Bal klikkel a felület nyílik meg. A tálcaikon a motorhoz tartozik, így háttérbe zárt állapotban is látszik és leállítható. A „Tálcára/háttérbe” zárás újra elérhető, ha van tálcagazda.
- **Javítás: indításkori visszaállítás.** A felület csatlakozáskor nem tolta vissza a saját, régi beállítását a motorba. Az alapállapot most tényleg kikapcsolt modulokkal indul, a visszaállítás pedig a mentett láncot élesíti, és a kapcsolók ezt mutatják.
- **Asztali menü (Linux).** Az Aqulify indítóikonjának *Stop Aqulify* műveletével a motor leállítható.

### Újdonságok (2.1.2)

**Letöltés (2.1.2):**
- Windows 11: [Aqulify-Setup-2.1.2.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.2/Aqulify-Setup-2.1.2.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.2/Aqulify-Setup-2.1.2.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-2.1.2-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.2/Aqulify-2.1.2-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.2/Aqulify-2.1.2-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-2.1.2.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.2/Aqulify-Linux-2.1.2.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.2/Aqulify-Linux-2.1.2.tar.gz.sha256))
- Fedora: [aqulify-2.1.2-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.2/aqulify-2.1.2-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_2.1.2-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.2/aqulify_2.1.2-1_amd64.deb) · Arch: [aqulify-2.1.2-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.2/aqulify-2.1.2-1-x86_64.pkg.tar.zst)
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

- **Indításkori visszaállítás.** A motor a legutóbbi működő láncot, a több kimenetet és a haladó hangkimenet-beállításokat állítja vissza. Alapból indításkor megkérdezi, mit állítson vissza (a három rész külön jelölhető); a „Mindig ezt válaszd” jelöléssel a kérdés elmarad. A mód (Kérdezzen / Mindig állítsa vissza / Soha ne állítsa vissza) a *Kimenet* menüben módosítható. Kérdezés közben a motor alapállapotban marad.
- **Forrás-követés ébren tartással (Linux).** Ha az ébren tartás be van kapcsolva, új külső hangfolyam indulásakor rövid időre (kb. 1,5 s) szünetel, hogy a PipeWire át tudjon váltani a forrás mintavételére (pl. 44,1 kHz-es Tidal-szám). A szünet nem minden kliensnél elég, ha az a streamet nyitva tartja.
- **Kilépés:** Linuxon az utolsó beállítás a mentésben marad.
- **Frissítés az alkalmazásból.** Az Aqulify jelzi, ha új verzió érhető el: naponta legfeljebb egyszer kérdez a GitHubtól, azonosító nélkül (a *Kimenet* menüben kikapcsolható, vagy kézzel is kereshető). **Windowson** egykattintásos frissítés: a telepítő letöltése, ellenőrzőösszeg-ellenőrzés, majd telepítés. **macOS-en** a lemezkép letöltése és ellenőrzése után megnyílik. **Linuxon** a telepítési módnak megfelelő parancsot mutatja (csomagkezelő vagy install.sh). Windowson a plugin kilépéskor alapállapotra vált, az utolsó lánc a `last_params.bin`-ben marad és indításkor visszaáll.

### Újdonságok (2.1.1)

**Letöltés (2.1.1):**
- Windows 11: [Aqulify-Setup-2.1.1.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.1/Aqulify-Setup-2.1.1.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.1/Aqulify-Setup-2.1.1.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-2.1.1-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.1/Aqulify-2.1.1-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.1/Aqulify-2.1.1-macOS.dmg.sha256))
- Linux (bármely disztribúció, ash install.sh): [Aqulify-Linux-2.1.1.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.1/Aqulify-Linux-2.1.1.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.1/Aqulify-Linux-2.1.1.tar.gz.sha256))
- Fedora: [aqulify-2.1.1-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.1/aqulify-2.1.1-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_2.1.1-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.1/aqulify_2.1.1-1_amd64.deb) · Arch: [aqulify-2.1.1-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.1/aqulify-2.1.1-1-x86_64.pkg.tar.zst)
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

- **Hangerő kizárólagos módban, választható (Windows).** A Kimenet menü „Beépített lejátszó” részében a „Hangerő kizárólagos módban” beállítás szerint a csúszka alapból digitálisan, a lejátszó végén szabályoz: a DAC saját hangereje nem változik, 100%-nál a jel bitpontos. Választható a DAC hardveres hangereje is, ha a driver a kizárólagos módban is alkalmazza. Ha az eszköz hangerejét nem lehet olvasni, a program digitálisra vált, és nem marad csendben hatástalan csúszkával.
- **Változás a 2.1.0-hoz képest:** a 2.1.0-ban a hardveres hangerő volt az alapértelmezett, ha az eszköz jelezte. 2.1.1-től az alapértelmezés a digitális, mert az mindig hat; a hardveres út akkor működik, ha az illesztőprogram kizárólagos módban is alkalmazza a hangerőt (ez eszközönként eltérhet, érdemes kipróbálni).
- A hangerő csak csökkenteni tud: 100%-nál a jel érintetlen, a limiter és a DSP-modulok változatlanul működnek.

### Újdonságok (2.1.0)

**Letöltés (2.1.0):**
- Windows 11: [Aqulify-Setup-2.1.0.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.0/Aqulify-Setup-2.1.0.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.0/Aqulify-Setup-2.1.0.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-2.1.0-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.0/Aqulify-2.1.0-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.0/Aqulify-2.1.0-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-2.1.0.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.0/Aqulify-Linux-2.1.0.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.0/Aqulify-Linux-2.1.0.tar.gz.sha256))
- Fedora: [aqulify-2.1.0-1.fc45.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.0/aqulify-2.1.0-1.fc45.x86_64.rpm) · Debian / Ubuntu: [aqulify_2.1.0-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.0/aqulify_2.1.0-1_amd64.deb) · Arch: [aqulify-2.1.0-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.1.0/aqulify-2.1.0-1-x86_64.pkg.tar.zst)
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

- **Kizárólagos mód (WASAPI exclusive) a beépített lejátszónak, Windowson.** A Kimenet menü „Beépített lejátszó” részében kapcsolható (alapból ki). A lejátszó egyedül használja a hangkártyát: a Windows keverője és az Equalizer APO kimarad, a fájl a saját mintavételén szól, a teljes DSP-lánc a programban fut, ugyanazokkal a beállításokkal. A formátumot magától választja (32 bit float, 32, 24 vagy 16 bit); ha az eszköz foglalt, nem engedélyezett vagy nem támogatja a fájl mintavételét, megosztott módban szól tovább, és a felület kiírja az okát. Lejátszás közben is átkapcsolható. Amíg így szól, más programok nem hallhatók ugyanazon az eszközön.
- **Hangerő kizárólagos módban:** ha a hangkártyának van hardveres hangereje, a csúszka azt állítja; ha nincs, a lánc végén digitálisan (a dither előtt) szabályoz.
- **Vízesés, mérők, Magic Touch** kizárólagos módban is működnek, a lejátszó saját jeléből.
- **Jelút (Hangkimenet, haladó):** Windowson is látszik a lejátszó útja: kizárólagos vagy megosztott mód, a kimenet formátuma, és hogy bitpontos-e (ha nem, miért: DSP, ReplayGain, digitális hangerő vagy kisebb bitmélység).

### Újdonságok (2.0.9)

**Letöltés (2.0.9):**
- Windows 11: [Aqulify-Setup-2.0.9.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.0.9/Aqulify-Setup-2.0.9.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.0.9/Aqulify-Setup-2.0.9.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-2.0.9-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.0.9/Aqulify-2.0.9-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.0.9/Aqulify-2.0.9-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-2.0.9.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.0.9/Aqulify-Linux-2.0.9.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.0.9/Aqulify-Linux-2.0.9.tar.gz.sha256))
- Fedora: [aqulify-2.0.9-1.fc44.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.0.9/aqulify-2.0.9-1.fc44.x86_64.rpm) · Debian / Ubuntu: [aqulify_2.0.9-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.0.9/aqulify_2.0.9-1_amd64.deb) · Arch: [aqulify-2.0.9-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.0.9/aqulify-2.0.9-1-x86_64.pkg.tar.zst)
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

- **Új nyelvek: spanyol, francia és kínai (egyszerűsített).** A felület, a lejátszósáv és a zenetár, a tálcamenü és az üzenetablakok, a Windows-telepítő, a macOS-alkalmazás és a Linuxos telepítő is öt nyelven szól. Az első indulás a rendszer nyelvén történik (pl. kínai rendszeren kínaiul), a nyelv a fejlécben váltható.
- **Csatornák és dither:** a bal és a jobb csatorna egymás mellett (keskeny ablakban egymás alatt), mindkettőben késleltetés, szint és polaritás. A dither külön részt kapott közérthető leírással: mit ad (a lánc pontossága a 16 / 24 bites kimeneten is megmarad, a halk részletek tisztán szólnak), a három mód röviden, és melyiket mikor érdemes választani.
- **Fejléc:** keskeny ablakban a márkanév és a verzió nem csúszik a nézetváltó alá; szűkülésnél a téma-választó és a motor állapota rövidül.
- **Hangkimenet (haladó):** a jelölőnégyzetes sorok hosszú felirata a négyzet mellett tördelődik.
- Angol felület: a több kimenet állapotában „dropouts: 1” (a hibás „1 dropouts” helyett).

### Újdonságok (2.0.8)

**Letöltés (2.0.8):**
- Windows 11: [Aqulify-Setup-2.0.8.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.0.8/Aqulify-Setup-2.0.8.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.0.8/Aqulify-Setup-2.0.8.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-2.0.8-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.0.8/Aqulify-2.0.8-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.0.8/Aqulify-2.0.8-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-2.0.8.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.0.8/Aqulify-Linux-2.0.8.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.0.8/Aqulify-Linux-2.0.8.tar.gz.sha256))
- Fedora: [aqulify-2.0.8-1.fc44.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.0.8/aqulify-2.0.8-1.fc44.x86_64.rpm) · Debian / Ubuntu: [aqulify_2.0.8-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.0.8/aqulify_2.0.8-1_amd64.deb) · Arch: [aqulify-2.0.8-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.0.8/aqulify-2.0.8-1-x86_64.pkg.tar.zst)
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

- **Hangkimenet (haladó)** a *Kimenet* menüben:
  - *Pufferméret* (automatikus vagy 64–4096 minta, ms-ban kijelezve), terhelés- és túllépésjelzővel. Linuxon és macOS-en.
  - *Mintavétel* (Linux): a rendszer beállítása, a forrást követő (44,1 kHz-es zene újramintavételezés nélkül, ha a hangkártya tudja) vagy rögzített; kilépéskor visszaáll.
  - *Újramintavételezés minősége* (Linux) a lejátszóhoz és a 2–4. kimenethez.
  - *Hangkártya ébren tartása* (Linux): nincs pattanás, a számok eleje nem vész el.
  - *Jelút*: bitpontos-e a lánc, puffer, a DSP saját késleltetése, becsült teljes késleltetés, terhelés, a lejátszott fájl és a kimenet mintavétele.
- **Csatornák és dither** (új modul): bal / jobb késleltetés (1 ms ≈ 34,3 cm), szint és polaritás a nem középen ülő hallgatónak; dither 16 vagy 24 bitre (TPDF vagy zajformált), csak ha a lánc módosítja a jelet. Több kimenetnél kimenetenként.
- **Hangerő a „most szól” sávban:** csúszka és némítás gomb; a kimeneti hangkártya hangerejét állítja (mint a rendszer hangerő-szabályzója, ahol van, hardveresen), így a DSP-lánc érintetlen marad. A telefonos távirányítóról is állítható.
- **Lejátszó:** ReplayGain szám vagy album szerint (előerősítés, túlvezérlés-védelem a csúcs-címkéből; FLAC, Ogg, Opus R128, MP3, WavPack), fájl betöltése memóriába lejátszás előtt.
- A mentett beállítások (params.bin, multiout.bin) az új formátumba kerülnek; a 2.0.7 több kimenetes beállítása megmarad.
- **Javítás (Linux):** a motor leálláskor összeomolhatott, ha a beépített lejátszó közben használatban volt (a 2.0.7-ben is). A „Bezárás” után így nem indult újra feleslegesen.
- **Javítás (Linux):** a beépített lejátszó jelzi a fájl mintavételét, így „A forrást követi” beállításnál a 44,1 kHz-es zene újramintavételezés nélkül szól. Ébren tartás mellett a csendes hangfolyam a lejátszás idejére szünetel (a hangkártya úgyis szól), utána visszakapcsol. Más programoknál ébren tartás mellett a mintavétel nem vált: ott a rögzített mintavétel a megoldás.

### Újdonságok (2.0.7)

**Letöltés (2.0.7):**
- Windows 11: [Aqulify-Setup-2.0.7.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.0.7/Aqulify-Setup-2.0.7.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.0.7/Aqulify-Setup-2.0.7.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-2.0.7-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.0.7/Aqulify-2.0.7-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.0.7/Aqulify-2.0.7-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-2.0.7.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.0.7/Aqulify-Linux-2.0.7.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.0.7/Aqulify-Linux-2.0.7.tar.gz.sha256))
- Fedora: [aqulify-2.0.7-1.fc44.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.0.7/aqulify-2.0.7-1.fc44.x86_64.rpm) · Debian / Ubuntu: [aqulify_2.0.7-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.0.7/aqulify_2.0.7-1_amd64.deb) · Arch: [aqulify-2.0.7-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.0.7/aqulify-2.0.7-1-x86_64.pkg.tar.zst)
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

- **Több kimenet – 2–4 hangkártya egyszerre (Linux és macOS):**
  - *Független zónák:* minden kimenet saját, teljes DSP-lánccal szól, így a két DAC-hoz eltérő fejhallgató- vagy szobaprofil importálható (AutoEq, REW, impulzusválasz). A fejléc „Szerkesztett kimenet” választójával minden modul külön állítható kimenetenként.
  - *Aktív keresztváltó (kísérleti, amíg a kimenetek időzítése nem mintapontos):* Linkwitz–Riley 12 / 24 / 48 dB/oktáv, 2–4 sáv; a sávok összege amplitúdóban egyenes.
  - Kimenetenként erősítés, késleltetés és polaritás. Induláskor kikapcsolva (a hangzás nem változik), a beállítás és a profilok megmaradnak; kihúzott hangkártya hangja nem kerül át máshová.
  - Linuxon PipeWire (egy ütemező, adaptív újramintavételezés), macOS-en Core Audio aggregált eszköz (sodródás-kiegyenlítés). Windowson még nem érhető el.
  - A kimenetek nincsenek mintapontosan összehangolva (Linuxon legfeljebb két quantum eltolódás); két hangkártyára osztott keresztváltónál az automatikus igazítás még fejlesztés alatt van.

### Újdonságok és javítások (2.0.6)

**Letöltés (2.0.6):**
- Windows 11: [Aqulify-Setup-2.0.6.exe](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.0.6/Aqulify-Setup-2.0.6.exe) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.0.6/Aqulify-Setup-2.0.6.exe.sha256))
- macOS 12+ (Apple Silicon és Intel): [Aqulify-2.0.6-macOS.dmg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.0.6/Aqulify-2.0.6-macOS.dmg) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.0.6/Aqulify-2.0.6-macOS.dmg.sha256))
- Linux (bármely disztribúció, `bash install.sh`): [Aqulify-Linux-2.0.6.tar.gz](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.0.6/Aqulify-Linux-2.0.6.tar.gz) ([sha256](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.0.6/Aqulify-Linux-2.0.6.tar.gz.sha256))
- Fedora: [aqulify-2.0.6-1.fc44.x86_64.rpm](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.0.6/aqulify-2.0.6-1.fc44.x86_64.rpm) · Debian / Ubuntu: [aqulify_2.0.6-1_amd64.deb](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.0.6/aqulify_2.0.6-1_amd64.deb) · Arch: [aqulify-2.0.6-1-x86_64.pkg.tar.zst](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/download/v2.0.6/aqulify-2.0.6-1-x86_64.pkg.tar.zst)
- Mindig a legújabb: [Windows](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe) · [macOS](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg) · [Linux](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)

- **Ablak bezárása:** a bezárás gombra az Aqulify megkérdezi, hogy a tálcára (macOS: menüsorra, Linux: háttérbe) kerüljön, vagy teljesen bezáródjon. Bezáráskor a motor leáll, és a hang visszaáll eredetire. A „Mindig ezt válaszd” jelölővel a kérdés elmarad; a választás a Kimenet menüben módosítható.
- **Alap állapot:** a program leállásakor és indulásakor minden modul ki van kapcsolva, így a bezárás és a gép újraindítása után sem változik a hangzás.
- **Mélyvágás:** a 10, 20 és 30 Hz mellett köztes 15, 25 és 35 Hz is választható.
- **EQ-grafikon:** induláskor a nézet mindig magától a görbéhez igazodik (az „Auto” illesztés bekapcsol). A kézi nagyítás vagy eltolás csak az adott futásra kapcsolja ki.
- **Borítónézet:** a bal alsó sarokból nyitott borítókép nem nagyul túl (legfeljebb a saját méretének másfélszerese, 440 px-ig), így a kis miniatűr sem mosódik el; a hátteret ugyanaz a kép tölti ki elmosva.
- **Verzió a hálózaton:** a hálózati távirányító a valódi verziót látja (eddig 2.0.0-t).

### Újdonságok és fejlesztések (2.0.5)

- **Frekvenciaskála:** a vízesés alatti alsó és felső határjelölő mostantól azonos, a látható színekhez igazodó küszöböt használ, így mély hangoknál nem nyílik szét.
- **Telepítő (Linux):** az `install.sh` ismét futtatható a kiadott csomagban, és a parancsok `bash install.sh` formát használnak.

### Fejlesztési irány
- A következő kiadások az 1.x változat csiszolására összpontosítanak: hibajavítások, pontosság és kezelhetőség.

### Változások (1.8.5)
- **8 audiofil színtéma a felületen:** a fejléc Téma gombjával (vagy a Beállításokban) 8 választható prémium téma érhető el: Stúdió Konzol, Braun / Dieter Rams, Japán Prémium Hifi és Brit Mastering, mindegyik Sötét és Világos változatban.
- **Dinamikus témaszínek a modulokon:** az EQ görbe, a Konvolver IR grafikon és a kivezérlésmérők követik a kiválasztott téma akcentusszínét.
- **Ergonómiai letisztítás:** az EQ szimmetrikus sávjai, a tördelés-mentes zoom- és gombsorok, valamint a 3D vízesés oldalsó vezérlői letisztultabb elrendezést kaptak; a fel-le nyilak eltűntek a számmezőkről a véletlen elgörgetés elkerülésére.
- **Vizualizáció:** első induláskor mindig megbízhatóan a 3. minőségi fokozat az alapértelmezett.

### Változások (1.8.4)
- **Kisebb videokártya-terhelés:** zene nélkül, a vízesés lecsengése után a felület nem rajzol (eddig csendben is folyamatosan, 60 kép/s-mal rajzolt). Új hang vagy bármilyen kezelés (kattintás, görgetés, billentyű) azonnal felébreszti.
- **Eltakart ablak:** ha az Aqulify ablakát más ablakok teljesen eltakarják, a vízesés nem rajzolódik (Windows és macOS). Ha az ablak látszik, de másik ablak az aktív, legfeljebb 30 kép/s.
- **Vizualizáció ki-be kapcsolója és 6 minőségi fokozat** (a vízesés fölötti sávban): 1 = 2D spektrum; 2–3 = 3D 30 kép/s; 4–5 = 3D 60 kép/s; 6 = 3D 60 kép/s túlmintavételezéssel (a legszebb kép, a legnagyobb terhelés). Alapértelmezett a 3. fokozat; kikapcsolva semmi nem rajzolódik. A korábbi „Takarékos” gomb helyett gyenge gépen a 4–6. fokozat az adott futásra magától 30 kép/s-ra vált.
- **Fedora:** a csomag frissítésekor a futó motor régebbi verzióról frissítve is újraindul.

### Változások (1.8.3)
- **Impulzusválasz-profilok:** a mappa importálásánál a WAV / IRS fájlok közül tetszőleges számú választható (eddig egyszerre csak egy), és mindegyikből profil lesz (🔊 jellel a profillistában). Azonos tartalmú fájlból csak egy profil készül. Egyetlen WAV importja után a profil rögtön meg is nyílik.
- **A profil kapcsolja a modulokat:** impulzusválasz-profil megnyitásakor a Konvolver bekapcsol, az EQ kikapcsol; EQ-profilnál az EQ kapcsol be, és a Konvolver mindig kikapcsol (eddig bekapcsolva maradhatott). A „nincs kiválasztva” impulzusválasz-profil után a Konvolvert is kikapcsolja.
- **Az impulzusválaszokat a motor tárolja** (Linux: `~/.config/aqulify/irs`, macOS: `~/Library/Application Support/Aqulify/irs`, Windows: `%APPDATA%\Aqulify\irs`), így újraindítás után is megvannak. Profil törlésekor az impulzusválasz is törlődik, ha más profil nem használja. Ha egy profil impulzusválasza hiányzik, a Konvolver kikapcsol, és a felület kéri a fájl újbóli importálását (nem szól a korábbi impulzusválasszal).

### Javítások (1.8.2)
- **A/B gomb:** az EQ, a Konvolver, a Bass Enhancer és a Mono fülén mindig látszik. Kikapcsolt modulnál halvány és nem nyomható, a súgója megmondja, hogy előbb a modult kell bekapcsolni (eddig ilyenkor eltűnt, és úgy tűnt, nincs A/B).
- **Konvolver:** a fül fejlécében egy be/ki kapcsoló maradt (a „Konvolver: KI (Bypass)” gomb ugyanazt tette, mint a mellette lévő KI/BE váltó). A vízesés fölötti gyorsgomb megmaradt.
- **Linux – egyparancsos telepítés:** a parancs a `~/Aqulify` mappába csomagol ki, így korábbi kicsomagolt példányok mellett sem akad el; `curl` nélkül `wget`-tel tölt le, hibás letöltésnél a telepítő nem indul. Frissítés ugyanazzal a paranccsal, eltávolítás: `~/Aqulify/uninstall.sh`.
- **Linux – ellenőrzőösszeg:** az állandó nevű `Aqulify-Linux.tar.gz.sha256` a saját fájlnevével készül, így a `sha256sum -c` ellenőrzés működik.

### Változások (1.8.1)
- **Mono – állítható határfrekvencia:** a mono-keverés felső határa 40 és 250 Hz között állítható (eddig fix 100 Hz; ez maradt az alapérték, így a mentett beállítás hangja nem változik). 80–120 Hz a szokásos; magasabb értéknél a hangszerek térhatása is szűkül. Alsó határ nincs: a legmélyebb sávot a mélyvágás kezeli.
- **A/B összehasonlítás a Bass Enhancerhez és a Monóhoz is:** ugyanúgy, mint az EQ-nál és a Konvolvernél: az eredeti és a feldolgozott hang között, hangerőre kiegyenlítve.
- **Mappa importálása:** a fájlok listája görgethető (sok fájlnál eddig csak az első néhány volt elérhető), egy kapcsolóval mind kijelölhető vagy mind kivehető, és az Importálás gomb mutatja a kijelölt profilok számát.
- **Linux – egyparancsos telepítés:** a README-ben egy terminálparanccsal letölthető és telepíthető a legújabb kiadás (`Aqulify-Linux.tar.gz`, állandó néven a kiadások mellett).

### Javítások (1.8.1)
- **Mappa importálása – nagy mappánál elveszhettek a profilok:** a motor a profilokat legfeljebb 2 MB-ig mentette (kb. 2500 AutoEq-profil); a nagyobb listát nem mentette el, és a következő indításkor a régi lista visszaállt. Most a határ 12 MB (kb. 15 000 profil), és ha egy import nem fér el, a felület megmondja, hány profil maradt ki.
- **2D spektrumnézet:** a skála alsó és felső frekvenciáját mutató jelek és a min / max felirat egy helyben álltak (a 3D nézetből maradtak). Most a 2D tengelyen követik a zenét.
- **Fejléc keskeny ablakban:** a program neve „A..”-ra rövidült, és összemosódott az ikonnal. Most a név mindig teljesen látszik, csak az alcím rövidül vagy tűnik el, és semmi nem csúszik egymásra.

### Változások (1.8.0)
- **EQ – a Decramp alapértéke Off (eddig x4):** az AutoEq a profilokat 44,1 kHz-es digitális szűrőkkel illeszti, és az Equalizer APO is így számol. Decramp nélkül az Aqulify pontosan ezt a görbét adja (0,01 dB-en belül). Az x4 a magas hangokat 5 kHz fölött 1–2 dB-lel átformálta, 48 kHz-en pedig a keskeny mély sávokat (pl. 30 Hz, Q4) kb. 1 dB-lel pontatlanabbá tette. Az x2–x4 továbbra is választható a kézzel rajzolt, magas hangokat érintő görbékhez. A már mentett beállítás nem változik.
- **EQ – a Decramp x6 / x8 megszűnt:** a mérések szerint keskeny mély sávoknál (pl. 30 Hz, Q4) több dB-lel eltértek a beállítottól, és az x4-hez képest nem adtak hallható előnyt. Választható: Off, x2, x3, x4. A korábban mentett x6 / x8 beállítás x4-ként töltődik be. (Ez pontosítja az 1.7.7-es bejegyzést is: a „legfeljebb kb. 0,2 dB” csak a széles mély polcra volt igaz.)
- **Felület – elrendezés:** az EQ grafikon alatti gombsor és a zoom-eszköztár egy sorban van; ha nem fér el, a feliratok fokozatosan rövidülnek (ikonok maradnak, a súgó is). A vízesés vezérlői ismét a háló két oldalán állnak, fentről lefelé szélesség szerint csökkenő sorrendben (a nézőpont és a folyásirány egy sorban); ha így sem férnek el, előbb tömörebb sorokkal, és csak kis ablakban kerülnek a vízesés fölé.

### Javítások (1.8.0)
- **EQ FIR módban, bekapcsolt Decramp mellett:** a motor a valódinál jóval nagyobb késleltetést jelzett (48 kHz-en x4-nél 128 ms-ot a valódi 32 ms helyett). Emiatt az EQ A/B összehasonlításánál az eredeti jel később szólt, mint a feldolgozott, és váltáskor időugrás hallatszott; a modulváltáskor kivárt csend is hosszabb volt. Most a jelzett késleltetés a valódi.
- **Burn-in – biztonság:** futás alatt az Autogain is kikapcsol (eddig felhúzhatta a −30 dBFS-es zajszintet). Ha a felület futás közben bezárul, a következő indításkor a modulok visszaállnak a futás előtti állapotba. Csak a gép alvását tiltja, a kijelző elalhat; Linuxon a tiltás a felület kilépésekor (összeomláskor is) magától megszűnik. A −18 dBFS-es csúcskorlát lágy, nem vág.
- **Takarékos mód:** az automatikus bekapcsolás csak az adott futásra szól (nem marad meg), és csak az aktív ablakban mér; 75 Hz-es kijelzőn nem kapcsol be tévesen.
- **Mappa importálása:** a WAV impulzusválaszokat a lista csak a fejlécükből olvassa, nagy mappánál is gyors.
- **Windows – közös memória:** az Autogain óta a plugin és a motor közös beállítás-szerkezete bővült, de a verziója nem változott: egy régi plugin és egy új motor (pl. frissítéskor, a hangszolgáltatás újraindítása előtt) rossz beállítást olvashatott. A verzió most léptetve; a fordítás ellenőrzi, hogy ez legközelebb ne maradhasson el.
- **Fordítás – nincs több „fast-math”:** Apple Silicon-on (macOS, clang) a gyorsított lebegőpontos fordítás egy tesztben elhagyta a Bass Enhancer két beállításának beírását, így a modul nem működött. Ugyanez a kapcsoló a hibás (NaN) beállítások kiszűrését is kiiktatta. Mostantól minden pontos lebegőpontos szabályokkal fordul. A hangzás nem változik (a mért kimenet bitre azonos), a CPU-igény kb. 3 %-kal nagyobb (egy magon 0,86 % helyett 0,89 % a teljes lánccal).
- **Linux – régi motor fut az új felület mellett („v1.7.7 · motor v1.6.3”):** ez akkor fordul elő, ha a gépen a saját telepítős (`install.sh`, `~/.local`) és a csomagból telepített (Fedora / COPR, `/usr`) változat is fent van. A saját telepítés szolgáltatása elsőbbséget kap, ezért annak a régi motorja indul. Most:
  - eltérő verziónál a felület megnevezi a futó motort (az elérési útját), és leírja a teendőt;
  - az `install.sh` figyelmeztet, ha csomagos telepítés is van a gépen;
  - a Fedora-csomag frissítéskor újraindítja a futó motort (eddig a régi a következő bejelentkezésig futott).

### Újdonságok (1.7.9)
- **Mono és mélyvágás (új modul):** 10 / 20 / 30 Hz-es, 24 dB/oktávos mélyvágás, és 0–100 %-os mono-keverés 100 Hz alatt. A középső csatorna nem változik. Alapból ki.
- **Autogain (új modul, kísérleti):** az EBU R128 rövid távú (3 s-os) hangosságát a megadott célszintre igazítja (alapból −18 LUFS, legfeljebb ±6 dB, kb. 1 dB/s sebességgel). A konvolver után, a limiter előtt működik. Alapból ki; a hallgatói tesztje még hátravan.
- **Burn-in (fejhallgató-bejárató):** rózsaszín, barna és fehér zaj, −30 dBFS átlagszint és −18 dBFS csúcskorlát, 20 Hz-es felüláteresztővel, 10 másodperces be- és kifutással, 1 perc csenddel 10 percenként. Futás alatt az EQ, a Convolver és a többi modul kikapcsol, utána visszaáll. A gépet ébren tartja (Windows; Linuxon systemd-inhibit). Kárfelelősség-kizárással használható.
- **Mappa importálása:** több EQ-profil vagy egy mappa egyszerre; csak a használható fájlok jelennek meg. IR-fájl importálásakor a Convolver bekapcsol, az EQ kikapcsol.
- **EQ és Konvolver:** egyszerre csak az egyik lehet bekapcsolva. Mindkettőnél A/B összehasonlítás van: az eredeti és a feldolgozott hang között hangerő-kiegyenlítéssel.
- **Modulok be/ki kapcsolója:** kétállású váltó, a kiemelés oldalra csúszik. Az EQ fülön külön be-/kikapcsoló gomb van.
- **EQ grafikon:** automatikus függőleges illesztés („Auto” gomb), importkor és profilbetöltéskor.
- **Takarékos mód gyenge gépeken:** a spektrum 30 Hz-en frissül, automatikus észleléssel és kézi kapcsolóval.
- **2D spektrumnézet:** a 3D vízesés helyett is választható, WebGL nélkül is fut.

### Javítások (1.7.9)
- **Magic Touch:** kikapcsoláskor a diagnosztikai táblázat halványan megmarad, és nincs görgetési ugrás.

### Újdonságok (1.7.8)
- **Magic Touch – „Bátor” tartomány:** az intenzitás 200 %-ig állítható. 100 % fölött a hatás fokozatosan erősebb, és jó minőségű felvételen is hallható; 100 %-ig a hangzás nem változott. A hangerő-kiegyenlítés és a védelmek (zaj, élesség, sziszegés) ott is működnek, a javító funkciók (zúgás, kattanás, zaj) nem erősödnek.

### Javítások (1.7.8)
- **Windows – szünet a lejátszásban:** néhány perc csend után megjelent a narancssárga „A hangfeldolgozás nem fut…” figyelmeztetés, pedig nem volt hiba: szünetben az Equalizer APO leállítja a hangfolyamot, és vele az Aqulify hangfeldolgozását is, lejátszáskor pedig magától újraindítja. Most szünetben nincs figyelmeztetés, csak a jelvény mutatja: „Készenlét – nincs lejátszás”. Figyelmeztetés akkor jelenik meg, ha szól a zene, de a hangfeldolgozás nem indul el; ha a hang olyan eszközön szól, amelyen nincs bekapcsolva az Equalizer APO; vagy ha nincs elérhető lejátszóeszköz (pl. kihúzott hangkártya).

### Javítások (1.7.7)
- **Windows – új hangeszköz (pl. USB hangkártya):** bedugás után a Windows az új eszközre váltja a hangot, de az Equalizer APO csak azokon az eszközökön fut, amelyeken a Configuratorában bekapcsolták, így ott az Aqulify hangfeldolgozása sem működött. A felület eddig félrevezető hibaüzenetet írt (frissítési hibára utalt). Most megnevezi az eszközt, és azt is, amelyiken eddig működött a hangfeldolgozás, és egy gombbal megnyitja az Equalizer APO Configuratort: ott be kell jelölni az új eszközt, majd újraindítani a gépet. A régi eszközre visszaváltva a hangfeldolgozás magától folytatódik, mint eddig.
- **EQ – Decramp x6 / x8:** ezekben az állásokban a mélyek eltértek a beállítottól: 48 kHz-en egy 105 Hz-es, +6 dB-es mély polc x8-nál 20 Hz-en +6,8 dB-t adott, x6-nál +5,5 dB-t. Emiatt a görbe is megváltozott, és az automatikus preamp miatt a hang halkabb lett. Az Off és x4 közötti állásokat ez nem érintette.
  - *Oka:* az LSP Parametric Equalizer float pontossággal számolja a szűrők együtthatóit, ami 288 / 384 kHz-es belső mintavételnél a mély frekvenciákon már pontatlan. Ez az LSP eredeti viselkedése, ezért az **EasyEffectsben is így működik**, mert ugyanezt az equalizert használja (az LSP jelenlegi forráskódjában is így számol).
  - *Javítás:* az Aqulify az APO (DR) szűrőket (ezeket hozza létre az AutoEq és az Equalizer APO import) most double pontossággal számolja: az eltérés x6 / x8-nál legfeljebb kb. 0,2 dB, Off és x4 között nem változik semmi. A többi szűrőmódnál (RLC, BWC, LRX) x6 / x8 mellett továbbra is lehet néhány tized dB eltérés.
  - x6 / x8 állásban a vízesés jobb felső sarkában figyelmeztetés jelenik meg. 44,1 / 48 kHz-en az x4 ajánlott: a magas hangoknál is elég, és pontos.

### Újdonságok (1.7.6)
- **Verziószám az ablak címsorában** (Windows, Linux, macOS), és a címsor színe is a felület témáját követi (sötét / világos).
- **3D vízesés:** a vezérlők a háló két oldalára kerültek, a szélesebb soroktól lefelé a keskenyebbekig, így nem takarják a grafikát. Ha az ablakban nem férnek el a háló mellett (keskeny ablak, oldal- vagy felülnézet), a vízesés fölötti sávba kerülnek.
- **Frekvenciatartomány-jelző:** az alsó jel a zene valódi legmélyebb hangját mutatja; basszusváltáskor és dobütésnél nem ugrik le a skála aljára, és a jelek fürgébben követik a zenét.

### Javítások (1.7.6)
- **Windows:** frissítés után a hangfeldolgozás csak a gép újraindításával indult el újra (a régi plugin a hangszolgáltatásban maradt). A telepítő most újraindítja a Windows hangszolgáltatását; ha a plugin mégsem fut, a felület tetején figyelmeztetés jelenik meg.
- **EQ profilok:** a nézet állítása (nagyítás, dB-tartomány) és az EQ mód váltása nem hoz létre „– módosított” profilt. Egy betöltött profil pontjainak kézi mozgatásakor az új profil „– egyedi” utótagot kap.
- **EQ grafikon:** a narancs késleltetés-görbe IIR módban is sima (eddig szögletes volt); kézzel felvett sávoknál, profil nélkül is látszik a görbe és a fogantyúk.
- **Modulfülek:** a kijelölés pontosan a kiválasztott fülön ül.
- **Felület:** ha a three.js nem tölthető be, a felület akkor is csatlakozik a motorhoz.

### Újdonságok (1.7.5)
- **Világos és sötét téma (Light & Dark Theme):**
  - **3 állású témaválasztó a fejlécben:** Választható *Rendszer* (a Windows, Linux vagy macOS témabeállítását követi valós időben), *Sötét* és *Világos* megjelenés.
  - **Finomhangolt audiofil színpaletta:** Világos módban elegáns tiszta kártyák és panelek, magas kontrasztú feliratok, mélytürkiz akcentusszín.
  - **Teljes grafikus illeszkedés:** A 3D vízesés Three.js háttere és rácsa, a frekvenciaskála, a 2D EQ vászon rácsvonalai és feliratai, a zoom információs panel és a Convolver impulzus-előnézet mind dinamikusan igazodnak a kiválasztott témához.

### Javítások (1.7.4)
- **EQ grafikon – késleltetés és fázis a mélyeken:** APO (DR) módú sávoknál (pl. AutoEq / Equalizer APO profiloknál), bekapcsolt decrampnál (alapérték: x4) a narancs késleltetés-görbe kb. 10–40 Hz között lépcsőzetesen ugrált (x4-nél kb. 0,8 ms-os, x8-nál akár 3 ms-os ugrásokkal), a fázis- és a dB-görbe kissé remegett. Ezt a grafikon számításának pontatlansága okozta: a hangfeldolgozás helyes volt, csak a kijelzés nem. A görbék mostantól simák, és pontosan a valódi hangfeldolgozást mutatják.

### Újdonságok (1.7.3)
- **Felületi animációk:**
  - **Gombsor csúszka (Tab Glider):** a modulválasztó gombsoron az aktív lekerekített négyzet finom lendülettel és átméretezéssel csúszik át a kattintott fül alá.
  - **Kezelőfelületek oldalra csúszása:** az alsó panelek (EQ, Crossfeed, Convolver, Limiter, Bass Enhancer, Magic Touch) között természetes, irányhelyes oldalra csúszó animációval és sima magasságkövetéssel vált a felület.

### Javítások (1.7.3)
- **EQ profil nélküli állapot:** ha nincs kiválasztva EQ profil, a 2D felületen nem látszanak félrevezető hullámos görbék vagy fogantyúk, hanem tiszta, egyenes 0 dB-es kék vonal fut. A legördülő menüben mindig elérhető a *- nincs kiválasztva -* opció, ami tiszta bypass alaphelyzetbe állítja az EQ-t.
- **Módváltás (IIR / FIR / FFT / SPM és Decramp):** a szűrési módok és decramp beállítások közötti váltás nem hoz létre szellemprofilokat (sem „Saját profil”-t, sem indokolatlan „– módosított” másolatot).

### Újdonságok (1.7.2)
- **Bass Enhancer:** a felület is az EasyEffectsét követi: mérő mutatja a keltett felharmonikusok szintjét, a Blend egész lépésekben állítható (−10: 3., +10: 2. felharmonikus). A hangzás és az alapértékek nem változtak, ezek eddig is az EasyEffectséi voltak.

### Javítások (1.7.2)
- **Crossfeed:** az előbeállítások közötti váltás nem kapcsolja be a modult; kikapcsolt modulnál a BE/KI gomb röviden felvillan.

### Újdonságok (1.7.1)
- **macOS (új):** Aqulify.app egy alkalmazásként Apple Silicon és Intel Macre (macOS 12-től), menüsor-ikonnal és saját ablakkal, ugyanazzal a DSP lánccal és felülettel. macOS 14.2-től a rendszerhangot illesztőprogram nélkül, a rendszerhang-rögzítési engedéllyel veszi át; régebbi rendszeren (vagy engedély nélkül) a BlackHole 2ch virtuális eszközzel működik. A kimenet a rendszer alapértelmezettje vagy a felületen választott eszköz. A fordítást és az indítást GitHub macOS gépen ellenőriztük; valódi Macen, hanggal még nem próbáltuk.

### Javítások (1.7.1)
- **Felület:** WebGL nélkül (pl. virtuális gépen vagy letiltott grafikus gyorsítással) a felület eddig betöltés közben leállt, és nem csatlakozott a motorhoz. Most működik; a 3D vízesés helyén ilyenkor üzenet látszik.
- **Windows:** AVX2 nélküli processzoron (pl. sok Pentium és Celeron, régebbi Intel és AMD) a Convolver használatakor leállt a motor, illetve az Equalizer APO-ba töltött plugin: a beépített FFTW könyvtár a teljes kódjában AVX2 utasításokat használt. Most SSE2-vel fordul, ami minden 64 bites processzoron megvan.
- **Felület ↔ motor:** egy épp nem olvasó felület (pl. háttérbe tett ablak) nem akasztja meg a motor kapcsolatait, és nem vesznek el a beállítások; egyszerre több felület is nyitva lehet, és az egyikben tett változtatás a többiben is megjelenik.

### Újdonságok (1.7.0)
- **Magic Touch:** új, automatikus és visszafogott hangszépítő modul a lánc elején, Linuxon és Windowson ugyanazzal a kóddal. Elemzi a lejátszott felvételt, és csak azt igazítja, ami hiányzik vagy zavaró; a kimenet hangossága megegyezik a bemenetével, rendben lévő felvételen a jel bitre érintetlen, 0 %-on a modul kimarad a láncból.
  - *Karakter:* Természetes, Meleg, Fényes, Tágas. *Tartalom:* Automatikus (felismeréssel), Zene, Beszéd, Archív felvétel.
  - *Helyreállítás:* az 50/60 Hz-es zümmögés eltávolítása, kattanásjavítás, zajcsökkentés.
  - Intenzitás csúszka, hangerőre kiegyenlített A/B összehasonlítás, részletes diagnosztika.
- **Új megjelenés:** sötét, „víz és fény” arculat türkiz kiemelőszínnel; beágyazott Inter és IBM Plex Mono betűtípus (hálózat nélkül is); egységes vonalas ikonok az emojik helyett; színesebb vízesés-skála a valódi zene szintjeihez igazítva (mélykék → ibolya → kék → türkiz → zöld → sárga → narancs → korall a csúcsokon); kitöltött csúszkák, új állapotjelvények és modulpontok. Linuxon a címsor, Windows 11-en a címsor színe is a felülethez igazodik, és a felület háttere már betöltés előtt is sötét.
- **Magyar és angol nyelv mindenhol:** a felület (nyelvválasztó a fejlécben, alapból a rendszer nyelve), Windowson a tálcamenü, az üzenetablakok, a telepítő és az eltávolító, Linuxon az `install.sh` / `uninstall.sh`, a menübejegyzés és a PipeWire kimenet neve.
- **3D vízesés:** a frekvenciaskála 0 Hz-től indul (eddig 10 Hz), a mély sávok saját, kb. 3 Hz felbontású elemzésből jönnek, így a „min” jel a zene valódi legmélyebb hangját mutatja, nem ragad a skála aljára; a háló első éle a skálán ül, és a skála a háló két széléig ér; az első sor alatt a sor színeit folytató függöny. Folyásirány: lefelé vagy felfelé, váltáskor a háló összeomlik és az új irányban újraépül. Trapézkorrekció gombokkal, mint a kivetítőnél. Felülnézetben a háló kitölti a sávot (spektrogram).
- **2D EQ grafikon:** függőleges nagyítás (±1 … ±48 dB, folyamatosan Ctrl+Shift+görgővel a kurzor magasságánál) és eltolás (húzás, Alt+görgő); az „Igazít” gomb egy kattintással mindent láthatóvá tesz, és jelzi, ha a görbe vagy egy sáv kilóg; a nézeten kívüli sáv a szélen nyílként látszik.

### Javítások (1.7.0)
- **Linux felület:** bezáráskor nem omlik össze a WebKit tartalomfolyamata (nincs core dump), és nem akad meg; a vízesés követi az ablak átméretezését, rejtett ablakban nem rajzol.
- **Windows:** a Feladatkezelőben helyes a felület neve (eddig „Aqulify felÃ¼let”).
- **EQ profilok:** az EQ mód váltása (IIR / FIR / FFT / SPM) nem hoz létre új profilt (eddig AutoEq profilnál „– módosított”, profil nélkül „Saját profil” készült); a választott módot az aktív profil megjegyzi.
- **Crossfeed:** előbeállítás választásakor a modul be is kapcsol (eddig csak értesítés kérte); a kiválasztott előbeállítás jelölése nem hasonlít a bekapcsolt állapotra. Kikapcsolt modul beállításakor a modul BE/KI gombja röviden felvillan.
- **EQ grafikon:** nagyításkor a késleltetés-görbe a rajzterületen belül marad, a nézeten kívül futó EQ-görbe a szélen szaggatott vonallal látszik, a nagyítás-felirat a görbék fölött is olvasható.

### Előkészítve (1.7.0)
- **64 bites ARM (Linux):** a motor és a tesztek keresztfordítással lefordulnak (`linux/toolchain-aarch64-linux-gnu.cmake`), a tesztek QEMU alatt sikeresek; az így talált Convolver-hiba (100 %-os IR-szélességnél nem volt pontosan érintetlen) javítva.

### Javítások (1.6.3)
- **Felület ↔ motor:** megszűnt a felület és a motor közötti folyamatos üzenetváltás (tétlen felületnél is kb. 23 EQ-üzenet másodpercenként). Ennek következményei is megszűntek: a kézi módosítás ismét mentődik az aktív profilba, AutoEq-profil módosításakor létrejön a „– módosított” profil, a motor pedig nyitott felület mellett is elmenti a beállításokat (`params.bin`).
- **Automatikus preamp:** az új sáverősítés és a hozzá tartozó preamp egyszerre lép életbe, profilváltáskor is (nincs rövid, előerősítés nélküli kiugrás).
- **EQ Bypass:** a preamp az EQ része, kikapcsolt EQ-nál nem hat – a Bypass az eredeti, érintetlen jelet adja.
- **Kattanásmentes váltás:** modul be/ki kapcsolásakor, EQ-mód, decramp, limiter túlmintavételezés és előretekintés váltásakor rövid le- és felúsztatás; a preamp változása 5 ms alatt történik. Egy másik modul kapcsolásakor a változatlanul futó (pl. FIR módú) EQ nem némul el.
- **Sávok:** sáv nélkül nincs hatástalan szerkesztőmező, csak útmutatás; az utolsó sáv is törölhető (ekkor az EQ kikapcsol); üres profil betöltése a sávlistát is üríti; a tartományon kívül beírt érték a mező tartományára áll be.
- **Import:** a formátumfelismerés és az importálás ugyanazt a feldolgozót használja; új típusok: NO, AP, BP és BW Oct megadás; a kikapcsolt (OFF) sorokat kihagyja, és kiírja, hány sort és miért hagyott ki.
- **Kijelzés:** motor nélkül a Limiter valós (kikapcsolt) állapotát mutatja; a Convolver nem ír ki nem létező IR-t; a Bass Enhancer „Alsó határ frekvencia” csúszkája csak bekapcsolt alsó határnál látszik; a preamp jelvény a mentett értéket mutatja; a késleltetés-tengely feliratai a görbéhez igazodnak; az előcsengés-jelzés minden EQ-bekapcsolásnál frissül; a limiter szintmérő csak 0 dBFS közelében piros; a Limiter fülön a választott túlmintavételezés látszik.
- **Vízesés és skála:** a vízesés másodpercenként 60 sort lép a monitor frissítésétől függetlenül; 44,1 kHz-en sem csúszik el a frekvenciaskála; a skála szélein a 10 másodperces szélsőértékek „min” / „max” jelölést kaptak.
- **Verzió:** a motor elküldi a verziószámát; ha eltér a felületétől (pl. félbemaradt frissítés), a fejléc mindkettőt mutatja.
- **Elrendezés:** szélesebb számmezők (Q, Gain, Preamp); 1000–1200 px széles ablakban a fejléc nem csúszik össze; alacsony ablakban (pl. 1000×640) a sávszerkesztő görgetés nélkül látszik.

### Újdonságok (1.6.2)
- **2D Grafikon Zoom & Pásztázás:** A 2D frekvenciameneti rajzterület mostantól finomhangolható zoommal és pásztázással rendelkezik (a sima egérgörgő funkciója érintetlenül megmaradt a szűrősávok Q-faktorának állítására):
  - **Függőleges dB skála:** Választható `±6 dB`, `±12 dB`, `±24 dB` és `±36 dB` nézet a tized-dB-es finomhangolásokhoz és mastering feladatokhoz.
  - **Vízszintes frekvencia zoom:** `🔍−` és `🔍+` gombok, valamint finom Zoom csúszka (1.0x – 5.0x nagyítás).
  - **Pásztázás (Pan):** Nagyított nézetben az egér bal gombjával üres területen húzva szabadon pásztázható a spektrum.
  - **Alaphelyzet (Reset):** `⟲` gombbal egyetlen kattintással visszaáll a normál teljes nézet.
  - **Ablakméret növelés:** `↕` gomb a grafikon rajzterületének megnövelésére (520 px magas nézet).
- **Független görbe-kapcsolók:** A kék EQ átviteli görbe, a narancssárga csoportkésleltetés és a zöld szaggatott fázisgörbe mostantól egyenként, tetszés szerint ki-be kapcsolható a vezérlősáv gombjaival. A megjelenítés kikapcsolása tisztán grafikai jellegű, a háttérben futó DSP motorra és a hangzásra garantáltan nincs hatással.
- **Finom Donate pulzálás:** A Támogatás (Donate) gomb diszkrét, percenként pontosan háromszor felvillanó halvány és lassú pulzáló animációt kapott.

### Újdonságok (1.6.1)
- **Tiszta indulás:** Telepítés és első indítás után minden modul alapból kikapcsolt (Bypass) állapotban van, a sávlista üres, így a hangzás teljesen érintetlen, nulláról indul.
- **Bővített frekvenciaskála:** A vízesés alatti skála mostantól 10 Hz – 24 kHz közötti tartományt fed le.
- **Gyorsabb frekvenciajelzők:** A zene sávszélességét mutató kék jelzések reakcióideje jelentősen gyorsult, azonnal és dinamikusan követik a lejátszott zenét.
- **Frekvencia-szélsőértékek kijelzése:** A skála két szélén kis diszkrét felirat mutatja az elmúlt 10 másodperc legmélyebb (Hz) és legmagasabb (kHz) mért frekvenciáját.
- **Fakítás csúszka:** A 3D vízesés telítettsége a jobb felső „Fakítás” csúszkával tetszés szerint lágyítható vagy teljesen fekete-fehérré tehető.
- **Fejléc finomhangolás:** A felső sáv háttere egységesen alkalmazkodik az ablak sötét tónusához, és megjeleníti a verziószámot (`v1.6.1`).

### Újdonságok (1.6.0) – az EasyEffects DSP könyvtárai
- **Equalizer:** LSP Parametric Equalizer (mint az EasyEffects-ben): IIR, FIR, FFT és SPM mód; sávonként 12 típus, RLC / BWC / LRX / APO szűrőmód és x1–x4 meredekség; decramp Off, x2, x3, x4, x6, x8 (44,1 kHz-hez viszonyítva). A görbét a motor számolja ugyanazokkal a szűrőkkel. Az AutoEq / APO import APO (DR) sávokat hoz létre; a korábbi profilok sávjai is APO (DR) módban töltődnek be, így a hangolásuk megmarad.
- **Limiter:** LSP Limiter: 12 mód, túlmintavételezés (True Peak is), dither, lookahead, attack, release, stereo link, gain boost, ALR, bemeneti és kimeneti erősítés.
- **Bass Enhancer:** Calf Bass Enhancer (amount, harmonics, scope, floor, blend, listen).
- **Crossfeed:** libbs2b: Bauer bs2b (700 Hz / 4,5 dB), Jan Meier (650 Hz / 9,5 dB), közeltéri stúdió (600 Hz / 3,5 dB).
- **Convolver:** zita-convolver (FFTW3), IR újramintavételezés SpeexDSP-vel, IR szélesség, autogain, dry / wet.
- A korábbi beállítások (params.bin) frissítéskor átkerülnek az új paraméterekre.

### Az 1.5.3 újdonságai
- **Javítva: crossfeed szint.** A középre kevert mély hangok eddig +3 dB-t kaptak (túlvezérlés, limiter-munka), a középhangok 1 kHz körül ~5,5 dB-t vesztettek. Most Bauer bs2b szerinti szűrés, mono jelre ~0 dB.
- **Frekvenciaskála:** jelek mutatják, milyen tartományt fog át a zene (alsó és felső határ, néhány másodpercig megmaradnak).

### Az 1.5.2 újdonságai
- **Linux:** a felület indításkor elindítja a motort, ha az nem fut (a csomag telepítése után így nem marad „Motor Offline”).
- **Linux:** sötét ablakcímsor a felület színeivel.

### Az 1.5.1 újdonságai
- **Fedora RPM csomag** minden kiadásnál (`aqulify-<verzió>.fc<NN>.x86_64.rpm`): `sudo dnf install ./aqulify-*.rpm`. Rendszerszintű telepítés menüvel, ikonnal, AppStream adatlappal (Discover / GNOME Szoftver) és automatikusan induló motorral.
- Előkészítve a Fedora COPR-tároló (automatikus frissítés `dnf`-fel és a Discoverből).

### Az 1.5.0 újdonságai – az AetherAudio új neve: Aqulify
- **Névváltás:** a program mostantól **Aqulify** (az „AetherAudio” nevet más hangszoftverek is használják). A GitHub-tároló címe nem változik.
- **Automatikus átállás frissítéskor:**
  - *Windows:* az `Aqulify-Setup.exe` eltávolítja a régi AetherAudio-t (futó program, Equalizer APO plugin sora – így nem fut két plugin egymás után –, parancsikonok, automatikus indítás), és átveszi a beállításokat, a konvolver IR-t és az EQ profilokat.
  - *Linux:* az `install.sh` leállítja és törli a régi `aetheraudio` szolgáltatást és programfájlokat; a `~/.config/aetheraudio` mappa első indításkor `~/.config/aqulify` lesz. Ha az AetherAudio volt az alapértelmezett kimenet, az Aqulify veszi át.
- A Windows „Programok és szolgáltatások” listájában most a valódi verziószám látszik (eddig tévesen 1.3.0).
- **Linux saját ablak:** a számmezők léptetőnyilai visszakerültek; a mezők szélesebbek és jobbra igazítottak, így a teljes érték látszik.

### Az 1.4.8 újdonságai
- **Linux saját ablak:** a számmezők (Freq, Gain, Q, Preamp stb.) értéke nem csúszik ki jobbra – a GTK léptetőgombok helyett görgővel és a fel/le nyilakkal lehet léptetni.
- **Nincs hatástalan gomb:** a profil átnevezése/törlése csak akkor látszik, ha van aktív profil; az utolsó EQ-sávnál a Törlés gomb láthatóan tiltott; a crossfeed profilgombok a késleltetést is átadják a motornak, és szólnak, ha a modul ki van kapcsolva.

### Az 1.4.7 újdonságai
- **Frekvenciaskála:** köztes feliratok (30, 300, 3k, 15k) és sűrűbb osztás 10–20 kHz között (12k, 14k, 15k, 16k, 18k).
- **Vízesés fejléc:** a jobb felső beállítások keskeny ablakban több sorba tördelnek, és nem takarják el a bal felső „Top-Strip 3D” feliratot; halvány sötét hátteret kaptak, így felülnézetben is olvashatók.

### Az 1.4.6 újdonságai
- **Frekvenciaskála a 3D vízesés alatt** (20 Hz – 20 kHz): a vízesés alsó éléhez igazodik, így a csúcsok frekvenciája leolvasható; a 3D és a felülnézetben látszik, oldalnézetben (ahol a frekvencia a mélységbe mutat) rejtve.

### Az 1.4.5 újdonságai
- **Javítva: „+ Új Sáv” gomb** – eddig nem csinált semmit. Az új sáv 0 dB-lel a legnagyobb üres frekvenciatartományba kerül (legfeljebb 32 sáv); dupla kattintással a görbén a kattintás helyére is tehetsz új sávot.
- **Javítva: EQ-görbe kirajzolása magas polcszűrőnél (high shelf)** – a felület hibás képlettel számolta, ezért a teljes kék görbe több tíz dB-lel lejjebb, gyakran a képen kívül látszott (a hangot nem érintette, a motor helyesen számolt). Most a görbe pontosan követi a sávok mozgatását.

### Az 1.4.4 újdonságai
- **Automatikus preamp:** induláskor 0 dB. Ha az EQ-görbe klippelne, a preamp magától a görbe csúcsához igazodik (visszavett kiemelésnél vissza is megy, legfeljebb 0 dB-ig), és a limiter bekapcsol. Importnál a fájlban megadott preamp pontosan megmarad; ha a fájlban nincs preamp, az automatika állítja be. A kézzel beírt vagy profilban mentett preamp addig marad, amíg az EQ nem klippel.

### Az 1.4.3 újdonságai
- **Linux telepítő csomag a kiadások között:** `AetherAudio-Linux-<verzió>.tar.gz` (kicsomagolás után `./install.sh`). Minden kiadás előtt a GitHub lefordítja és teszteli a Linuxos motort és a saját ablakos felületet.
- Előkészítve a Windows kódaláírás (SignPath Foundation); az aláírt kiadások a jóváhagyás után érkeznek.

### Az 1.4.2 újdonságai
- **Windows: saját ablak:** a felület saját WebView2 adatmappát használ (`%LOCALAPPDATA%\AetherAudio\WebView2`), és hiba esetén friss mappával újra megpróbálja. Így nem esik vissza böngészőre, ha a régi adatmappa nem írható. Ha a WebView2 mégsem indul, az Edge alkalmazásablaka nyílik meg (fülek és címsor nélkül), és az ok a `%LOCALAPPDATA%\AetherAudio\gui.log` fájlba kerül.
- **Linux:** ha a WebKitGTK ablak nem érhető el, Chromium alapú böngésző alkalmazásablaka nyílik; az `install.sh` kiírja a felület fordítási hibáját.

### Az 1.4.1 újdonságai
- **Limiter automatikusan:** ha egy importált (AutoEq, kézi) vagy betöltött EQ profilban negatív a preamp, a true peak limiter magától bekapcsol. Importkor a plafon -1,0 dBTP, a túlmintavétel 4x lesz. A preamp továbbra is pontosan a profilban megadott érték marad.

### Az 1.4.0 újdonságai
- **EQ profilok:** AutoEq importkor és kézi beállításkor automatikusan profil készül; az aktív profil neve a fejlécben látszik, a korábbi profilok újraindítás után is választhatók, átnevezhetők, törölhetők. Az importált AutoEq profil érintetlen marad, a kézi módosítás új profilba kerül.
- **Javítva:** az AutoEq import néha „nincs érvényes EQ sáv” hibát adott; betöltéskor az EQ most bekapcsol.
- **Javítva:** zenelejátszás közben a beállítások néha visszaugrottak egy korábbi állapotra (a felület és a motor közötti kapcsolat megszakadásakor). Újracsatlakozáskor a felület beállításai maradnak érvényben.
- Diszkrétebb előcsengés-jelzés FIR módban; nem blokkoló értesítések.
- Biztonság: a motort csak a saját felület vezérelheti; Linuxon biztonságos kimeneti eszközválasztás.
- **Támogatás:** az AetherAudio donateware – a fejléc „♥ Támogatás” gombjával önkéntesen támogathatod a fejlesztést (Revolut: @gergoqhg6).

### Windows 11
- **AetherAudio-Setup-*.exe**: telepítő (motor, Equalizer APO plugin, felület saját ablakban). Ha nincs Equalizer APO, felajánlja a letöltését; hangfeldolgozás csak vele működik, nélküle a program csak mér és megjelenít.
- A telepítő nincs digitálisan aláírva: a SmartScreen első indításkor figyelmeztethet (*További információ → Futtatás mindenképp*). Az ellenőrzőösszeg a `.sha256` fájlban.

### Linux (PipeWire)
- **AetherAudio-Linux-*.tar.gz**: kicsomagolás után `./install.sh` (Ubuntu/Debian, Fedora, Arch, openSUSE). Létrehoz egy „AetherAudio” kimeneti hangeszközt; a motor bejelentkezéskor magától indul, a felület saját ablakban (WebKitGTK) nyílik. Frissítéskor az új csomaggal futtasd újra az `./install.sh`-t.

Licenc: GNU GPL-3.0
