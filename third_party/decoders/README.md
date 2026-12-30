# Hangfájl-dekóderek (a 2.x beépített lejátszójához)

| Fájl | Forrás | Commit | Licenc |
|---|---|---|---|
| dr_flac.h, dr_wav.h, dr_mp3.h | https://github.com/mackron/dr_libs | dfe8377631000664666519fdb83da193fd8037f4 (2026-08-31) | public domain / MIT-0 (dr_libs-LICENSE); `dr_wav.h` módosítva, lásd lent |
| stb_vorbis.c | https://github.com/nothings/stb | 2c980bb59875b0d32144a71867fbdebb2f77cd20 (2026-08-02) | MIT / public domain (stb-LICENSE); módosítva, lásd lent |
| alac/* | https://github.com/macosforge/alac | master; módosítva: `ALACDecoder.cpp`, a csomaghossz ellenőrzése (1–262144, a részleges csomagé is), 32 mintás ráhagyás a belső puffereken, a hang nélkül záruló csomag hiba (eddig az előző csomag hangja maradt a kimenetben), és a hiányzó csatorna 20 biten is csend; `EndianPortable.c`: a bájtsorrend felismerése ARM-os Linuxon is | Apache-2.0 (alac/alac-LICENSE) |
| opus/* | https://gitlab.xiph.org/xiph (opus, ogg, opusfile) | master | BSD-3-Clause (opus/opus-LICENSE) |
| wavpack/* | https://github.com/dbry/WavPack | 5.9.0 (2026), változtatás nélkül; a `src/wavpack_segment.c` a belső szerkezeteit (`wavpack_local.h`) is olvassa, frissítéskor ellenőrizendő | BSD-3-Clause (wavpack/wavpack-LICENSE) |

Változtatás nélkül, a táblázatban és itt jelzett kivételekkel; a megvalósítást a src/decoders_impl.c és a CMake fordítja (egyszer).

`dr_wav.h`: a 8 bites minta 128-as értéke pontosan 0,0 (osztó: 256), és az AIFF-C A-law / mu-law polaritása megegyezik a
WAV-éval; mindkettő a fájlban eddig is meglévő, kikapcsolt `DR_WAV_LIBSNDFILE_COMPAT` ág. Ezen felül: BW64, a `ds64` bárhol állhat vagy
hiányozhat; a kettőzött `fmt` / `data` / `COMM` / `SSND` közül az első számít; hosszabb `fmt` és rövid vagy kitöltés nélküli `COMM`;
QuickTime-kódok (`none`, `twos`, `in24`, `in32`, `42ni`, `23ni`); lezáratlan fejlécnél a hang a fájl végéig tart; a 33–63 bites egész PCM hiba;
legfeljebb 65 536 blokk.

`stb_vorbis.c`: a 2-es típusú maradék hossza és munkaterülete a tényleges csatornaszámmal számol (eddig mindig kettővel), és a
puffer végén a levágás előjele helyes. E nélkül az 5.1-es fájlokban hangos hiba volt.

Kivétel: `opus/opus/CMakeLists.txt`, az ARM-os futásidejű CPU-felismerés ága (`dnn_sources_arm_rtcd`) az `OPUS_DNN` feltétel mögé
került, ahogy az x86-os ág és az ARM NEON ág is. A beágyazott fában nincs `dnn/` mappa, ezért ARM-on (aarch64) a fordítás
a hiányzó `dnn/arm/arm_dnn_map.c` miatt leállt (COPR, Fedora aarch64).
