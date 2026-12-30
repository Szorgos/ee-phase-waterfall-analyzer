# Hangfájl-dekóderek (a 2.x beépített lejátszójához)

| Fájl | Forrás | Commit | Licenc |
|---|---|---|---|
| dr_wav.h, dr_mp3.h | https://github.com/mackron/dr_libs | dfe8377631000664666519fdb83da193fd8037f4 (2026-08-31) | public domain / MIT-0 (dr_libs-LICENSE); mindkettő módosítva, lásd lent |
| stb_vorbis.c | https://github.com/nothings/stb | 2c980bb59875b0d32144a71867fbdebb2f77cd20 (2026-08-02) | MIT / public domain (stb-LICENSE); módosítva, lásd lent |
| alac/* | https://github.com/macosforge/alac | master; módosítva: `ALACDecoder.cpp`, a csomaghossz ellenőrzése (1–262144, a részleges csomagé is), 32 mintás ráhagyás a belső puffereken, a hang nélkül záruló csomag hiba (eddig az előző csomag hangja maradt a kimenetben), és a hiányzó csatorna 20 biten is csend; `EndianPortable.c`: a bájtsorrend felismerése ARM-os Linuxon is | Apache-2.0 (alac/alac-LICENSE) |
| flac/* | https://downloads.xiph.org/releases/flac/flac-1.5.0.tar.xz (SHA-256: f2c1c76592a82ffff8413ba3c4a1299b6c7ab06c734dee03fd88630485c2b920) | libFLAC 1.5.0, csak a dekóder, változtatás nélkül; lásd lent | BSD-3-Clause (flac/COPYING.Xiph); az `md5.c` és az `md5.h` közkincs |
| opus/* | https://gitlab.xiph.org/xiph (opus, ogg, opusfile) | master | BSD-3-Clause (opus/opus-LICENSE) |
| wavpack/* | https://github.com/dbry/WavPack | 5.9.0 (2026), csak a dekóder, egy kivétellel változtatás nélkül; a DSD kibontása (`unpack_dsd.c`, `ENABLE_DSD`) a kiadott wavpack-5.9.0 forráscsomagból, a DSD kódolója (`pack_dsd.c`) nélkül, **módosítva:** memóriahiánynál a blokk néma („Aqulify” megjegyzés); a `src/wavpack_segment.c` a belső szerkezeteit (`wavpack_local.h`) is olvassa, frissítéskor ellenőrizendő | BSD-3-Clause (wavpack/wavpack-LICENSE) |
| mac/* | https://monkeysaudio.com/files/MAC_1374_SDK.zip (SHA-256: f58a62e82105ce6488d95d9beb53e8f6dd89e51a94e573bb759641a175445ad1) | MACLib 13.74 (2026-12-28), csak a dekóder magja; módosítva, lásd lent | BSD-3-Clause (mac/License.txt) |

Változtatás nélkül, a táblázatban és itt jelzett kivételekkel; a megvalósítást a src/decoders_impl.c és a CMake fordítja (egyszer).

`dr_wav.h`: a 8 bites minta 128-as értéke pontosan 0,0 (osztó: 256), és az AIFF-C A-law / mu-law polaritása megegyezik a
WAV-éval; mindkettő a fájlban eddig is meglévő, kikapcsolt `DR_WAV_LIBSNDFILE_COMPAT` ág. Ezen felül: BW64, a `ds64` bárhol állhat vagy
hiányozhat; a kettőzött `fmt` / `data` / `COMM` / `SSND` közül az első számít; hosszabb `fmt` és rövid vagy kitöltés nélküli `COMM`;
QuickTime-kódok (`none`, `twos`, `in24`, `in32`, `42ni`, `23ni`); lezáratlan fejlécnél a hang a fájl végéig tart; a 33–63 bites egész PCM hiba;
legfeljebb 65 536 blokk.

`dr_mp3.h`: a módosított helyeken „Aqulify” megjegyzés áll. A vegyes blokkok körül az átlapolás az előző blokk ablakát kapja (eddig
mindig a mostaniét, ezért a legmélyebb sávokban hiba volt); a szabad bitrátájú Layer II kiosztási táblája a valódi bitráta szerinti. A
kimenet lebegőpontos (`DR_MP3_FLOAT_OUTPUT`, `src/decoders_impl.c`). Fájlnál csak a keretdekódert használjuk: a keretek keresése, a
vágás és a tekerés a `src/mpeg_stream.cpp`-ben van. A rádió a dr_mp3 saját folyamkezelőjével megy.

`stb_vorbis.c`: a 2-es típusú maradék hossza és munkaterülete a tényleges csatornaszámmal számol (eddig mindig kettővel), és a
puffer végén a levágás előjele helyes. E nélkül az 5.1-es fájlokban hangos hiba volt. Ezen felül („Aqulify” megjegyzéssel): az üres
lapok átugrása; szemét után a következő, jó ellenőrző összegű lap keresése; az elveszett lap miatt csonka csomag kihagyása (utána
szól tovább); két új függvény, `stb_vorbis_get_start_shift` (a folyam elejéről eldobandó minták, illetve a kivágott folyam kezdete) és
`stb_vorbis_at_end`.

`flac/`: a csomag `src/libFLAC` és `include` mappájából csak a dekóderhez kellő fájlok, az eredeti elrendezésben. Nincs benne a kódoló
(sem a gyorsított változatai), a metaadat-szerkesztő, a C++ burok és a programok (azok GPL / LGPL licencűek). A `CMakeLists.txt`, a
`config.h` és az `aq_no_fopen.c` a miénk. A könyvtárat csak a `src/flac_stream.cpp` látja; a nevei rejtettek, így a rendszer
libFLAC-jával nem keverednek. Az Ogg FLAC az `opus/ogg` mappa liboggjával megy. Egyetlen gyorsított része (BMI2) futás közbeni
felismeréssel kapcsol be.

Kivétel: `opus/opus/CMakeLists.txt`, az ARM-os futásidejű CPU-felismerés ága (`dnn_sources_arm_rtcd`) az `OPUS_DNN` feltétel mögé
került, ahogy az x86-os ág és az ARM NEON ág is. A beágyazott fában nincs `dnn/` mappa, ezért ARM-on (aarch64) a fordítás
a hiányzó `dnn/arm/arm_dnn_map.c` miatt leállt (COPR, Fedora aarch64).

`mac/`: az SDK `Source/MACLib` és `Source/Shared` mappájából csak a bitolvasó, az előrejelzők, a visszaalakítás és a 3.93 előtti fájlok
dekódere van itt. Nincs benne a tömörítő, a szálkezelés, a fájlkezelő, a címkeolvasó, a WASAPI, a DLL, az MD5 és a „3rd Party” mappa.
A fejlécet és a kereteket a saját `src/ape_frames.cpp` kezeli (az `APEDecompressCore.cpp` menetét követi); más fájl a könyvtárat nem
látja. A `CMakeLists.txt` a miénk. Módosítások az eredetihez képest (a sorvég maradt CRLF):

- `Shared/All.h`, `Shared/NoWindows.h`, `Shared/RollBuffer.h`: a közös rövid segédfüggvények mindig beépülnek (`always_inline`). Így az
  AVX2-vel fordított fájlból nem kerülhet AVX-utasítás olyan közös függvénybe, amelyet régi processzoron is hívunk.
- `Shared/All.h`: a `windows.h` neve kisbetűs (Linuxon is fordítunk Windowsra).
- `Shared/CPUFeatures.cpp`: a processzor felismerése minden clanggal működik (az eredeti a clangot régi GCC-nek nézte).
- `MACLib/NNFilter.cpp`: az AVX-512-es, a RISC-V és az AltiVec változat kimaradt; elfogyott memóriánál kivétel, nem nullmutató.
- `MACLib/UnBitArray.cpp`: a `DecodeOverflow` ciklus, nem önmagát hívja (rosszindulatú fájl betelíthette volna a vermet).
