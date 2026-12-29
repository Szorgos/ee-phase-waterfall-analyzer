# Aqulify • Windows 11 verzió

## Telepítés (egy fájl, minden automatikus)

Futtasd az **`Aqulify-Setup.exe`**-t. A varázsló:

1. bemásolja a programot (alapból `C:\Program Files\Aqulify`);
2. felismeri az **Equalizer APO**-t. Ha nincs telepítve, felajánlja a letöltését (sourceforge.net) és elindítja a telepítőjét. Ott jelöld be azt a hangeszközt, amin zenét hallgatsz, a végén pedig indítsd újra a gépet;
3. bemásolja a plugint az EQ APO `VSTPlugins\Aqulify` mappájába, és a `config.txt` **végére** egyetlen sort tesz: `Include: Aqulify.txt`. A saját szűrőid érintetlenek maradnak, a régi `config.txt`-ről mentés készül (`config.txt.aqulify-backup`);
4. Start menü és asztali parancsikont, opcionálisan automatikus indítást hoz létre;
5. bejegyzi magát a *Gépház → Alkalmazások* (Programok és szolgáltatások) listába, rendes eltávolítóval.

**Videólejátszás:** a filmekhez egy külön lejátszócsomag kell, az mpv projekt könyvtára (libmpv, GPLv3), amelyet nem az Aqulify készít és nem tartalmaz a telepítő. A varázsló előbb megnézi, megvan-e már; ha igen, nem kérdez. Ha hiányzik, három mód közül lehet választani: a telepítő letölti a kiadó oldaláról (66 MB, a gépen 160 MB), kiválasztasz egy már letöltött fájlt, vagy az első film megnyitásakor szerzed be. Csak az a fájl kerül a helyére, amelynek a mérete és az SHA-256 összege egyezik az ellenőrzött változatéval. A helye: `C:\Program Files\Aqulify\video`. Sikertelen letöltésnél az Aqulify attól még települ. Csendes telepítésnél és egykattintásos frissítésnél nincs kérdés és nincs letöltés.

Frissítéskor ugyanezt a telepítőt kell futtatni. A futó motort bezárja, és a zenelejátszás közben zárolt plugin-DLL-t is kicseréli: a régi példány félreáll, és újraindításkor törlődik.

Az **eltávolító** visszavonja az `Include` sort, és törli a plugint, a parancsikonokat, az automatikus indítást és az Aqulify saját programfájljait, a videó közös könyvtárával együtt. Ha a programmappában más fájl is van, az a mappával együtt megmarad. A hangkábelhez nem nyúl. A mentett beállítások törléséről külön rákérdez. Az Equalizer APO megmarad.

Csendes telepítés (rendszergazdáknak):

```
Aqulify-Setup.exe /S [/LAUNCH] [/NOAPO] [/DOWNLOADAPO] [/DOWNLOADCABLE] [/D=C:\Mappa]
"C:\Program Files\Aqulify\Uninstall.exe" /uninstall /S
```

