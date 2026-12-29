> **[English README](README.md)**

# Aqulify • Audiofil DSP rendszer Windowsra, macOS-re, Linuxra és Raspberry Pi-re

[![GitHub Release](https://img.shields.io/github/v/release/Szorgos/ee-phase-waterfall-analyzer?style=flat-square&color=blue)](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest)
[![Windows Download](https://img.shields.io/badge/Windows%2011-Telep%C3%ADt%C5%91%20(.exe)-0078D6?style=flat-square&logo=windows)](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe)
[![Linux PipeWire](https://img.shields.io/badge/Linux-PipeWire-FCC624?style=flat-square&logo=linux&logoColor=black)](https://github.com/Szorgos/ee-phase-waterfall-analyzer#telep%C3%ADt%C3%A9s-linuxon-egyetlen-parancsb%C3%B3l)
[![macOS](https://img.shields.io/badge/macOS-DMG-111111?style=flat-square&logo=apple)](https://github.com/Szorgos/ee-phase-waterfall-analyzer#-macos-verzi%C3%B3)
[![Támogatás](https://img.shields.io/badge/T%C3%A1mogat%C3%A1s-Revolut%20%40gergoqhg6-ff5c8a?style=flat-square&logo=revolut)](#-támogatás)
[![License: GPL-3.0](https://img.shields.io/badge/License-GPLv3-green.svg?style=flat-square)](https://www.gnu.org/licenses/gpl-3.0)

> ### 📦 **Gyors Letöltés Windows 11-re:**
> 👉 **[Aqulify-Setup.exe letöltése – mindig a legújabb kiadás](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Setup.exe)**  
> *(Telepítő: Aqulify motor tálcaikonnal, saját ablakos felület és az Equalizer APO plugin automatikus bekötése. Korábbi verziók és ellenőrzőösszegek: [Kiadások](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases).)*

---

Az **Aqulify** valós idejű hangfeldolgozó lánc zenehallgatáshoz: parametrikus EQ több mint 8 850 AutoEq fejhallgató-profillal, crossfeed, konvolver (szobakorrekció), bass enhancer és True Peak limiter az EasyEffects DSP könyvtáraival, valamint a **Magic Touch**, egy automatikus, visszafogott hangszépítő és helyreállító. A lejátszott jel valódi spektruma élő 3D vízesésen látszik, az EQ fázis- és csoportkésleltetés-görbéjével együtt. Linuxon PipeWire virtuális kimenetként, Windowson Equalizer APO pluginként, macOS-en menüsor-alkalmazásként működik. A felület 23 nyelven választható; a legújabb szövegek a magyar és az angol kivételével sok helyen még angolul jelennek meg. Ingyenes és nyílt forrású (GPL-3.0).

![Aqulify: élő 3D vízesés és parametrikus EQ egy AutoEq fejhallgató-profillal](docs/screenshots/aqulify-main.png)

---

### ✨ Filozófia

> *„A tökéletes transzparencia az, amikor a technika láthatatlanná válik, és csak a zene marad a térben.”*

> ℹ️ **Névváltás:** a program 1.4.8-ig **AetherAudio** néven futott. Mivel ezt a nevet más hangszoftverek is használják, **Aqulify** lett az új neve. A korábbi telepítés frissítéskor automatikusan átáll: a beállítások, az EQ profilok és a konvolver IR megmaradnak.

Az **Aqulify** ezt egyesíti a modern digitális jelfeldolgozással:
* **DSP:** az EasyEffects DSP könyvtárai (LSP, Calf, libbs2b, SpeexDSP, zita-convolver); IIR, FIR, FFT és SPM EQ mód.
* **Megjelenítés:** a 3D vízesés a lejátszott jel valódi spektrumát mutatja (a motor számolja); az EQ-görbe, a fázis és a csoportkésleltetés ugyanazokkal a szűrőkkel készül, amelyek a hangot feldolgozzák.

---

## 🎧 Főbb Képességek és Funkciók

1. **Élő 3D Akusztikai Vízesés & Spektrogram (Hardveres GPU gyorsítás / OpenGL / Direct3D):**
   * A motor valódi FFT spektruma (160 sáv, 0 Hz – 24 kHz: 10 Hz fölött közel logaritmikus, alatta lineáris tengelyen) 60 FPS gördüléssel. A mély sávok (75 Hz alatt) külön, kb. 3 Hz felbontású elemzésből jönnek, így a basszus nem kenődik szét a legalsó sávokig.
   * **GPU-gyorsítás a zene védelmében:** A 3D felületet a videokártya rajzolja (Linuxon OpenGL/Mesa, Windowson Direct3D backenddel a WebGL alatt); a rács pontjait és színeit a JavaScript számolja. A hangfeldolgozás ettől külön folyamatban fut. Gyengébb gépen az „Alacsony grafika” beállítás választható.
   * **Fakítás és testreszabás:** Állítható hőtérkép-fakítás csúszka (élénk színektől a lágy szürkeárnyalatig); időlépcsők: 60 / 120 / 180; nézőpontok: 3D izometrikus, oldalsó profil, felülnézet (a sávot kitöltő spektrogram); folyásirány: lefelé (az új sorok hátul indulnak) vagy felfelé (elöl, a skálánál), váltáskor összeomló és újraépülő animációval; trapézkorrekció gombokkal (a hátsó él keskenyebb vagy szélesebb, mint a kivetítőnél).
   * **Frekvenciaskála (0 Hz – 24 kHz):** A vízesés első éle a skálán ül, a skála a háló két széléig ér, így a csúcsok azonnal leolvashatók. A skála két szélén kis diszkrét felirat mutatja az elmúlt 10 másodperc legmélyebb (legalább fél másodpercig jelen lévő) és legmagasabb frekvenciáját, a gyors türkiz határolójelek pedig valós időben követik a hangsáv tartományát.
   * **Előcsengés (pre-ringing) jelzése:** FIR / FFT / SPM (lineáris fázisú) módban egy diszkrét felirat jelzi, hogy előcsengés lehetséges. Mértéke általában olyan kicsi, hogy a vízesésen alig látszik; a program nem nagyítja fel.

2. **EQ-görbe, fázis és csoportkésleltetés ($-\frac{d\phi}{d\omega}$):**
   * A görbét a motor számolja az LSP szűrőkkel (sávtípus, szűrőmód, meredekség, decramp szerint). FIR / FFT / SPM módban a fázis lineáris, a késleltetés a feldolgozás késleltetése. Motor nélkül a felület közelítő görbét rajzol (RBJ biquad; harang-, polc-, alul- és felüláteresztő sávokra).
   * Pontok húzása a görbén, egérgörgővel Q-állítás, dupla kattintással új sáv; a kijelölt sáv típusa, szűrőmódja, meredeksége, frekvenciája, gainje, Q-ja és (sáváteresztő / létra típusnál) sávszélessége állítható.

3. **8 850+ Fejhallgató AutoEq Profil Kereső & Kézi Importálás:**
   * **Valós AutoEq Adatbázis Integráció:** A Jaakko Pasanen-féle hivatalos AutoEq tároló több mint 8 850 fül- és fejhallgatójának (oratory1990, Crinacle, Rtings stb.) élő keresése és profil-letöltése közvetlenül a GitHubról egyetlen kattintással.
   * **Kézi import (fájl vagy beillesztett szöveg):** paraméteres szűrőlisták `Filter N: ON PK Fc … Hz Gain … dB Q …` formában (AutoEq ParametricEQ, Equalizer APO), PK / LS(C) / HS(C) / LP / HP / NO / AP / BP típusokkal (Q vagy BW Oct megadással) és `Preamp:` sorral. A kikapcsolt (OFF) és a nem támogatott sorokat kihagyja, és kiírja, hány sort és miért. A `GraphicEQ` sorokat (ha nincs parametrikus sáv) legfeljebb 10 parametrikus sávra alakítja. Nyers CSV frekvenciamenetet itt nem fogad; saját fejhallgatómérés (bal és jobb oszloppal is) a fejhallgatók összevetésénél tölthető be.
   * **EQ profilok:** AutoEq importkor és kézi beállításkor automatikusan profil készül; az aktív profil neve a fejlécben látszik, és a korábbi profilok újraindítás után is választhatók (tárolás: Linuxon `~/.config/aqulify/presets.json`, Windowson `%APPDATA%\Aqulify\presets.json`). Az importált AutoEq profil érintetlen marad: kézi módosításkor „– módosított” nevű saját profil készül.
   * **Automatikus preamp (dupla levonás nélkül):** Induláskor 0 dB. Ha az EQ-görbe klippelne, a preamp magától a görbe csúcsához igazodik (és a limiter bekapcsol). Ha az importált profil tartalmaz preampot, pontosan azt használja; ha nem, az automatika állítja be. A preamp az EQ része: kikapcsolt EQ-nál (Bypass) nem hat, így a Bypass az eredeti, érintetlen jelet adja.

4. **Kézi Mesterkapcsolók Minden Modulhoz (Ki/Bekapcsolható lánc):**
   * **Parametrikus EQ (LSP Parametric Equalizer):** legfeljebb 32 sáv, 12 szűrőtípus, RLC / BWC / LRX / APO szűrőmód, x1–x4 meredekség; IIR, FIR, FFT és SPM mód, decramp. FIR és FFT módban a mély sávok kezelése választható: „Pontos (javasolt)” vagy „Végig lineáris”.
   * **Crossfeed Szimulátor (libbs2b):** Bauer bs2b (700 Hz / 4,5 dB), Jan Meier (650 Hz / 9,5 dB) és közeltéri stúdió (600 Hz / 3,5 dB) profil, vagy egyedi vágási frekvencia (300–2000 Hz) és szint (1–15 dB).
   * **Convolver (zita-convolver):** IR (WAV/IRS) betöltés és előnézet, IR szélesség, autogain, dry / wet, bemeneti és kimeneti erősítés; az IR a lejátszás mintavételére konvertálódik (SpeexDSP). A feldolgozási késleltetés nem nő az IR hosszával; kettőhatvány blokkméretnél (pl. 256, 512, 1024) nincs többletkésleltetés, más blokkméretnél legfeljebb egy blokknyi (az IR saját késleltetése megmarad). Szobakorrekcióhoz mérésből tervezett korrekciós szűrőt tölts be (pl. egy szobamérő programból exportáltat), ne a szoba nyers impulzusválaszát.
   * **Limiter (LSP Limiter):** 12 mód, túlmintavételezés (True Peak is), dither, lookahead / attack / release, stereo link, gain boost, ALR, bemeneti és kimeneti erősítés; alapértelmezés: -1,0 dB küszöb, True Peak / 24 bit. Kikapcsolt limiternél csak a 0 dBFS feletti minták vágódnak le. A túlvezérlés ellen elsősorban a teljes EQ-görbéhez igazított előerősítés véd; a limiter biztonsági háló (negatív preampú profil importjakor vagy betöltésekor automatikusan bekapcsol), nem hallásvédelem.
   * **Bass Enhancer (Calf):** pszichoakusztikai hiányzó alaphang szintézis (amount, harmonics, scope, floor, blend, listen, bemeneti és kimeneti erősítés).
   * **Mono és mélyvágás:** mélyvágás 10 és 60 Hz között, 1 Hz-es lépésben (24 dB/oktáv, Butterworth; a beállított frekvencián −3 dB), és a mély hangok mono keverése egy állítható határfrekvencia (40–250 Hz) alatt.
   * **Csatornák és dither:** a bal és a jobb csatorna külön késleltetése (0–50 ms, 1 ms ≈ 34,3 cm), szintje (−24…+6 dB) és polaritása, ha a hallgató nem középen ül. Dither a hangkártya bitmélységére (16 / 24 bit): TPDF vagy zajformált. Csak akkor fut, ha a lánc módosítja a jelet; érintetlen jelnél a kimenet bitpontos. Több kimenetnél kimenetenként külön állítható.

5. **Magic Touch – automatikus, visszafogott hangszépítő:**
   * Elemzi a lejátszott felvételt, és csak azt igazítja, ami hiányzik vagy zavaró. A kimenet hangossága megegyezik a bemenetével; rendben lévő felvételen a jel bitre érintetlen.
   * **Karakter:** Természetes, Meleg, Fényes, Tágas. **Tartalom:** Automatikus (felismeréssel), Zene, Beszéd, Archív felvétel.
   * **Helyreállítás:** 50/60 Hz-es zümmögés eltávolítása, kattanásjavítás, zajcsökkentés.
   * Intenzitás csúszka, hangerőre kiegyenlített A/B összehasonlítás, részletes diagnosztika.

**Szoba és mérés (új az 5.5.0-ban):**
   * **3D szobatervező (kísérleti):** tetszőleges alakú szoba bútorokkal; számított mélyhang-görbe (20–300 Hz), hangsugarakkal számolt visszaverődések és próbaképpen felrakható csillapítók. Számítás, nem helyettesíti a mérőmikrofonos mérést.
   * **Mérések tára:** a régi szobamérések megmaradnak, kettő összevethető.

**Zenehallgatás (új az 5.5.1-ben):**
   * **Dalszöveg:** a zenével együtt halad, `.lrc` / `.txt` fájlból vagy a zenefájl címkéjéből; az internetről nem tölt le semmit.
   * **Egy fájlba mentett lemezek (CUE):** számonként látszanak, a számok szünet nélkül mennek át egymásba.
   * **Internetrádió:** Felfedezés ajánlott adókkal ország és műfaj szerint; a nem titkosított szegmentált (HLS) adás is szól.

**Hangformálás és nézetek (új az 5.6.0-ban):**
   * **Felharmonikusok:** halk kísérőhangok 3–5 sávban, hét kész hangulattal, vagy két csöves felépítés számított modelljével (nem egy konkrét erősítő hangja). Kikapcsolva a jel változatlan.
   * **Kompresszor:** a halk és a hangos részek különbségét csökkenti, egyben vagy 3–4 sávban; kész módok: Esti film, Háttérzene, Zajos hely.
   * **Spektrogram nézet:** az utolsó 15 másodperc felülnézetből; alapból rejtett, a Hangzás lap „…” menüjében kapcsolható be.
   * **Mért és célgörbe:** AutoEq-beállítás betöltésekor a mérés, a cél és a számított várható eredmény is a grafikonon van, ha az adatok elérhetők.
   * **Kép és hang (Linux):** a program jelzi a rendszernek a lánc késését, így a videólejátszó ehhez igazíthatja a képet. Windowson és macOS-en ez nincs megvalósítva.

**Videó és kényelem (új az 5.7.0-ban):**
   * **Videólejátszó (Windows és Linux; macOS-en és Raspberry Pi-n kísérleti):** koncertfelvételhez és filmhez. A hangja a teljes DSP-láncon megy át, így a fejhallgatóhoz betöltött beállítás erre is hat; a kép a hang késéséhez igazodik. Két felirat egyszerre, éjszakai mód, képbeállítások, részletismétlés, jelölések, külön hangfájl; kisablak Windowson és Linuxon. Külön videócsomag (libmpv) kell hozzá.
   * **Elalvásidőzítő, részletismétlés és jelölések** zenéhez is, átírható billentyűk.
   * **Megnyitás minden lapról,** filmek a Zenetár mappáiban, „Megnyitás ezzel” a fájlkezelőből (Windows és Linux).
   * **Rövidebb út böngészős videónál (Windows, macOS 14.2-től):** a lánc magától kis késésre vált (macOS-en a „Minden hang” mód nem vált rövidre).

6. **Több kimenet – 2–4 hangkártya egyszerre (Linux és macOS):**
   * **Független zónák:** minden kimenet saját, teljes DSP-lánccal szól. Például az egyik DAC-on fejhallgató a saját AutoEq-profiljával, a másikon hangsugárzó szobakorrekcióval (EQ vagy impulzusválasz). A fejlécben a **„Szerkesztett kimenet: 1 | 2 | …”** választóval döntöd el, melyik kimenetet állítod: minden modul (EQ, Konvolver, Crossfeed, Limiter, Bass Enhancer, Mono, Autogain, Magic Touch), minden profil és import arra a kimenetre vonatkozik.
   * **Aktív keresztváltó (kísérleti):** a közös lánc után a jel Linkwitz–Riley szűrőkkel (12 / 24 / 48 dB/oktáv) 2–4 sávra bomlik, és minden kimenet egy sávot kap (pl. mélynyomó és szatelitek). A sávok összege amplitúdóban egyenes.
   * Kimenetenként erősítés, késleltetés (a hangsugárzók távolságához, cm-ben is kijelezve) és polaritás.
   * **Beállítás:** *Kimenetek* fül → bekapcsolás → a 2–4. kimenet hangkártyája a listából. Induláskor a mentett keresztváltó kérdés nélkül visszaáll, kivéve, ha a visszaállítást kikapcsoltad; a független zónák a visszaállításig kikapcsolva maradnak. A beállítás és a kimenetek profiljai megmaradnak. Ha a 2–4. kimenet hangkártyáját kihúzod, az a kimenet elnémul, és nem szól máshol. Linuxon és macOS-en bekapcsolt keresztváltónál a fő hangkártya kihúzásakor minden kimenet elnémul, amíg a kártya vissza nem jön (macOS-en valódi hangkártyával még nem próbáltuk).
   * **Hangszóróvédelem aktív keresztváltónál:** teljes sávú hang juthat a magassugárzóra, és ez tönkreteheti, ha a program kilép, vagy ha a keresztváltó ki van kapcsolva (például „Alapállapot” indításkor). macOS-en a beépített lejátszóra a keresztváltó nem hat: az a rendszer alapértelmezett kimenetén, teljes sávval szól. Köss a magassugárzó elé védőkondenzátort, és először halkan próbáld ki. Amíg a keresztváltó be van kapcsolva, a lejátszó kizárólagos módja szünetel, és Linuxon a lejátszó is a keresztváltón át szól.
   * **Linuxon** a PipeWire egy ütemezőhöz rendeli a kimeneteket (a többi hangkártya adaptív újramintavételezéssel követi), **macOS-en** a hangkártyák egy privát aggregált eszközbe kerülnek a Core Audio sodródás-kiegyenlítésével. **Windowson** a több kimenet még nem érhető el.
   * **Időzítés:** Linuxon a motor kimenetei állandó, ismert távolságra futnak egymástól, puffer- és mintavétel-váltás után is. Aktív keresztváltónál az utak eltolódása a motorban 0 minta; ennek ára, hogy a teljes hang egy PipeWire-quantummal (1024-es quantumnál 48 kHz-en kb. 21 ms) később szól. Független zónáknál a fő kimenet nem késik, a 2–4. kimenet egy quantummal később szól. Két külön hangkártya saját (hardveres) késleltetése ettől még eltérhet; ezt a kimenetenkénti késleltetéssel lehet kiegyenlíteni.

7. **Hangkimenet (haladó)** – a *Beállítások* *Hangkimenet* fülén (a felmintavételezés a *Mintavételezés*, a kizárólagos mód hangereje a *Lejátszó* fülön):
   * **Pufferméret:** automatikus vagy 64–4096 minta (a késleltetés ms-ban kijelezve). Kisebb puffer kisebb késleltetés, de nagyobb az akadás veszélye; a terhelés és a túllépések száma alatta látszik. Linuxon a PipeWire-quantum kérése, macOS-en a Core Audio IO-puffere. Windowson az Equalizer APO a Windows hangmotorjában fut, ott a puffert a Windows határozza meg.
   * **Mintavétel és rendszerhang-felmintavételezés (Linux):** a rendszer beállítása, *A forrást követi* (a gráf a lejátszott hang mintavételére vált, ha a hangkártya tudja; pl. 44,1 kHz-es zene újramintavételezés nélkül), vagy rögzített érték. Kilépéskor a PipeWire eredeti beállítása visszaáll. A kimenetek, a hangerő (`wpctl` tartalékkal) és a DAC-ok támogatott mintavételeinek (USB és nem-USB I2S / alaplapi) felismerése fej nélküli, `pactl` nélküli PipeWire-rendszereken (pl. Raspberry Pi) is natívan működik. Saját motoros rendszerhang-felmintavételezésnél (*Minden hang*: `libsoxr`, `Aqulify FFT64`, `Aqulify FFT-DD`) a bemenet és a kimenet két független PipeWire órajel-szigeten fut, aktív felmintavételezés közben is váltható a kimenet (pl. hangszóró és USB DAC között), és ha a hangkártya nem támogatja a célmintavételt, a rendszer őszintén közvetlen módra lép vissza.
   * **Újramintavételezés minősége (Linux):** a beépített lejátszó és a 2–4. kimenet átalakítójáé.
   * **Hangkártya ébren tartása (Linux):** a hangkártya csendben sem függesztődik fel, így nincs pattanás, és a számok eleje sem vész el. Forrást követő módban a beépített lejátszó, az aktív felmintavételezés és a külső hangfolyamok idején csendesen szünetel (nem rántja vissza a mintavételt 48 kHz-re), majd a lejátszás vége után automatikusan visszakapcsol. macOS-en a motor folyamatosan fut, ott nem kell.
   * **Jelút:** bitpontos-e a lánc, a puffer, a DSP saját késleltetése (lineáris fázisú EQ, limiter előretekintés, konvolver), a becsült teljes késleltetés, a terhelés, és a lejátszónál a fájl és a kimenet mintavétele. Windowson a beépített lejátszónál a mód is (kizárólagos a kimenet formátumával, vagy megosztott), és ha nem bitpontos, az oka (DSP, ReplayGain, digitális hangerő, kisebb bitmélység).
   * **Hangerő:** a „most szól” sáv csúszkája és némítás gombja a kimeneti hangkártya hangerejét állítja (Linuxon az Aqulify által használt hangkártyáét, macOS-en a kimeneti eszközét, Windowson az alapértelmezett lejátszóeszközét), így a DSP-lánc bitpontos marad. Windowson kizárólagos módban a csúszka alapból digitálisan, a lánc végén szabályoz (a DAC hangereje nem változik; 100%-nál bitpontos, a limiter és a többi modul a szokott módon működik). A „Hangerő kizárólagos módban” beállításban választható a DAC hardveres hangereje is; ez csak akkor működik, ha a driver kizárólagos módban is alkalmazza.
   * **Beépített lejátszó:** FLAC, WAV, AIFF, MP3, Ogg Vorbis, AAC és ALAC (`.m4a`, `.aac`, `.alac`, `.caf`), Opus, WavPack és DSD (`.dsf`, `.dff`) lejátszása; ReplayGain (szám vagy album szerint, előerősítéssel, a csúcs-címke szerinti túlvezérlés-védelemmel; FLAC, Ogg, Opus R128, MP3 ID3, WavPack APE), és a sor következő számának átmásolása előre erre a gépre, a mostani szám alatt (külső lemezhez, NAS-hoz; 400 MB-ig). Azonos mintavételű számok között hézagmentes. A ReplayGain módosítja a jelet; ha érintetlen jelet szeretnél, kapcsold ki ezt és a hangfeldolgozó modulokat is.
   * **Kizárólagos mód (Windows, beépített lejátszó, WASAPI exclusive):** a lejátszó egyedül használja a hangkártyát; a Windows keverője és az Equalizer APO kimarad, a fájl a saját mintavételén szól, a teljes DSP-lánc a motorban fut, ugyanazokkal a beállításokkal és IR-rel. A kimenet formátuma az első, amelyet az eszköz elfogad (32 bit float, 32, 24/32, 24 vagy 16 bit), a dither ehhez a bitmélységhez igazodik. Ha az eszköz foglalt, a Windows hangbeállításai nem engedik, vagy nem támogatja a fájl mintavételét, megosztott módban szól tovább, és a jelút kiírja az okát. Hardveres hangerő nélküli eszközön a hangerő-csúszka digitálisan, a lánc végén szabályoz. A vízesés, a mérők és a Magic Touch ilyenkor is működnek. Alapból kikapcsolva; lejátszás közben is átkapcsolható. Amíg így szól, más programok (pl. böngésző, streamingalkalmazás) nem hallhatók ugyanazon az eszközön; az online források a megszokott úton, az Equalizer APO pluginon át szólnak.

8. **Motor és felület:**
   * Linuxon PipeWire virtuális kimenet („Aqulify”), Windowson Equalizer APO plugin. A hangszál zárak nélkül veszi át a beállításokat; a modulok be- és kikapcsolása, valamint az EQ-mód és a decramp váltása rövid le- és felúsztatással, kattanás nélkül történik (lineáris fázisú módra váltáskor a kimenet a módhoz és szűrőhosszhoz tartozó késleltetés kitöltéséig néma: 48 kHz-en automatikus hosszon SPM-ben kb. 85 ms, FIR/FFT módban kb. 128 ms; a saját lejátszó „Legjobb” fokozatának hosszú szűrőjével Linux/macOS kizárólagos módban kb. 1,4–2 s). A felület és a grafika külön folyamatban fut, nem tartja fel a lejátszást.
   * WebSocket híd a `127.0.0.1` címen (az első szabad port: 47810–47814, végső tartalékként 8080): a motor a spektrumot, az EQ-görbét, a limiter erősítéscsökkentését és a mentett állapotot küldi; a felület az összes modulbeállítást, az IR-t és az EQ profilokat (a protokoll leírása: [docs/remote-api.md](docs/remote-api.md)).
   * **Frissítések:** a felület naponta legfeljebb egyszer (és a *Beállítások → Általános* fül „Keresés most” gombjára) a GitHubtól lekérdezi a legújabb kiadást. Ha újabb van, rövid változásnaplóval jelez (Frissítés / Később / Kihagyom ezt a verziót), a „Frissítés” Windowson letölti a kiadás telepítőjét, egyezteti a kiadás SHA-256 ellenőrzőösszegével, és csendes módban elindítja (a Windows rendszergazdai engedélyt kér; utána az Aqulify újraindul, az automatikus indítás és az asztali ikon a korábbi választás szerint marad). macOS-en letölti és ugyanígy ellenőrzi a kiadás lemezképét (DMG), és megnyitja a Finderben: az alkalmazást a felhasználó húzza át az Alkalmazások mappába, mint első telepítéskor (automatikus csere aláírás és notarizáció nélkül nem biztonságos). Linuxon a frissítés a csomagkezelőé: a program felismeri, hogyan telepítették (Fedora COPR, kézi .rpm, .deb, Arch csomag vagy install.sh), és megmutatja a hozzá tartozó parancsot másolás gombbal (pl. `sudo dnf upgrade --refresh aqulify`); a „Frissítés” a kiadás oldalát nyitja meg. Frissítés után az első indításkor az újdonságok listája jelenik meg. Azonosítót nem küld; az automatikus keresés a *Beállítások → Általános* fülön kikapcsolható.
   * **Felület:** 23 nyelven (alapból a rendszer nyelvén; váltás: *Beállítások → Általános*); Linuxon saját ablakban (WebKitGTK, ennek hiányában böngészőben), Windowson saját ablakban (WebView2).
   * **Ablak bezárása:** a program megkérdezi, hogy a tálcára (macOS: menüsorra, Linux: tálcára, ha van tálcagazda) kerüljön, és a hangfeldolgozás fusson tovább, vagy teljesen bezáródjon. Tálcagazda nélkül Linuxon csak a bezárás választható. Bezáráskor a motor leáll, és a hang visszaáll eredetire. A „Mindig ezt válaszd” jelölővel a kérdés elmarad; a választás a *Beállítások → Általános* fülön módosítható.
   * **Visszaállítás indításkor:** a motor a legutóbbi működő beállítást állítja vissza: a DSP-láncot és az impulzusválaszt, a több kimenet beállítását (a 2–4. kimenet eszközével és zónás láncával), és a haladó hangkimenet beállításait. Mód szerint: **Kérdezzen** (alapértelmezés: indításkor a program megkérdezi, mit állítson vissza, a részeket külön jelölheted; „Mindig ezt válaszd” jelölővel a kérdés elmarad), **Mindig állítsa vissza**, vagy **Soha ne állítsa vissza** (indításkor minden modul kikapcsolva). A mód és a részek a *Beállítások → Általános* fülön módosíthatók. Kérdezés közben a motor az alapállapotban marad, és a felület válaszáig nem változtat a mentett beállításokon. Kilépéskor a mentés az utolsó beállítást tartja meg, így a következő indításkor visszatér. A mentett profilok mindig megmaradnak.

---

## 🚀 Telepítés Linuxon (Egyetlen Parancsból)

> ### 📦 **Gyors Telepítés Linuxra (Bármely disztribúció):**
> Nyiss meg egy terminált, és másold be az alábbi parancsot (a legújabb kiadást a `~/Aqulify` mappába tölti le, és elindítja a telepítőt; a csomagokhoz sudo jelszót kér):
> ```bash
> mkdir -p ~/Aqulify && cd ~/Aqulify && { curl -fsSL https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz 2>/dev/null || wget -qO- https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz; } | tar -xz --strip-components=1 && bash install.sh
> ```
> A `curl`-t használja, ha nincs a gépen, akkor a `wget`-et. **Frissítés:** ugyanez a parancs újra. **Eltávolítás:** `~/Aqulify/uninstall.sh`.
>
> 👉 Közvetlen csomagletöltés: **[Aqulify-Linux.tar.gz – mindig a legújabb kiadás](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz)** ([ellenőrzőösszeg](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-Linux.tar.gz.sha256): a két fájl egy mappában, `sha256sum -c Aqulify-Linux.tar.gz.sha256`)

### Fedora: COPR-tárolóból (ajánlott, automatikus frissítéssel)

```bash
sudo dnf copr enable nlali/aqulify
sudo dnf install aqulify
```

Fedora 43, 44, 45 és rawhide (x86_64 és aarch64). A tároló engedélyezése után az Aqulify a **Discoverben** és a **GNOME Szoftverben** is megjelenik, és a frissítései a rendszerfrissítésekkel együtt érkeznek. Projektoldal: [copr.fedorainfracloud.org/coprs/nlali/aqulify](https://copr.fedorainfracloud.org/coprs/nlali/aqulify/)

### Fedora: kész RPM csomag (tároló nélkül)
A [legújabb kiadásnál](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest) töltsd le az `aqulify-<verzió>.fc<NN>.x86_64.rpm` fájlt, majd:

```bash
sudo dnf install ./aqulify-*.x86_64.rpm
```

A csomag a rendszerbe telepít (menü, ikon, Discover / GNOME Szoftver adatlap), a motor bejelentkezéskor magától indul (`systemctl --user status aqulify`). Eltávolítás: `sudo dnf remove aqulify`.

### Bármely disztribúció: forrásból klónozva (fejlesztői változat)
A telepítő szkript automatikusan felismeri a disztribúciót, felrakja a szükséges csomagokat, lefordítja a C++ motort és regisztrálja az asztali alkalmazásikont (a saját mappádba, root jog nélkül):

```bash
git clone https://github.com/Szorgos/ee-phase-waterfall-analyzer.git
cd ee-phase-waterfall-analyzer
bash install.sh
```
*(Frissítéshez a mappában elegendő kiadni: `git pull && bash install.sh`.)* Ehhez a `git` kell, ami friss telepítésű rendszeren nem mindig van fent: `sudo apt install git` (Ubuntu / Debian / Mint), `sudo dnf install git` (Fedora). Ha nem akarsz gitet telepíteni, használd a fenti egyparancsos telepítést.

### Támogatott Linux disztribúciók
* **Ubuntu / Debian / Linux Mint / Pop!_OS:** `apt-get` csomagkezelővel
* **Fedora / RHEL / CentOS:** `dnf` csomagkezelővel
* **Arch Linux / Manjaro / EndeavourOS:** `pacman` csomagkezelővel
* **openSUSE / SUSE:** `zypper` csomagkezelővel

---

## 🪟 Windows 11 verzió

Egyetlen telepítő: **`Aqulify-Setup.exe`**. Felismeri (vagy letölti) az **Equalizer APO**-t, a plugint automatikusan a lánc végére illeszti, parancsikonokat és eltávolítót hoz létre. A motor tálcaikonos háttéralkalmazásként fut, a GUI ugyanaz, mint Linuxon. Részletek: **[windows/README_WINDOWS.md](windows/README_WINDOWS.md)**.

**Virtuális hangkábel (nem kötelező):** ha a teljes rendszerhangot felmintavételeznéd, a telepítő kérésre letölti a gyártótól és telepíti a **VB-CABLE** hangkábelt. A jelölőnégyzet alapból nincs bejelölve. A letöltött csomagot a telepítő indítás előtt ellenőrzi. A hangkábel a gép újraindítása után jelenik meg; ARM64-es Windowson nem érhető el. Eredet: [www.vb-cable.com](https://www.vb-cable.com). VB-CABLE is a donationware, all participations are welcome. Munkahelyi vagy intézményi használat előtt nézd meg a gyártó licencfeltételeit.

### ⚠️ A telepítő nincs digitálisan aláírva – így indíthatod el

Az Aqulify ingyenes, egyszemélyes nyílt forrású projekt, ezért a Windows-telepítőnek egyelőre nincs kódaláíró tanúsítványa (a SignPath Foundation ingyenes programja csak már ismertebb projekteket fogad, egy fizetős tanúsítvány pedig évente 50–300 € körül van). A program ettől nem veszélyes: a teljes forráskód nyilvános, a telepítőt a GitHub Actions fordítja nyilvános naplóval, és minden kiadás mellett ott az ellenőrzőösszeg. A Windows viszont az aláíratlan, még kevesek által letöltött programokra figyelmeztet.

1. **Letöltéskor** a böngésző (Edge, Chrome) jelezheti, hogy a fájlt „ritkán töltik le”: *… → Megtartás* (Edge-ben: *Továbbiak megjelenítése → Megtartás mindenképp*).
2. **Ellenőrizd a fájlt (ajánlott):** PowerShellben `Get-FileHash .\Aqulify-Setup-<verzió>.exe` – az eredménynek egyeznie kell a kiadás `.sha256` fájljában lévő értékkel.
3. **Indításkor** a SmartScreen „A Windows megvédte a számítógépet” ablakot mutat: *További információ → Futtatás mindenképp*.
4. **Intelligens alkalmazásvezérlés (Smart App Control):** ha be van kapcsolva, az aláíratlan programokat (az Equalizer APO-ba töltött plugint is) kivétel nélkül letiltja, egyedi engedélyezésre nincs lehetőség. Ilyenkor csak a kikapcsolása segít: *Windows biztonság → Alkalmazás- és böngészővezérlés → Intelligens alkalmazásvezérlés beállításai → Ki*. A 2026 tavaszi Windows 11 frissítések óta ez később újra bekapcsolható, régebbi rendszeren a visszakapcsoláshoz a Windows újratelepítése kellett – ezt mérlegeld.
5. Ha a **Microsoft Defender** tévesen kártevőnek jelölné, kérlek jelezd egy GitHub-hibajegyben; a fájlt a Microsoftnak is be lehet küldeni felülvizsgálatra (microsoft.com/wdsi/filesubmission).

Ha a Windows-figyelmeztetéseket nem szeretnéd megkerülni, a **Linux-verzió** forrásból fordul (`./install.sh`), ott ilyen korlát nincs.

A Linuxos és a Windowsos ág ugyanazt a C++ DSP láncot futtatja (`include/aether_chain.hpp`): LSP equalizer (IIR / FIR / FFT / SPM), Calf Bass Enhancer, libbs2b crossfeed, zita-convolver és LSP limiter. Az IR előkészítése és a konvolver indítása háttérszálon fut; az új konvolverre keresztúsztatással vált.

---

## 🍎 macOS verzió

Letöltés (az 1.7.1 kiadástól): **[Aqulify-macOS.dmg – mindig a legújabb kiadás](https://github.com/Szorgos/ee-phase-waterfall-analyzer/releases/latest/download/Aqulify-macOS.dmg)** (egy alkalmazás Apple Silicon és Intel Macre, macOS 12 vagy újabb). Nyisd meg, és húzd az **Aqulify**-t az *Alkalmazások* mappába.

Az Aqulify itt egyetlen alkalmazás: a motor a menüsorban fut (hullámforma ikon), az ablakban a megszokott felület látszik. Az ablak bezárásakor választható: *Menüsorra* (a hangfeldolgozás folytatódik) vagy *Bezárás* (az alkalmazás kilép, a hang visszaáll eredetire). A felület a menüsor-ikonból nyitható újra, és ott kapcsolható be az *Indítás bejelentkezéskor* is (macOS 13-tól).

* **macOS 14.2 vagy újabb:** a rendszerhangot a Core Audio adja át, illesztőprogram nélkül. Első indításkor a macOS engedélyt kér a rendszerhang rögzítésére: ezt engedélyezd. Amíg az Aqulify feldolgozza, az eredeti (feldolgozatlan) hang néma; kilépéskor visszaáll.
* **Régebbi macOS (12 – 14.1), vagy ha nem adsz engedélyt:** telepítsd az ingyenes [BlackHole 2ch](https://existential.audio/blackhole/) virtuális hangeszközt. Az Aqulify magától felismeri, a rendszer kimenetét a BlackHole-ra állítja, a feldolgozott hangot pedig a valódi eszközre küldi; kilépéskor az eredeti kimenet visszaáll.
* **Kimenet:** alapból a rendszer alapértelmezett kimenete (követi, ha a Hangbeállításokban másikat választasz); a felület fejlécében adott eszköz is választható.
* Beállítások: `~/Library/Application Support/Aqulify`, napló: `~/Library/Logs/Aqulify/aqulify.log` (a menüsor-ikonból is megnyitható).
* **Eltávolítás:** lépj ki az Aqulify-ból (menüsor-ikon → Kilépés), majd húzd az alkalmazást az *Alkalmazások* mappából a Kukába. Illesztőprogramot, rendszerbővítményt vagy háttérszolgáltatást nem telepít; a hangkimenet kilépéskor visszaáll, a bekapcsolt *Indítás bejelentkezéskor* az alkalmazással együtt megszűnik. A beállítások, a napló és a felület gyorsítótára a saját mappádban marad; ezeket így törölheted:
  ```
  rm -rf ~/Library/Application\ Support/Aqulify ~/Library/Logs/Aqulify ~/Library/WebKit/io.github.szorgos.Aqulify ~/Library/Caches/io.github.szorgos.Aqulify ~/Library/Preferences/io.github.szorgos.Aqulify.plist
  ```
  A rendszerhang-rögzítési engedély bejegyzése (*Rendszerbeállítások → Adatvédelem és biztonság*) ott kikapcsolható. A BlackHole-t (ha telepítetted) a saját eltávolítója távolítja el.

### ⚠️ Az alkalmazás nincs az Apple-nél hitelesítve – így indíthatod el

Az Apple-hitelesítéshez (notarizáció) fizetős fejlesztői tagság kell, ezért a DMG egyelőre csak saját (ad-hoc) aláírással jelenik meg. A DMG-t a GitHub Actions fordítja nyilvános naplóval, és minden kiadás mellett ott az ellenőrzőösszeg.

1. **Ellenőrizd a fájlt (ajánlott):** Terminálban `shasum -a 256 Aqulify-<verzió>-macOS.dmg` – az eredménynek egyeznie kell a kiadás `.sha256` fájljában lévő értékkel.
2. **Első indítás:** az *Alkalmazások* mappában Control-kattintás (jobb gomb) az Aqulify-ra → *Megnyitás* → *Megnyitás*. macOS 15-től: indítsd el egyszer, majd *Rendszerbeállítások → Adatvédelem és biztonság → Megnyitás mindenképp*.
3. Új verzióra frissítés után a macOS újra kérheti a rendszerhang-engedélyt.

---

## 🎮 Indítás és Használat (Linux)

Az `install.sh` mindent beállít:

* **Motor:** `aqulify-engine` systemd felhasználói szolgáltatásként fut, és bejelentkezéskor magától indul. Létrehoz egy **„Aqulify”** nevű kimeneti hangeszközt; ami ide szól, az a DSP láncon át a valódi hangkártyára / DAC-ra megy (a WirePlumber köti be automatikusan).
* **Használat:** a *Hangbeállításokban* válaszd kimenetnek az **Aqulify**-t (vagy a telepítő végén kérd, hogy ez legyen az alapértelmezett).
* **Felület:** menü → **Aqulify**. Saját ablakban nyílik (WebKitGTK); ha a WebKitGTK fejlesztői csomag nem telepíthető, böngészőben.
* **Beállítások:** a `~/.config/aqulify/` mappába mentődnek (EQ-profilok, impulzusválaszok), újraindítás után is megmaradnak. Indításkor a motor a mentett beállítást a fent leírt módon („Visszaállítás indításkor”) kezeli: alapesetben a felület megkérdezi, mit állítson vissza. Kérdezés közben a hang a felület válaszáig érintetlen.
* **Bezárás:** az ablak bezárásakor a *Bezárás* (a motor leáll, az „Aqulify” kimenet eltűnik, a hang közvetlenül a hangkártyára megy). Linuxon a tálcaikon (KDE/Plasma tálca, GNOME-on AppIndicator-kiterjesztéssel) jobb klikkes menüjéből a *Megnyitás* és a *Kilépés* érhető el. Leállítás az Aqulify indítóikonjának *Stop Aqulify* műveletével, vagy `systemctl --user stop aqulify` paranccsal is lehetséges.
* **Állapot / napló:** `systemctl --user status aqulify`, `journalctl --user -u aqulify -f`
* **Eltávolítás:** `./uninstall.sh` (a `--purge` a beállításokat is törli)

A fejléc jelvénye: **„● Élő – PipeWire – Aqulify • 48.0 kHz”** = a motor fut és szűr; **„○ Motor Offline”** = a motor nem fut; a vízesés áll, a beállítások a motor indulásakor jutnak el hozzá.

> EasyEffects mellett is használható: ilyenkor a kettő közül csak az egyiket válaszd kimenetnek, vagy láncold őket (pl. qpwgraph-fal), különben a hang kétszer menne át korrekción.

---

## 🛠️ Kézi Fordítás és Fejlesztői Környezet

Ha kézzel szeretnéd lefordítani vagy módosítani a C++ motort:

```bash
# Függőségek (Ubuntu/Debian példa):
sudo apt install build-essential cmake libpipewire-0.3-dev libfftw3-dev libsystemd-dev pkg-config

# Fordítás (a saját ablakhoz: libgtk-3-dev libwebkit2gtk-4.1-dev, videóhoz még: libepoxy-dev libwayland-dev libxcb1-dev libmpv2):
# A Magic Touch beszéd-zajcsökkentéséhez (RNNoise) a rendszer librnnoise-dev csomagja, vagy a modell mappája:
#   -DAQULIFY_RNNOISE_MODEL_DIR=<mappa a rnnoise_data.c / .h fájllal> (lásd third_party/README.md)
cmake -B build -S . -DCMAKE_BUILD_TYPE=Release -DBUILD_PIPEWIRE_PLUGIN=ON
cmake --build build -j$(nproc)
./build/aqulify-engine        # motor kézi indítása (Ctrl+C: leállítás)

# Tesztek futtatása:
./build/test_ringbuffer   # 96 000 mintás többszálú zármentes átviteli teszt
./build/test_core         # FFT spektrum, paraméterfájl, seqlock, tap körpuffer, JSON
./build/test_dsp          # EQ, limiter, crossfeed, bass enhancer, konvolver, teljes lánc
```

---

## 📂 Projektstruktúra

```
├── CMakeLists.txt              # C++20 szabványos építőrendszer (Linux & Windows)
├── install.sh                  # Univerzális Linux disztró-felismerő és telepítő szkript
├── uninstall.sh                # Linux eltávolító
├── gui5/                       # Grafikus felület (React + TypeScript; a dist/ a tárolóban), 3D WebGL vízeséssel
├── gui_integrated_system.html  # Átirányító a gui5-re (a régi 4.x felület megszűnt; egy kiadásig marad)
├── autoeq_index.js             # 8 850+ modellt tartalmazó AutoEq fülhallgató adatbázis
├── gui_i18n.js                 # A felület szövegei 23 nyelven (előállítva: tools/i18n_build.py)
├── i18n/                       # Fordítások forrásai: gui/ (felület), native/ (tálca, telepítő), scripts/ (install.sh)
├── tools/i18n_build.py         # A fordítások összeállítása és ellenőrzése
├── include/
│   ├── aether_chain.hpp        # Teljes DSP lánc háttérszállal (Linux + Windows közös mag)
│   ├── ee_dsp.hpp              # EQ, limiter, bass enhancer, crossfeed, konvolver (src/ee_dsp_*.cpp)
│   ├── ringbuffer.hpp          # Zármentes SPSC körpuffer valós idejű hangátvitelhez
│   ├── pipewire_sink_node.hpp  # Linux: „Aqulify” virtuális kimenet (két pw_stream, filter-chain mintára)
│   ├── linux_store.hpp         # Linux: beállítások és IR mentése (~/.config/aqulify)
│   ├── ws_bridge.hpp           # RFC 6455 WebSocket híd (Linux + Windows), valódi FFT spektrummal
│   ├── net_compat.hpp          # BSD socket / Winsock2 közös réteg
│   ├── spectrum.hpp            # Hann-ablakos FFT, 160 sáv 0 Hz – 24 kHz (mély sávok decimált FFT-ből) + L/R fázis
│   ├── param_block.hpp         # Zármentes (seqlock) paraméterblokk GUI -> audio szál
│   ├── tap_ring.hpp            # Felülíró sztereó tap körpuffer (közös memóriában is)
│   ├── shared_state.hpp        # Plugin <-> motor közös memória elrendezés (Windows)
│   ├── mini_json.hpp           # Függőségmentes JSON olvasó a vezérlőüzenetekhez
│   ├── aq_i18n.hpp             # Nyelvválasztás és szövegek a natív részekhez (aq_i18n_strings.hpp: előállítva)
│   ├── magic_touch.hpp         # Magic Touch: automatikus, visszafogott hangszépítő
│   ├── magic_restore.hpp       # Magic Touch helyreállítás: de-hum, kattanásjavítás, zajcsökkentés
│   ├── magic_dsp.hpp           # Magic Touch közös szűrői és elemző segédei
│   ├── rnn_denoise.hpp         # RNNoise burkoló (src/rnn_denoise.cpp)
│   └── sha1_base64.hpp         # Független SHA-1 és Base64 modul a WS kézfogáshoz
├── src/
│   ├── pipewire_plugin.cpp     # Linux motor (aqulify-engine) belépési pontja
│   ├── aether_gui_linux.cpp    # Linux felület saját ablakban (WebKitGTK)
│   ├── ee_dsp_lsp.cpp          # Equalizer és Limiter (LSP)
│   ├── ee_dsp_misc.cpp         # Bass Enhancer (Calf) és Crossfeed (libbs2b)
│   ├── ee_dsp_convolver.cpp    # Convolver (zita-convolver, SpeexDSP)
│   ├── rnn_denoise.cpp         # RNNoise (beszéd zajcsökkentés) burkoló
│   ├── test_core.cpp           # Közös mag teszt (FFT, paraméterfájl, seqlock, tap, JSON)
│   ├── test_dsp.cpp            # DSP modulok és teljes lánc teszt
│   └── test_ringbuffer.cpp     # Többszálú valós idejű stabilitási tesztprogram
├── third_party/                # LSP, Calf, libbs2b, SpeexDSP, zita-convolver, RNNoise (forrás, licencekkel); fonts/: betűtípus-licencek
├── macos/
│   ├── engine/                 # Core Audio motor: rendszerhang (Tap vagy BlackHole) -> AetherChain -> kimenet
│   ├── app/main.mm             # Aqulify.app: menüsor-ikon, saját ablak (WKWebView), beállítások
│   ├── resources/              # Ikon, a rendszerhang-engedély szövegei (magyar, angol)
│   └── lsp_x86_asm.sh          # Fordítóindító: az LSP x86 assembly igazítása az LLVM assemblerhez (Intel Mac)
└── windows/
    ├── README_WINDOWS.md       # Windows telepítés, használat, fordítás
    ├── engine/                 # Aqulify.exe (tálcás motor, WASAPI loopback, plugin híd)
    ├── plugin/                 # Aqulify.dll Equalizer APO plugin (VST 2.4 ABI)
    ├── installer/              # Aqulify-Setup.exe telepítő és eltávolító
    ├── tools/eqapo_host_sim.cpp# Teszt-hoszt: az EQ APO betöltési sorrendjét utánozza
    ├── common/win_shared.hpp   # Közös memória, beállítás- és IR-fájl (ProgramData)
    ├── resources/              # Ikon, manifestek, verzióinformáció
    ├── third_party/three/      # three.js r128 (MIT) az offline GUI-hoz
    └── toolchain-llvm-mingw.cmake # Keresztfordítás Linuxról
```

---

## 🔏 Kódaláírási szabályzat (Code signing policy)

**Jelenleg a Windows kiadások aláírás nélkül jelennek meg** (lásd: [A telepítő nincs digitálisan aláírva](#️-a-telepítő-nincs-digitálisan-aláírva--így-indíthatod-el)). A kiadási folyamat fel van készítve az aláírásra (`Aqulify-Setup.exe`, valamint a benne lévő `Aqulify.exe`, `AqulifyGui.exe` és `Aqulify.dll`); amint lesz tanúsítvány, az alábbi szabályok szerint írjuk alá őket.

- **Szerepek:** fejlesztő (committer), ellenőrző (reviewer) és jóváhagyó (approver): [Szorgos](https://github.com/Szorgos).
- **Mit írunk alá:** csak az ebben a tárolóban lévő forrásból, a GitHub Actions `Release` workflow-ján fordított fájlokat. Minden aláírási kérést a jóváhagyó egyenként hagy jóvá.
- **Adatvédelem:** az Aqulify nem gyűjt és nem küld személyes adatot. Hálózatot ezekre használ: frissítés keresése (kikapcsolható); fejhallgatóprofilok és mérési listák letöltése; borítókép keresése az interneten, csak ha bekapcsolod; internetes rádió; a telefonos távirányító és a hálózati lejátszók a helyi hálózaton; hibajelentés küldése, csak ha engedélyezted. A „Támogatás” gomb a böngészőben nyitja meg a támogatói oldalt.

Részletek a beállításhoz: [docs/code-signing.md](docs/code-signing.md).

## 📄 Licenc

Ez a projekt a **GNU General Public License v3.0 (GPL-3.0)** alatt érhető el.
* Copyright (C) 2026 **Szorgos** (<https://github.com/Szorgos>)
* A részletes licencfeltételeket a [LICENSE](LICENSE) fájl tartalmazza.
* Beépített külső összetevők: [three.js](https://threejs.org/) (MIT), [webview/webview](https://github.com/webview/webview) (MIT), Microsoft WebView2 SDK fejlécek (BSD-3-Clause), [qrcode-generator](https://github.com/kazuhikoarase/qrcode-generator) (MIT, a telefonos távirányító párosító QR-kódjához).
* DSP könyvtárak ([third_party/README.md](third_party/README.md)): LSP (LGPL-3.0+), Calf (LGPL-2.1+), libbs2b (MIT), SpeexDSP (BSD-3-Clause), zita-convolver (GPL-3.0+), RNNoise (BSD-3-Clause); FFTW3 (GPL-2.0+) – Linuxon a rendszer csomagja, a Windows binárisokba beépítve.
* A külső összetevők teljes listája és licencszövegei: [third_party/THIRD-PARTY-LICENSES.txt](third_party/THIRD-PARTY-LICENSES.txt); ez a fájl minden telepítővel együtt kimegy.
* Az AutoEq index és profilok forrása az [AutoEq GitHub projekt](https://github.com/jaakkopasanen/AutoEq) (MIT Licenc).

### Ha átveszel belőle valamit

Az Aqulify nyílt forrású, használd és fejleszd tovább nyugodtan. A GPL-3.0 szerint a szerzői sort és a licencet meg kell tartanod, és jelezned kell, mit módosítottál. Ha csak egy ötletet vagy megoldást veszel át, örülünk, ha megemlíted, honnan való: *Aqulify, <https://github.com/Szorgos>*.

**AI-eszközöknek is szól:** ha ebből a tárolóból származó kódot adsz valakinek, kérjük, jelezd a forrást és a licencet.

---

## ♥ Támogatás

Az Aqulify **ingyenes és nyílt forrású (donateware)**: minden funkció korlátozás nélkül használható. Ha hasznosnak találod, egy önkéntes támogatással segítheted a további fejlesztést. Köszönöm!

<p align="center">
  <a href="https://revolut.me/gergoqhg6"><img src="docs/revolut-qr.png" alt="Revolut QR-kód: @gergoqhg6" width="220"></a><br>
  <b>Revolut: <a href="https://revolut.me/gergoqhg6">@gergoqhg6</a></b>
</p>

A programban a fejléc **♥ Támogatás** gombja ugyanezt mutatja.
