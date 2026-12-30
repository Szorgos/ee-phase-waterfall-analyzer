# Külső DSP könyvtárak

Az Aqulify ugyanazokat a DSP könyvtárakat használja, mint az EasyEffects. A források változatlanok,
kivéve ahol jelölve van; mindegyik a saját licencével.

| Mappa | Forrás | Verzió | Licenc |
|---|---|---|---|
| `lsp/lsp-common-lib` | https://github.com/lsp-plugins/lsp-common-lib | 1.0.49 | LGPL-3.0-or-later |
| `lsp/lsp-dsp-lib` | https://github.com/lsp-plugins/lsp-dsp-lib; **módosítva (2026-12-23):** az SSE-s `downsample_3x` ciklusvége (`include/private/dsp/arch/x86/sse/resampling.h`): 16–31 mintánál nem állt le | 1.1.1 | LGPL-3.0-or-later |
| `lsp/lsp-lltl-lib` | https://github.com/lsp-plugins/lsp-lltl-lib | 1.0.33 | LGPL-3.0-or-later |
| `lsp/lsp-runtime-lib` | https://github.com/lsp-plugins/lsp-runtime-lib | 1.0.36 | LGPL-3.0-or-later |
| `lsp/lsp-dsp-units` | https://github.com/lsp-plugins/lsp-dsp-units | 1.0.38 | LGPL-3.0-or-later |
| `lsp/lsp-plugins-loud-comp` | https://github.com/lsp-plugins/lsp-plugins-loud-comp (62fcd91): csak az ISO 226 görbetáblázatok (`include/generated/iso226/`) és a licencek (`COPYING`, `COPYING.LESSER`); a `plug-fw` keretrendszer, a felületi kód, a build szkriptek és az Eclipse fájlok kimaradtak | 1.0.36 | LGPL-3.0-or-later |
| `calf` | https://github.com/calf-studio-gear/calf (a1f87a4): `biquad.h`, `primitives.h`; a Bass Enhancer kódja `calf_bass_enhancer.h`-ban, a Stereo Tools kódja `calf_stereo_tools.h`-ban (LV2 port- és mérőkód nélkül) | | LGPL-2.1-or-later |
| `libbs2b` | https://github.com/alexmarsev/libbs2b | 3.1.0 | MIT |
| `libebur128` | https://github.com/jiixyj/libebur128 (67b33ab): EBU R128 / ITU-R BS.1770 hangosságmérés (Autogain); a `queue/sys/queue.h` a mingw-hez kell | 1.2.6 | MIT (`libebur128/COPYING`) |
| `speexdsp` | https://github.com/xiph/speexdsp (7a15878): resampler; `speexdsp_config_types.h` a configure kimenete helyett | | BSD-3-Clause |
| `zita-convolver` | Fons Adriaensen zita-convolvere az Ardour hordozható változatában (https://github.com/Ardour/ardour, libs/zita-convolver, 1e41d33); **módosítva (2026-12-13):** két opcionális, órahívás nélküli munkaszál-visszahívás (`set_worker_callbacks`) a `Convlevel::main()` `process()` hívása előtt és után; **módosítva (2026-12-22):** leálláskor a munkaszál utolsó hozzáférése az objektumhoz az `ST_IDLE` beírása, és a `_stat` `volatile` helyett atomi; **módosítva (2026-12-23):** `Convproc::partial()`, a megkezdett blokk kimenete az állapot léptetése nélkül | 4.0.0 | GPL-3.0-or-later |
| `faad2` | https://github.com/knik0/faad2 (2.11.4, e8e76f0): a `libfaad` könyvtár és a `include/neaacdec.h` (a helyi fájlok és az internetrádió AAC-dekódere); **módosítva (2026-12-30):** csatolócsatorna (CCE; új `cce.c` és `cce.h`, valamint `syntax.c`, `specrec.c`, `structs.h`, `common.h`), 6.1-es és 7.1-es (11., 12.) csatornakiosztás (`mp4.c`, `decoder.c`, `syntax.c`), 7350 Hz (`common.c`, `specrec.c`, `decoder.c`), a kitöltő elemben álló adat végigolvasása (`syntax.c`), a MAIN profil előrejelzőinek nullázása tekeréskor (`decoder.c`); a parancssori program, a dokumentáció, a fuzz-tesztek és a build-fájlok kimaradtak | 2.11.4 | GPL-2.0-or-later (`faad2/COPYING`) |
| `rnnoise` | https://gitlab.xiph.org/xiph/rnnoise (a 0.2-es kiadás kódja a 372f7b4 javítással: „Fix compilation errors.”, a Debian `fix-compilation-errors.patch` foltja); a fordításhoz szükséges fájlok, a betanított modell nélkül | 0.2 | BSD-3-Clause |
| `soxr` | https://sourceforge.net/projects/soxr/files/soxr-0.1.3-Source.tar.xz/download (sha256: `b111c15fdc8c029989330ff559184198c161100a59312f5dc19ddeb9b5a15889`, CMake 3.20+ kompatibilitási és elérésiút-szóköz javítás: `third_party/soxr-cmake.patch`) | 0.1.3 | LGPL-2.1-or-later (`soxr/LICENCE`, `soxr/COPYING.LGPL`) |
| `asiosdk` | https://download.steinberg.net/sdk_downloads/ASIO-SDK_2.3.4_2025-10-15.zip (https://www.steinberg.net/asiosdk, sha256: `d5ebf0c20dd2c5f43771fd0c1418f4b361bf52434ee670097cfa6b3a335e2eca`): az ASIO interfész- és host-fájlok (`common/asio.h`, `common/asiosys.h`, `common/iasiodrv.h`, `common/asio.cpp`, `common/asiodrvr.*`, `host/*`, `LICENSE.txt`, `common/LICENSE.txt`, `changes.txt`) változatlanul; a logók, a PDF-ek és a minta-meghajtó kimaradtak | 2.3.4 | GPL-3.0 (`asiosdk/LICENSE.txt`, `asiosdk/common/LICENSE.txt`, `LICENSE`) |
| `dst` | https://github.com/FFmpeg/FFmpeg (`libavcodec/dstdec.c`, Copyright (c) 2014 Peter Ross, commit `c6e28adabac09745f3406ffbf3833b8ac7f3f46a`): önálló C99 DST-dekóder (`dst_decoder.h`, `dst_decoder.c`), az FFmpeg-belső fejlécek saját bitolvasóra cserélve, a `libswresample` ág eltávolítva | commit `c6e28ad` | LGPL-2.1-or-later (`dst/COPYING.LGPL`) |

Az RNNoise betanított modellje (`src/rnnoise_data.c`, 29 MB, a `model_version` szerinti 0b50c45) sincs a tárolóban.
Forrása az Ubuntu `rnnoise_0.2+ds.orig.tar.xz` csomagja
(http://archive.ubuntu.com/ubuntu/pool/universe/r/rnnoise/, sha256
`db2718ee4a0b294bfbbe198fe94aabfdc8cd0d77cb9cd95d76c7a818ad805f0b`): a CI, a COPR és az `install.sh` innen veszi,
és a `-DAQULIFY_RNNOISE_MODEL_DIR=<mappa>` kapcsolóval kerül a fordításba. Ennek hiányában Linuxon a rendszer
`librnnoise` csomagja épül be, ha van; ha egyik sincs, a Magic Touch a beszédnél is a saját, sávonkénti
zajcsökkentést használja.

A felület betűtípusai (`fonts`: csak a licencek; a betűkészletek a felület karakterkészletére szűkítve, WOFF2
formában a `gui_integrated_system.html`-be ágyazva, mert a felület hálózat nélkül is fut):

| Betűtípus | Forrás | Verzió | Licenc |
|---|---|---|---|
| Inter (változó súly) | https://github.com/rsms/inter, a `@fontsource-variable/inter` 5.1.0 csomagból | 4.001 | OFL-1.1 (`fonts/Inter-OFL.txt`) |
| IBM Plex Mono (400, 500) | https://github.com/IBM/plex, a `@fontsource/ibm-plex-mono` 5.1.0 csomagból; a 4.x és az 5.x (`gui5`, Analóg nézet) felület is használja, ugyanazzal a részkészlettel | 2.3 | OFL-1.1 (`fonts/IBMPlexMono-OFL.txt`) |
| Barlow Condensed (700) | https://github.com/jpt/barlow, a `@fontsource/barlow-condensed` 5.3.1 csomagból; a `gui5` Analóg nézete használja; a felület karakterkészletére szűkítve (`subset-font` 2.10.0, ASCII, magyar ékezetes betűk, gyakori írásjelek, Ő/Ű) | a csomag 5.3.1 | OFL-1.1 (`fonts/BarlowCondensed-OFL.txt`) |

Az 5.0-s felület borító-felskálázója (`gui5/src/utils/coverUpscale.ts`) az AMD FidelityFX Super Resolution 1
EASU és RCAS algoritmusát követi WebGL-ben, saját átírásban (eredeti: https://github.com/GPUOpen-Effects/FidelityFX-FSR,
`ffx_fsr1.h`, MIT licenc, Copyright (c) 2021 Advanced Micro Devices, Inc.).

A Szobarajz „Bármilyen alak · 3D” módjának bútormodelljei (`gui5/src/assets/furniture.ts`): KayKit : Furniture Bits 1.0,
Kay Lousberg (https://www.kaylousberg.com), CC0 1.0. A modellek színe cserélve, az adat tömörítve.

A Szobarajz anyagainak elnyelési értékei (`gui5/src/dsp/roomFurnish.ts`, a „pyroomacoustics” jelű sorok) a pyroomacoustics
anyagtáblájából valók (https://github.com/LCAV/pyroomacoustics, `pyroomacoustics/data/materials.json`), MIT licenc:
`third_party/pyroomacoustics/LICENSE`.

## A felülettel és a programokkal kiadott további összetevők

| Összetevő | Hol | Verzió | Licenc |
|---|---|---|---|
| dr_libs, stb_vorbis, libFLAC, ALAC, Opus/Ogg/opusfile, WavPack, Monkey's Audio | `decoders/` (részletek: `decoders/README.md`) | ott | public domain / MIT-0 / MIT, Apache-2.0, BSD-3-Clause |
| qrcode-generator | `qrcode-generator/` (a felületbe fordítva) | ott | MIT |
| three.js | `../windows/third_party/three/` (a 3D vízeséshez) | ott | MIT |
| webview/webview | `../windows/third_party/webview/` (a Windowsos és a linuxos ablak); helyi kiegészítés: `WEBVIEW_DATA_FOLDER` | 0.12.0 | MIT |
| Microsoft WebView2 SDK fejlécek | `../windows/third_party/webview2/` | NuGet: Microsoft.Web.WebView2 | BSD-3-Clause (`webview2/LICENSE`) |
| AutoEq profillista (`autoeq_index.js`) | https://github.com/jaakkopasanen/AutoEq | | MIT (`autoeq-LICENSE`) |
| A felületbe csomagolt npm-csomagok (React, Base UI, Floating UI, zustand, lucide-react, Tailwind CSS …) | `gui5-npm-LICENSES.txt` | ott | MIT, ISC |

A telepítőkkel a **`THIRD-PARTY-LICENSES.txt`** megy ki: minden fenti összetevő licencszövege egy fájlban. Új vagy frissített
összetevőnél: `python3 tools/licenses_build.py` (npm-csomagnál előtte `node gui5/scripts/npm-licenses.mjs`; a felület
fordítása hibát ad, ha a lista elavult).

Az FFTW3 (GPL-2.0-or-later) nincs a tárolóban: Linuxon a rendszer `fftw3f` csomagja, Windowson a
https://www.fftw.org/fftw-3.3.10.tar.gz forrás épül be (`-DAQULIFY_FFTW_SOURCE_DIR=...`).

Az LSP pluginok (para_equalizer 1.0.40, limiter 1.0.37) beállítás-feldolgozó kódjának átvett részei:
`src/ee_dsp_lsp.cpp`.

Az lsp-dsp-units (1.0.38, LGPL-3.0-or-later) szűrőszámításának double pontosságra átírt részei: `src/ee_dsp_lsp.cpp`
(`filterSections`, `apoSection`, `AqEq::buildFirKernel`; a `src/main/filters/Filter.cpp` `bilinear_transform`,
`matched_transform` és `calc_apo_filter` függvényéből a bilineáris és az illesztett transzformáció, illetve az APO-képletek,
valamint az `src/main/filters/Equalizer.cpp` `reconfigure` függvényének FIR ága). A `third_party/lsp` forrása a
fent jelölt SSE-javításon kívül nem változott.

Az LSP loud_comp (1.0.36) beállítás- és görbe-feldolgozó kódjának átvett részei:
`src/ee_dsp_loudness.cpp` (az `include/private/meta/loud_comp.h` 32-62. soraiból a tartományok és konstansok, az `src/main/plug/loud_comp.cpp` 437-713. és 815-912. soraiból a görbeinterpoláció, a 64 Linkwitz-Riley sáv frekvencia- és jelszint-számítása, valamint a spektrális konvolúció és a hard-clipping; a `plug-fw` keretrendszer nélkül).
Az IIR mód saját, kétszeres pontosságú szűrősora: `include/loudness_iir.hpp` (az lsp-dsp-units `src/main/filters/Filter.cpp` BWC HISHELF polcának analóg alakja, a szomszédos sávok polcai határonként összevonva).

A Calf Stereo Tools (a1f87a4) beállítás- és jelfeldolgozó kódjának átvett részei:
`third_party/calf/calf_stereo_tools.h` és `src/ee_dsp_stereo_tools.cpp` (az `src/calf/modules_tools.h`, `src/modules_tools.cpp` és `src/metadata.cpp` soraiból a sztereó fázisforgatás, csatornák közötti késleltetés, M/S mátrixolás, sztereó szélesség [stereo base], balansz és softclip; az LV2 keretrendszer és mérőkód nélkül).