A `/D=` legyen az utolsó kapcsoló; a mappa idézőjelben is állhat, teljes útvonallal. Használhatatlan mappánál a telepítő 1-es kóddal leáll, és nem telepít máshová. A `/DOWNLOADCABLE` letölti és telepíti a VB-CABLE hangkábelt ([www.vb-cable.com](https://www.vb-cable.com)). VB-CABLE is a donationware, all participations are welcome. Csendes módban a hangkábelt csak ez a kapcsoló kéri; a programon belüli frissítés soha.

| Kilépési kód (csendes mód) | Jelentés |
| --- | --- |
| `0` | A telepítés kész. |
| `1` | A telepítés nem sikerült. |
| `2` | Az Aqulify települt, de a kért hangkábel még nem használható: nem települt (ARM64-en nem is tud), vagy a hangeszköze még nem jelent meg, és újra kell indítani a gépet. |

> A telepítő jelenleg nincs digitálisan aláírva. A Windows SmartScreen figyelmeztethet (*További információ → Futtatás mindenképp*), a bekapcsolt Intelligens alkalmazásvezérlés (Smart App Control) pedig le is tiltja a programot. Lépésenkénti leírás, ellenőrzőösszeg és a Smart App Control kezelése: [README – A telepítő nincs digitálisan aláírva](../README.md#️-a-telepítő-nincs-digitálisan-aláírva--így-indíthatod-el).

## Használat

Az Aqulify a **tálcán** (értesítési területen) fut, konzolablak nélkül:

- **kattintás / dupla kattintás** az ikonon: megnyílik a felület saját ablakban (WebView2 nélkül a böngészőben);
- **jobb kattintás**: aktuális jelforrás, *Indítás a Windows-zal* ki/be, *Napló megnyitása*, *Kilépés*.

A felület jelvénye mutatja, honnan jön a jel:

| Jelvény | Jelentés |
|---|---|
| **Élő – EQ APO plugin • 48.0 kHz** | Teljes működés: a vízesés a lánc végén mér, a felületen állított DSP élőben szól |
| **Élő analízis – WASAPI loopback** | Nincs aktív plugin: csak analízis, a DSP beállítások nem hatnak a hangra |
| **Motor Offline** | Nem fut az `Aqulify.exe` |

A beállítások (EQ, modulok, betöltött impulzusválasz) a `C:\ProgramData\Aqulify\` mappába mentődnek. A plugin a `params.bin`-ből olvas. Kilépéskor a lánc alapállapotra áll (a hang nem változik), az utolsó működő láncot a `last_params.bin` őrzi. Indításkor a felület megkérdezi, hogy visszaálljon-e (a válasz és a mód a `restore.json`-ban van, a Kimenet menüben módosítható); „Mindig ezt válaszd” jelöléssel a kérdés elmarad. Kérdezés közben a lánc alapállapotban marad.

## Felület

A felület saját ablakban fut (`AqulifyGui.exe`, Microsoft WebView2 – a Windows 11 része). A motor tálcaikonjáról vagy a Start menüből nyitható meg; egyszerre egy ablak lehet nyitva. Az ablak bezárása nem állítja le a hangfeldolgozást. Ha a gépen nincs WebView2 futtatókörnyezet, a felület az alapértelmezett böngészőben nyílik meg.

## DSP modulok

| Modul | Megvalósítás |
|---|---|
| **EQ** | LSP Parametric Equalizer (lsp-dsp-units): IIR, FIR, FFT és SPM mód; sávonként 12 típus, RLC / BWC / LRX / APO szűrőmód, x1–x4 meredekség; decramp (Off, x2–x4, 44,1 kHz-hez viszonyítva; alapból Off) |
| **Crossfeed** | libbs2b: Bauer bs2b (700 Hz / 4,5 dB), Jan Meier (650 Hz / 9,5 dB), közeltéri stúdió (600 Hz / 3,5 dB) vagy egyedi vágási frekvencia és szint |
| **Convolver** | zita-convolver (FFTW3); WAV/IRS betöltés (16/24/32 bit, float), újramintavételezés SpeexDSP-vel, IR szélesség, autogain, dry / wet. Max. 262 144 minta |
| **Bass Enhancer** | Calf Bass Enhancer: amount, harmonics, scope, floor, blend, listen |
| **Limiter** | LSP Limiter: 12 mód, túlmintavételezés (True Peak is), dither, lookahead / attack / release, stereo link, gain boost, ALR |

Az impulzusválasz előkészítése és a konvolver indítása külön háttérszálon fut. A kész konvolvert a hangszál zármentesen veszi át, egy blokknyi keresztúsztatással, így váltáskor nincs kattanás.

## Hibaelhárítás

- **Napló:** tálcaikon → *Napló megnyitása* (`%LOCALAPPDATA%\Aqulify\engine.log`). A plugin naplója: `C:\ProgramData\Aqulify\plugin_status.txt`. Itt látszik, hogy az `audiodg.exe` betöltötte-e, és milyen beállítással.
- **„Élő analízis – WASAPI loopback” a plugin telepítése után:** frissen telepített Equalizer APO után újraindítás kell. Az EQ APO *Device Selector*-ában ellenőrizd, hogy a használt eszköz be van-e jelölve.
- **A felület böngészőben nyílik meg saját ablak helyett:** hiányzik a WebView2 futtatókörnyezet. Telepíthető a Microsoft oldaláról („Evergreen Bootstrapper”).
- **Lejátszás szünetében** az EQ APO nem hívja a plugint; a vízesés ilyenkor lecseng, és ez nem hiba.
- A motor csak a `127.0.0.1` címen figyel (az első szabad port a 47810–47814 tartományból, végső tartalékként 8080), tűzfalszabály nem kell. A felület magától megtalálja. Ha mind foglalt, az indítási üzenet megnevezi a portot használó programot.

## Fordítás

**Linuxról keresztfordítva** ([llvm-mingw](https://github.com/mstorsjo/llvm-mingw)):
```bash
# FFTW 3.3.10 forrás (https://www.fftw.org/fftw-3.3.10.tar.gz) kicsomagolva, pl. ../fftw-3.3.10
cmake -B build-win -S . -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_TOOLCHAIN_FILE=windows/toolchain-llvm-mingw.cmake -DLLVM_MINGW_ROOT=/opt/llvm-mingw \
      -DAQULIFY_FFTW_SOURCE_DIR=../fftw-3.3.10
cmake --build build-win      # -> Aqulify-Setup.exe, Aqulify.exe, Aqulify.dll, tesztek
```

**Windowson** (Visual Studio 2022 + CMake):
```powershell
cmake -B build -S . -A x64 -DAQULIFY_FFTW_SOURCE_DIR=..\fftw-3.3.10
cmake --build build --config Release
```

Kipróbálás EQ APO nélkül: az `eqapo_host_sim.exe <Aqulify.dll>` úgy tölti be a plugint, ahogy az Equalizer APO. Három tesztszinuszt küld át rajta, és másodpercenként kiírja a kimenő szinteket. Közben a motor felülete élőben vezérelhető.

## Ismert korlátok

- Csak sztereó feldolgozás: többcsatornás eszköznél az EQ APO a plugint csatornapáronként példányosítja, az analizátor az első párt (L/R) mutatja.
- A késleltetéssel járó beállítások (FIR / FFT / SPM EQ, limiter lookahead, decramp) összeadódnak; videónézéshez az IIR EQ és rövid lookahead ajánlott.
- Aláíratlan kiadásnál az Intelligens alkalmazásvezérlés letilthatja a programot (lásd fent).
