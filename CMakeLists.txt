cmake_minimum_required(VERSION 3.20)
set(CMAKE_POLICY_VERSION_MINIMUM 3.5 CACHE STRING "" FORCE)
project(aqulify 
    VERSION 5.8.1
    DESCRIPTION "Aqulify - Real-time Phase, Group Delay & Acoustic Waterfall DSP Suite"
    LANGUAGES C CXX
)

# C++20 szabvány megkövetelése
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Az EasyEffects DSP könyvtárai (LSP, Calf, libbs2b, SpeexDSP, zita-convolver, FFTW) a saját
# fordítási kapcsolóikkal, ezért a projekt kapcsolói előtt kerülnek be
if(MINGW)
    add_link_options(-static)
endif()
add_subdirectory(third_party)

# Fordítási figyelmeztetések és optimalizációk. A -ffast-math (/fp:fast) szándékosan nincs: Apple Silicon-on (clang)
# a tesztben elhagyott két ParamData-mezőírást (a Bass Enhancer így 0 Hz-es szűrőt kapott), és a NaN-ellenőrzéseket
# (sanitizeParams: v == v) is kiiktatja. A teljes lánc CPU-igénye nélküle kb. 3 %-kal több (0,86 -> 0,89 % egy magon).
if(MSVC)
    add_compile_options(/W4 /O2)
else()
    add_compile_options(-Wall -Wextra -O3)
endif()

# MinGW alatt minden bináris statikus C++ futtatókörnyezettel készül (nincs extra DLL-függőség): lásd fent

# Fejlécek elérési útvonala
set(EE_INCLUDE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/include)

# 1. DSP Mag Könyvtár (Platformfüggetlen Interface könyvtár)
add_library(aqulify_ee STATIC src/ee_dsp_lsp.cpp src/eq_double_cascade.cpp src/ee_dsp_loudness.cpp src/ee_dsp_stereo_tools.cpp src/ee_dsp_misc.cpp src/ee_dsp_convolver.cpp src/rnn_denoise.cpp src/work_signal.cpp)
target_include_directories(aqulify_ee PUBLIC ${EE_INCLUDE_DIR})
target_link_libraries(aqulify_ee PUBLIC aq_lsp aq_calf aq_bs2b aq_speex aq_zita aq_ebur128)
target_link_libraries(aqulify_ee PRIVATE aq_rnnoise)
set_target_properties(aqulify_ee PROPERTIES POSITION_INDEPENDENT_CODE ON)
if(NOT MSVC)
    # A könyvtárakból átvett jelfeldolgozó kód az eredetivel azonos lebegőpontos szabályokkal fusson (biztosíték:
    # a -ffast-math globálisan sincs bekapcsolva)
    target_compile_options(aqulify_ee PRIVATE -fno-fast-math)
    # Az EQ kaszkádja minden utasításkészleten bitre azonos: a szorzás és az összeadás nem vonható össze (FMA)
    set_source_files_properties(src/eq_double_cascade.cpp PROPERTIES COMPILE_OPTIONS -ffp-contract=off)
endif()

add_library(ee_dsp_core INTERFACE)
target_include_directories(ee_dsp_core INTERFACE ${EE_INCLUDE_DIR})
target_link_libraries(ee_dsp_core INTERFACE aqulify_ee)

# 4. Tesztalkalmazás: Zármentes Körpuffer (Valós idejű Audio -> 3D Grafika szálátvitel)
find_package(Threads REQUIRED)
add_executable(test_ringbuffer src/test_ringbuffer.cpp)
target_link_libraries(test_ringbuffer PRIVATE ee_dsp_core Threads::Threads)

# 5. Tesztalkalmazás: közös mag (FFT spektrum, paraméterblokk, tap körpuffer, JSON)
add_executable(test_core src/test_core.cpp)
target_compile_definitions(test_core PRIVATE AQULIFY_VERSION="${PROJECT_VERSION}")
if(APPLE)   # az Apple clang 17 optimalizálója (ConstraintElimination) ezen a nagy fájlon beragad; a vizsgált könyvtár marad -O3
    set_source_files_properties(src/test_core.cpp PROPERTIES COMPILE_OPTIONS "-O0")
endif()
target_link_libraries(test_core PRIVATE ee_dsp_core soxr Threads::Threads)
if(WIN32)
    target_link_libraries(test_core PRIVATE ws2_32 iphlpapi shell32 ole32)   # shell32, ole32: aq_i18n.hpp (profile_cli.hpp)
endif()

# 6. Tesztalkalmazás: DSP modulok (partícionált konvolver, FIR EQ, Bass Enhancer, teljes lánc)
add_executable(test_dsp src/test_dsp.cpp)
target_link_libraries(test_dsp PRIVATE ee_dsp_core soxr Threads::Threads)
# A Windows főszál-verme 1 MB: 64 KB-nál nagyobb keretnél a fordítás hibával megáll (a nagy példányok a kupacra valók).
# Csak Windowson, mert a memóriaellenőrző (ASan) fordítás keretei jóval nagyobbak.
if(WIN32 AND NOT MSVC)
    target_compile_options(test_dsp PRIVATE -Wframe-larger-than=65536 -Werror=frame-larger-than)
endif()
# 6b. Tesztalkalmazás: az EQ biztonsági őre és pontossága a valódi feldolgozáson (impulzusválasz, DFT)
add_executable(test_eq_precision src/test_eq_precision.cpp)
target_link_libraries(test_eq_precision PRIVATE ee_dsp_core Threads::Threads)
if(NOT MSVC)
    target_compile_options(test_eq_precision PRIVATE -ffp-contract=off)   # a tesztben lévő referencia-kaszkád miatt
endif()
# 6c. Tesztalkalmazás: a hangosságkompenzáció IIR módjának pontossága (független, kétszeres pontosságú referencia)
add_executable(test_loudness_precision src/test_loudness_precision.cpp)
target_link_libraries(test_loudness_precision PRIVATE ee_dsp_core Threads::Threads)

# 6d. Tesztalkalmazás: Felharmonikusok (a terv számai, bitazonosság, késés, kattanás; --bench: terhelés)
add_executable(test_harmonics src/test_harmonics.cpp)
target_link_libraries(test_harmonics PRIVATE ee_dsp_core Threads::Threads)

# 6e. Tesztalkalmazás: Kompresszor (a hangfeldolgozó mag és a láncba kötés; --bench: terhelés)
add_executable(test_dynamics src/test_dynamics.cpp)
target_link_libraries(test_dynamics PRIVATE ee_dsp_core Threads::Threads)

# 6f. Tesztalkalmazás: a Spektrogram „Mit változtat?” képe (igazítás, különbség, elfedés; --bench: terhelés)
add_executable(test_change_view src/test_change_view.cpp)
target_link_libraries(test_change_view PRIVATE ee_dsp_core Threads::Threads)

# 6e/2. Tesztalkalmazás: a háttérszálak jelzésre ébrednek (elveszett jelzés, fölösleges körök, leállítás)
add_executable(test_wakeups src/test_wakeups.cpp)
target_link_libraries(test_wakeups PRIVATE ee_dsp_core Threads::Threads)

# 6f. Tesztalkalmazás: csúszkák húzása szóló hang közben (kattanás, kiesés, blokkméret, álló beállítás ujjlenyomata; --bench: CPU-idő)
add_executable(test_drag src/test_drag.cpp)
target_link_libraries(test_drag PRIVATE ee_dsp_core Threads::Threads)

# 7. Tesztalkalmazás: mintavételi frekvencia × blokkméret mátrix (átlátszóság, blokkfüggetlenség, szintek)
add_executable(test_matrix src/test_matrix.cpp)
target_link_libraries(test_matrix PRIVATE ee_dsp_core Threads::Threads)
add_executable(test_multiout src/test_multiout.cpp)
target_link_libraries(test_multiout PRIVATE ee_dsp_core Threads::Threads)

# 8. Tesztalkalmazás: ébren tartás (burn-in) a Windows-os hídon; nem Windows-on kihagyva
add_executable(test_keepawake src/test_keepawake.cpp)
target_link_libraries(test_keepawake PRIVATE ee_dsp_core)

# 8a. Tesztalkalmazás: a natív ablakok teljes képernyőjének állapotkezelője; Windowson a valódi ablakváltás is
add_executable(test_window_fullscreen src/test_window_fullscreen.cpp)
target_include_directories(test_window_fullscreen PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
if(WIN32)
    target_link_libraries(test_window_fullscreen PRIVATE user32)
endif()
add_executable(test_window_close src/test_window_close.cpp)   # az ablak bezárása: mikor kérdez, mikor zár
target_include_directories(test_window_close PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)

# 8b. Tesztalkalmazás: szobamérő mag (log sweep, dekonvolúció, simítás, célgörbe, auto-EQ)
add_executable(test_room src/test_room.cpp)
target_link_libraries(test_room PRIVATE ee_dsp_core soxr Threads::Threads)
target_compile_definitions(test_room PRIVATE AQ_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data")

# 8c. Tesztalkalmazás: 2.1 mélynyomó-illesztés számoló motor (L1)
add_executable(test_sub_align src/test_sub_align.cpp)
target_link_libraries(test_sub_align PRIVATE ee_dsp_core Threads::Threads)

# 8d. Tesztalkalmazás: 2.1 mélynyomó-illesztés élő WebSocket-teszt (L2, A út)
add_executable(test_sub_align_live src/test_sub_align_live.cpp)
target_link_libraries(test_sub_align_live PRIVATE ee_dsp_core soxr Threads::Threads)
if(WIN32)
    target_link_libraries(test_sub_align_live PRIVATE ws2_32 iphlpapi shell32 ole32)
endif()

# 8e. Tesztalkalmazás: mérések tára (M1, motor és élő WebSocket-protokoll)
add_executable(test_measurement_archive src/test_measurement_archive.cpp)
target_link_libraries(test_measurement_archive PRIVATE ee_dsp_core soxr Threads::Threads)
if(WIN32)
    target_link_libraries(test_measurement_archive PRIVATE ws2_32 iphlpapi shell32 ole32)
endif()

# 2.x: beépített zenelejátszó (dekóderek: third_party/decoders, megengedő licencek; a hangkimenet platformonként)
set(OPUS_BUILD_SHARED_LIBRARY OFF CACHE BOOL "" FORCE)
set(OPUS_BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(OPUS_BUILD_PROGRAMS OFF CACHE BOOL "" FORCE)
set(OPUS_INSTALL_PKG_CONFIG_MODULE OFF CACHE BOOL "" FORCE)
set(OPUS_INSTALL_CMAKE_CONFIG_MODULE OFF CACHE BOOL "" FORCE)
add_subdirectory(third_party/decoders/opus/opus EXCLUDE_FROM_ALL)
set_target_properties(opus PROPERTIES POSITION_INDEPENDENT_CODE ON)

add_library(aq_decoders STATIC
    src/decoders_impl.c
    src/wavpack_segment.c
    third_party/decoders/alac/ALACDecoder.cpp
    third_party/decoders/opus/ogg/bitwise.c
    third_party/decoders/opus/ogg/framing.c
    third_party/decoders/opus/opusfile/opusfile.c
    third_party/decoders/opus/opusfile/info.c
    third_party/decoders/opus/opusfile/internal.c
    third_party/decoders/opus/opusfile/stream.c
    third_party/decoders/wavpack/src/common_utils.c
    third_party/decoders/wavpack/src/decorr_utils.c
    third_party/decoders/wavpack/src/entropy_utils.c
    third_party/decoders/wavpack/src/extra1.c
    third_party/decoders/wavpack/src/extra2.c
    third_party/decoders/wavpack/src/open_filename.c
    third_party/decoders/wavpack/src/open_legacy.c
    third_party/decoders/wavpack/src/open_raw.c
    third_party/decoders/wavpack/src/open_utils.c
    third_party/decoders/wavpack/src/read_words.c
    third_party/decoders/wavpack/src/tag_utils.c
    third_party/decoders/wavpack/src/tags.c
    third_party/decoders/wavpack/src/unpack.c
    third_party/decoders/wavpack/src/unpack_dsd.c
    third_party/decoders/wavpack/src/unpack_floats.c
    third_party/decoders/wavpack/src/unpack_seek.c
    third_party/decoders/wavpack/src/unpack_utils.c
    third_party/decoders/wavpack/src/unpack3.c
    third_party/decoders/wavpack/src/unpack3_open.c
    third_party/decoders/wavpack/src/unpack3_seek.c
    third_party/dst/dst_decoder.c
)
target_include_directories(aq_decoders SYSTEM PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/decoders
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/decoders/alac
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/decoders/opus/ogg
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/decoders/opus/opusfile
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/decoders/opus/opus/include
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/decoders/wavpack/include
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/dst
)
target_compile_definitions(aq_decoders PRIVATE OP_DISABLE_HTTP=1 ENABLE_LEGACY=1 ENABLE_DSD=1 HAVE___BUILTIN_CLZ=1)
set_target_properties(aq_decoders PROPERTIES C_STANDARD 99 POSITION_INDEPENDENT_CODE ON)
target_compile_options(aq_decoders PRIVATE $<IF:$<C_COMPILER_ID:MSVC>,/w,-w>)
target_link_libraries(aq_decoders PUBLIC opus)
if(NOT WIN32)
    target_link_libraries(aq_decoders PUBLIC m)
endif()
# AAC-dekóder az internetrádióhoz: FAAD2 2.11.4 (third_party/faad2, GPL-2.0-or-later), lebegőpontos változat, DRM nélkül
file(GLOB AQ_FAAD_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/third_party/faad2/libfaad/*.c)
add_library(aq_faad STATIC ${AQ_FAAD_SOURCES})
target_include_directories(aq_faad PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/third_party/faad2/libfaad)
target_include_directories(aq_faad SYSTEM PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/third_party/faad2/include)
target_compile_definitions(aq_faad PRIVATE HAVE_INTTYPES_H=1 HAVE_MEMCPY=1 HAVE_STRING_H=1 HAVE_STRINGS_H=1
    HAVE_SYS_STAT_H=1 HAVE_SYS_TYPES_H=1 HAVE_LRINTF=1 APPLY_DRC PACKAGE_VERSION="2.11.4")
set_target_properties(aq_faad PROPERTIES C_STANDARD 99 POSITION_INDEPENDENT_CODE ON)
target_compile_options(aq_faad PRIVATE $<IF:$<C_COMPILER_ID:MSVC>,/w,-w>)
if(NOT WIN32)
    target_link_libraries(aq_faad PUBLIC m)
endif()

# Monkey's Audio: a MACLib magja (third_party/decoders/mac), csak a saját burkán át (include/ape_frames.hpp)
add_subdirectory(third_party/decoders/mac EXCLUDE_FROM_ALL)
add_library(aq_ape STATIC src/ape_frames.cpp)
target_include_directories(aq_ape PUBLIC ${EE_INCLUDE_DIR})
target_link_libraries(aq_ape PRIVATE aq_maclib)
set_target_properties(aq_ape PROPERTIES POSITION_INDEPENDENT_CODE ON)

# FLAC: a libFLAC dekódere (third_party/decoders/flac), csak a saját burkán át (include/flac_stream.hpp)
add_subdirectory(third_party/decoders/flac EXCLUDE_FROM_ALL)
add_library(aq_flac STATIC src/flac_stream.cpp)
target_include_directories(aq_flac PUBLIC ${EE_INCLUDE_DIR})
target_link_libraries(aq_flac PRIVATE aq_libflac)
set_target_properties(aq_flac PROPERTIES POSITION_INDEPENDENT_CODE ON)

# AAC-ELD és xHE-AAC: libxaac (third_party/decoders/xaac), csak a saját burkán át (include/xaac_frames.hpp)
add_subdirectory(third_party/decoders/xaac EXCLUDE_FROM_ALL)
add_library(aq_xaac_frames STATIC src/xaac_frames.cpp)
target_include_directories(aq_xaac_frames PUBLIC ${EE_INCLUDE_DIR})
target_link_libraries(aq_xaac_frames PRIVATE aq_xaac)
set_target_properties(aq_xaac_frames PROPERTIES POSITION_INDEPENDENT_CODE ON)

add_library(aq_player STATIC src/audio_decoder.cpp src/cue_sheet.cpp src/sacd_iso.cpp src/file_player.cpp src/preload_copy.cpp src/track_memory.cpp src/page_lock.cpp src/quiet_mode.cpp src/play_queue.cpp src/film_folder.cpp src/film_series.cpp src/film_length.cpp src/film_library.cpp src/video_controller.cpp src/playlists.cpp src/marks.cpp src/play_stats.cpp src/smart_lists.cpp src/music_library.cpp
    src/lyrics.cpp src/mpeg_stream.cpp src/radio_stream.cpp src/http_track_decoder.cpp)
target_include_directories(aq_player PUBLIC ${EE_INCLUDE_DIR})
target_link_libraries(aq_player PUBLIC aq_decoders aq_ape aq_flac aq_xaac_frames aq_faad soxr Threads::Threads)
if(WIN32)
    target_link_libraries(aq_player PUBLIC shell32 ole32)   # a Zene ismert mappa (SHGetKnownFolderPath)
    target_link_libraries(aq_player PUBLIC winhttp ws2_32)  # internetrádió (WinHTTP, névfeloldás)
    target_link_libraries(aq_player PUBLIC iphlpapi)        # UPnP: a helyi interfészek és maszkjuk (GetAdaptersAddresses)
endif()
target_compile_definitions(aq_player PRIVATE AQULIFY_VERSION="${PROJECT_VERSION}")   # a rádió-katalógus User-Agentje
set_target_properties(aq_player PROPERTIES POSITION_INDEPENDENT_CODE ON)

# 9r. Tesztalkalmazás: internetrádió (helyi próbaszerverrel: ICY, átirányítás, megszakadás, tiltott címek)
add_executable(test_radio src/test_radio.cpp)
target_link_libraries(test_radio PRIVATE aq_player ee_dsp_core Threads::Threads)
if(WIN32)
    target_link_libraries(test_radio PRIVATE ws2_32 iphlpapi)
endif()
target_compile_definitions(test_radio PRIVATE AQ_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data")

# 9u. Tesztalkalmazás: UPnP / DLNA renderer (SOAP, DIDL-Lite, idő, hibakódok, LastChange, címszabály, SSDP, élő HTTP)
add_executable(test_upnp src/test_upnp.cpp)
target_link_libraries(test_upnp PRIVATE aq_player ee_dsp_core Threads::Threads)
target_compile_definitions(test_upnp PRIVATE AQULIFY_VERSION="${PROJECT_VERSION}" AQ_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data")
if(WIN32)
    target_link_libraries(test_upnp PRIVATE ws2_32 iphlpapi)
endif()

# 9v. Tesztalkalmazás: UPnP-vezérlőpont (streamer-lejátszás 2. fázis, 1. lépés): SOAP-kliens, SCPD, protocolInfo,
#     LastChange, DIDL-Lite írása, címszabály (SSRF), GENA-feliratkozó; önvezérlés a saját renderer ellen a gép
#     magáncímén (AQ_CP_REQUIRE_SELF=1: kötelező); élő mód: test_upnp_cp --live <leírás-URL>
add_executable(test_upnp_cp src/test_upnp_cp.cpp)
target_link_libraries(test_upnp_cp PRIVATE aq_player ee_dsp_core Threads::Threads)
target_compile_definitions(test_upnp_cp PRIVATE AQULIFY_VERSION="${PROJECT_VERSION}" AQ_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data")
if(WIN32)
    target_link_libraries(test_upnp_cp PRIVATE ws2_32 iphlpapi)
endif()

# 9w. Tesztalkalmazás: streamer-médiakiszolgáló (streamer-lejátszás 2. fázis, 2. lépés): Range, az út bontása, token,
#     idegen cím, %2e%2e, fejléckorlátok, NOTIFY-végpont, időkorlátok, a gép magáncímén (AQ_CP_REQUIRE_SELF=1: kötelező);
#     kiszolgáló mód az élő próbához: test_media_server --serve <fájl> (tests/live/media_server_live.py)
add_executable(test_media_server src/test_media_server.cpp)
target_include_directories(test_media_server PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(test_media_server PRIVATE Threads::Threads)
target_compile_definitions(test_media_server PRIVATE AQULIFY_VERSION="${PROJECT_VERSION}" AQ_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data")
if(WIN32)
    target_link_libraries(test_media_server PRIVATE ws2_32 iphlpapi)
endif()

# 9t. Tesztalkalmazás: streamer-cél (streamer-lejátszás 2. fázis, 3. lépés, streamer_bridge.hpp): a valódi
#     StreamerService a valódi lejátszási sorral a saját rendererünket vezérli a gép magáncímén (kiválasztás, sor,
#     SetNext, átvétel, újracsatlakozás; AQ_CP_REQUIRE_SELF=1: kötelező). A hibamódok: tests/live/streamer_target_live.py
add_executable(test_streamer_target src/test_streamer_target.cpp)
target_link_libraries(test_streamer_target PRIVATE aq_player ee_dsp_core Threads::Threads)
target_compile_definitions(test_streamer_target PRIVATE AQULIFY_VERSION="${PROJECT_VERSION}" AQ_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data")
if(WIN32)
    target_link_libraries(test_streamer_target PRIVATE ws2_32 iphlpapi)
endif()

# 9s. Tesztalkalmazás: streamer-felderítés (SSDP-kereső, leíró-XML, mDNS-szolgáltatáslista, LMS, BluOS, összevonás;
#     élő HTTP-próba loopbacken, és ha van magánhálózati cím, ál-eszközös SSDP- és LMS-felderítés)
add_executable(test_streamers src/test_streamers.cpp)
target_include_directories(test_streamers PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(test_streamers PRIVATE Threads::Threads)
target_compile_definitions(test_streamers PRIVATE AQULIFY_VERSION="${PROJECT_VERSION}")
if(WIN32)
    target_link_libraries(test_streamers PRIVATE ws2_32 iphlpapi)
endif()

# 9. Tesztalkalmazás: a beépített lejátszó (dekóderek, címkék, tekerés, a lejátszás vége)
add_executable(test_player src/test_player.cpp)
target_link_libraries(test_player PRIVATE aq_player ee_dsp_core Threads::Threads)   # ee_dsp_core: a híd fejlécei (zenetár-üzenetek)
if(WIN32)
    target_link_libraries(test_player PRIVATE ws2_32 iphlpapi)
endif()
target_compile_definitions(test_player PRIVATE AQ_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data")

# 9a. Tesztalkalmazás: az „Audiofil úri huncutság” motorrésze (szüneteltetés, lapozástiltás, rögzítés, visszaállás)
add_executable(test_quiet src/test_quiet.cpp)
target_link_libraries(test_quiet PRIVATE aq_player ee_dsp_core Threads::Threads)
if(WIN32)
    target_link_libraries(test_quiet PRIVATE ws2_32 iphlpapi)
endif()

# 9b. Tesztalkalmazás: részlet ismétlése, megállás a szám végén és időre, jelölések, és az üzeneteik
add_executable(test_playback src/test_playback.cpp)
target_link_libraries(test_playback PRIVATE aq_player ee_dsp_core Threads::Threads)
if(WIN32)
    target_link_libraries(test_playback PRIVATE ws2_32 iphlpapi)
endif()
target_compile_definitions(test_playback PRIVATE AQ_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data")

# 9v2. Tesztalkalmazás: videó a sorban (motoroldal): elosztó, leállás megvárása, gazda, üzenetek, folytatás, régi mentés
add_executable(test_video_queue src/test_video_queue.cpp)
target_link_libraries(test_video_queue PRIVATE aq_player ee_dsp_core Threads::Threads)
if(WIN32)
    target_link_libraries(test_video_queue PRIVATE ws2_32 iphlpapi)
endif()

# 9v2c. Tesztalkalmazás: listák és a sor filmmel, a híd üzenetein át (jogok, források, mozgatás, visszavonás)
add_executable(test_lists src/test_lists.cpp)
target_link_libraries(test_lists PRIVATE aq_player ee_dsp_core Threads::Threads)
if(WIN32)
    target_link_libraries(test_lists PRIVATE ws2_32 iphlpapi)
endif()

# 9v2b. Tesztalkalmazás: éjszakai mód a valódi láncon (csúcs, bitre azonos visszaállás, foglalás), a kapu és a film
add_executable(test_night src/test_night.cpp)
target_link_libraries(test_night PRIVATE aq_player ee_dsp_core Threads::Threads)
if(WIN32)
    target_link_libraries(test_night PRIVATE ws2_32 iphlpapi)
endif()

# 9v3. Tesztalkalmazás: a film vezérlése utánzott libmpv-vel
add_executable(test_video_film src/test_video_film.cpp src/video_film.cpp)
target_link_libraries(test_video_film PRIVATE aq_player ee_dsp_core Threads::Threads)
if(UNIX AND NOT APPLE)
    target_link_libraries(test_video_film PRIVATE dl)
endif()

# 9v3b. Tesztalkalmazás: a teljes felirat olvasása a valódi libmpv-vel (ha van a gépen), itt előállított filmeken
add_executable(test_video_text src/test_video_text.cpp src/video_thumbs.cpp)
target_link_libraries(test_video_text PRIVATE ee_dsp_core Threads::Threads)
if(UNIX AND NOT APPLE)
    target_link_libraries(test_video_text PRIVATE dl)
endif()

# 9v5. Tesztalkalmazás: a libmpv megkeresése macOS-en; Linuxon is fut, utánzott mappákkal
if(UNIX)
    add_executable(test_video_library src/test_video_library.cpp)
    target_link_libraries(test_video_library PRIVATE Threads::Threads)
endif()

# 9v6. Tesztalkalmazás: kié a hangkimenet, a zenéé vagy a filmé (macOS); Linuxon is fut, utánzott kimenettel
if(NOT WIN32)
    add_executable(test_output_turns src/test_output_turns.cpp)
    target_link_libraries(test_output_turns PRIVATE aq_player ee_dsp_core Threads::Threads)
endif()

# 9v4. Tesztalkalmazás: a film hangja a lejátszó láncába (órajel, cső, tekerés, vége, hangerő); a cső része csak POSIX-on
add_executable(test_video_mini src/test_video_mini.cpp src/video_mini.cpp)   # a kisablak gombjai és helye
target_link_libraries(test_video_mini PRIVATE aq_player)
add_executable(test_video_audio src/test_video_audio.cpp src/video_film.cpp)
target_link_libraries(test_video_audio PRIVATE aq_player ee_dsp_core Threads::Threads)
if(NOT WIN32)
    target_sources(test_video_audio PRIVATE src/film_audio_pipe.cpp)
    target_link_libraries(test_video_audio PRIVATE ${CMAKE_DL_LIBS})
    # Ugyanez úgy, hogy a poll() a hangcsőnél nem ébreszt, mint macOS-en: ott e nélkül minden hangos film lefagyott
    add_executable(test_video_audio_mac src/test_video_audio.cpp src/video_film.cpp src/film_audio_pipe.cpp)
    target_compile_definitions(test_video_audio_mac PRIVATE AQ_TEST_FIFO_NO_WAKE)
    target_link_libraries(test_video_audio_mac PRIVATE aq_player ee_dsp_core Threads::Threads ${CMAKE_DL_LIBS})
endif()

# 9b1. Tesztalkalmazás: dalszöveg (LRC, kódolások, címkék a valódi dekóderekkel, források sorrendje, betöltő, híd)
add_executable(test_lyrics src/test_lyrics.cpp)
target_link_libraries(test_lyrics PRIVATE aq_player ee_dsp_core Threads::Threads)
if(WIN32)
    target_link_libraries(test_lyrics PRIVATE ws2_32 iphlpapi)
endif()
target_compile_definitions(test_lyrics PRIVATE AQ_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data")

# 9b1b. Tesztalkalmazás: egy fájlba mentett lemez (CUE): értelmezés, zenetár, mintapontos és szünetmentes határok
add_executable(test_cue src/test_cue.cpp)
target_link_libraries(test_cue PRIVATE aq_player ee_dsp_core Threads::Threads)
if(WIN32)
    target_link_libraries(test_cue PRIVATE ws2_32 iphlpapi)
endif()
target_compile_definitions(test_cue PRIVATE AQ_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data")

# 9b2. Tesztalkalmazás: a lejátszó saját lánca a megosztott kimenetben (macOS; a logika minden rendszeren tesztelhető)
add_executable(test_shared_player_dsp src/test_shared_player_dsp.cpp)
target_link_libraries(test_shared_player_dsp PRIVATE aq_player ee_dsp_core Threads::Threads)

# 9c. Tesztalkalmazás: felmintavételezés (libsoxr)
add_executable(test_upsample src/test_upsample.cpp)
target_link_libraries(test_upsample PRIVATE aq_player ee_dsp_core soxr Threads::Threads)
if(WIN32)
    target_link_libraries(test_upsample PRIVATE ws2_32 iphlpapi)
endif()

# Nagy felbontás, A rész: DSP-korlát 384 kHz fölött, 352,8–768 kHz, két szálas felmintavételezés, terhelés-tanácsadó
add_executable(test_hires src/test_hires.cpp)
target_link_libraries(test_hires PRIVATE aq_player ee_dsp_core soxr Threads::Threads)
target_include_directories(test_hires PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
if(WIN32)
    target_link_libraries(test_hires PRIVATE ws2_32 iphlpapi)
endif()
# Nagy felbontás, B rész: DSD512 / DSD1024 (fájlok, DSD→PCM minőség és sebesség, natív DSD-csomagolás)
add_executable(test_hires_b src/test_hires_b.cpp)
target_link_libraries(test_hires_b PRIVATE aq_player ee_dsp_core Threads::Threads)
target_include_directories(test_hires_b PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
if(WIN32)
    target_link_libraries(test_hires_b PRIVATE ws2_32 iphlpapi)
endif()
# SRC „Referencia”: parancssori átalakító a lejátszó kódútján (mérőeszköz, nem települ) és a tesztje
add_executable(aqulify-src src/aqulify_src.cpp)
target_link_libraries(aqulify-src PRIVATE aq_player soxr Threads::Threads)
target_include_directories(aqulify-src PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
# Dekóder-mérőeszköz (Hydrogen Audio Test Suite méréshez; csomagba nem kerül)
add_executable(aqulify-dec src/aqulify_dec.cpp)
target_link_libraries(aqulify-dec PRIVATE aq_player soxr Threads::Threads)
target_include_directories(aqulify-dec PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
add_executable(test_src_ref src/test_src_ref.cpp)
target_link_libraries(test_src_ref PRIVATE aq_player soxr Threads::Threads)
target_include_directories(test_src_ref PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
add_executable(test_live_upsample_bridge src/test_live_upsample_bridge.cpp)
target_link_libraries(test_live_upsample_bridge PRIVATE aq_player soxr Threads::Threads)
# A híd kiírt késése a valódihoz mérve (impulzus, virtuális időben)
add_executable(test_bridge_delay src/test_bridge_delay.cpp)
target_link_libraries(test_bridge_delay PRIVATE aq_player soxr Threads::Threads)
target_include_directories(test_live_upsample_bridge PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
add_executable(test_pw_live_upsample src/test_pw_live_upsample.cpp)
target_link_libraries(test_pw_live_upsample PRIVATE aq_player soxr Threads::Threads)
target_include_directories(test_pw_live_upsample PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
add_executable(test_hid_paritas src/test_hid_paritas.cpp)
target_link_libraries(test_hid_paritas PRIVATE aq_player ee_dsp_core soxr Threads::Threads)
target_include_directories(test_hid_paritas PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
if(WIN32)
    target_link_libraries(aqulify-src PRIVATE ws2_32 iphlpapi)
    target_link_libraries(aqulify-dec PRIVATE ws2_32 iphlpapi)
    target_link_libraries(test_src_ref PRIVATE ws2_32 iphlpapi)
    target_link_libraries(test_live_upsample_bridge PRIVATE ws2_32 iphlpapi)
    target_link_libraries(test_pw_live_upsample PRIVATE ws2_32 iphlpapi)
    target_link_libraries(test_hid_paritas PRIVATE ws2_32 iphlpapi)
endif()


# Hibajelentő végpont (Cloudflare Worker POST /report). Üresre állítva a küldés kikapcsol, a felület ezt őszintén jelzi.
set(AQ_REPORT_URL "https://aqulify-hibajelento.gergoeagle.workers.dev/report" CACHE STRING "Hibajelento vegpont URL (ures: nincs kuldes)")
add_compile_definitions(AQ_REPORT_URL="${AQ_REPORT_URL}")

# Beépített hibajelentés, 1. szakasz: őrszem (szívverés), állapotfájl, helyi jelentés, tisztítás, rendellenes vég
add_executable(test_watchdog src/test_watchdog.cpp)
target_link_libraries(test_watchdog PRIVATE ee_dsp_core soxr Threads::Threads)
target_include_directories(test_watchdog PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
if(WIN32)
    target_link_libraries(test_watchdog PRIVATE ws2_32 iphlpapi shell32 ole32 advapi32)
    # A [15] csoport a saját térképfájljából keresi vissza a hibázó függvényt
    target_compile_definitions(test_watchdog PRIVATE AQ_CRASH_SYMBOL_PY="${CMAKE_CURRENT_SOURCE_DIR}/tools/crash_symbol.py")
    if(MINGW)
        target_link_options(test_watchdog PRIVATE "-Wl,-Map=$<TARGET_FILE_DIR:test_watchdog>/test_watchdog.map")
    endif()
endif()

# Valódi túlterhelés-érzékelés, 1a lépés: közös mérőszám-szerkezet, halmozott számlálók, CPU-idő hányad
add_executable(test_rt_load_stats src/test_rt_load_stats.cpp)
target_link_libraries(test_rt_load_stats PRIVATE ee_dsp_core Threads::Threads)
target_include_directories(test_rt_load_stats PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
if(WIN32)
    target_link_libraries(test_rt_load_stats PRIVATE ws2_32 iphlpapi)
endif()

# Valódi túlterhelés-érzékelés, 2. lépés: a tiszta döntési logika (állapotgép, tulajdonítás, rangsor, régi mezők)
add_executable(test_overload src/test_overload.cpp)
target_link_libraries(test_overload PRIVATE ee_dsp_core Threads::Threads)
target_include_directories(test_overload PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
if(WIN32)
    target_link_libraries(test_overload PRIVATE ws2_32 iphlpapi)
endif()

# Valódi túlterhelés-érzékelés, 3a-2 lépés: a másodpercenkénti figyelő (források, simítás, beállás, JSON-mezők, szál)
add_executable(test_load_watcher src/test_load_watcher.cpp)
target_link_libraries(test_load_watcher PRIVATE ee_dsp_core Threads::Threads)
target_include_directories(test_load_watcher PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
if(WIN32)
    target_link_libraries(test_load_watcher PRIVATE ws2_32 iphlpapi)
endif()

# Valódi túlterhelés-érzékelés, 3b lépés: a könnyítő lépések beírása, mezőnkénti visszavonás, pillanatkép-fájl
add_executable(test_load_advisor_actions src/test_load_advisor_actions.cpp)
target_link_libraries(test_load_advisor_actions PRIVATE ee_dsp_core Threads::Threads)
target_include_directories(test_load_advisor_actions PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
if(WIN32)
    target_link_libraries(test_load_advisor_actions PRIVATE ws2_32 iphlpapi)
endif()

# Túlterhelés-tanácsadó, 1w lépés: a motor oldali közös vezérlő (Windows, később macOS) és a K3 szabály (az EQ nem áll le)
add_executable(test_load_advisor_engine src/test_load_advisor_engine.cpp)
target_link_libraries(test_load_advisor_engine PRIVATE ee_dsp_core Threads::Threads)
target_include_directories(test_load_advisor_engine PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
if(WIN32)
    target_link_libraries(test_load_advisor_engine PRIVATE ws2_32 iphlpapi)
endif()

# Valódi túlterhelés-érzékelés, 1. lépés: mérőprogram a 6.3 lista hat méréséhez (nem CI-célpont).
# A teljes buildbe nem kerül; kézzel: cmake --build build --target bench_overload
add_executable(bench_overload EXCLUDE_FROM_ALL src/bench_overload.cpp)
target_link_libraries(bench_overload PRIVATE aq_player ee_dsp_core soxr Threads::Threads)
target_include_directories(bench_overload PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
if(WIN32)
    target_link_libraries(bench_overload PRIVATE ws2_32 iphlpapi)
endif()

# Beépített hibajelentés, küldő: hozzájárulás, méretkorlát, tisztítás, helyi HTTP-próba (curl / WinHTTP)
add_executable(test_report_sender src/test_report_sender.cpp)
target_link_libraries(test_report_sender PRIVATE ee_dsp_core Threads::Threads)
target_include_directories(test_report_sender PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
if(WIN32)
    target_link_libraries(test_report_sender PRIVATE ws2_32 iphlpapi winhttp)
endif()

# Képernyő nélküli (headless) Raspberry Pi párosítás, claim-biztonság, migráció, hangerő-őrző és aqulify-reset
add_executable(test_headless_pairing src/test_headless_pairing.cpp)
target_compile_definitions(test_headless_pairing PRIVATE AQULIFY_VERSION="${PROJECT_VERSION}")
target_link_libraries(test_headless_pairing PRIVATE ee_dsp_core soxr Threads::Threads)
target_include_directories(test_headless_pairing PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
if(WIN32)
    target_link_libraries(test_headless_pairing PRIVATE ws2_32 iphlpapi)
endif()

# Linux párosítási mód (headless/normál), localAddresses() rangsorolás és Bluetooth platform-jelzés
add_executable(test_linux_pairing src/test_linux_pairing.cpp)
target_compile_definitions(test_linux_pairing PRIVATE AQULIFY_VERSION="${PROJECT_VERSION}")
target_link_libraries(test_linux_pairing PRIVATE ee_dsp_core soxr Threads::Threads)
target_include_directories(test_linux_pairing PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
if(WIN32)
    target_link_libraries(test_linux_pairing PRIVATE ws2_32 iphlpapi)
endif()

# Linux Bluetooth RFCOMM szerver (BlueZ Profile1 a D-Bus-on): üzenetkódolás, állapotgép, hamis démon, híd
add_executable(test_bt_bluez src/test_bt_bluez.cpp)
target_compile_definitions(test_bt_bluez PRIVATE AQULIFY_VERSION="${PROJECT_VERSION}")
target_link_libraries(test_bt_bluez PRIVATE ee_dsp_core soxr Threads::Threads)
target_include_directories(test_bt_bluez PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
if(WIN32)
    target_link_libraries(test_bt_bluez PRIVATE ws2_32 iphlpapi)
endif()

# MPRIS lejátszásvezérlés metódus-választás, fallback és PII-mentes napló
add_executable(test_mpris_control src/test_mpris_control.cpp)
target_include_directories(test_mpris_control PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)

# Állapotváltás-napló hiszterézis / debounce teszt
add_executable(test_log_debounce src/test_log_debounce.cpp)
target_include_directories(test_log_debounce PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)

# PipeWire közvetlen módú „beragadt csend” őr (szünet utáni néma kimenet) egységtesztje
add_executable(test_silence_watchdog src/test_silence_watchdog.cpp)
target_include_directories(test_silence_watchdog PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)

# A lánc késésének jelzése a rendszer felé (kép és hang szinkronja): késés-összegző és változásfigyelő egységtesztje
add_executable(test_pw_latency src/test_pw_latency.cpp)
target_include_directories(test_pw_latency PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)

# A hang késésének átadása a böngészőbővítménynek (Windows, macOS): a böngésző indítja, a motor által kiírt számot adja
# tovább. Linuxon csak a teszteknek fordul, ott a rendszer jelzi a késést.
add_executable(aqulify-av-delay src/av_delay_host.cpp)
target_include_directories(aqulify-av-delay PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(aqulify-av-delay PRIVATE Threads::Threads)
add_executable(test_av_delay src/test_av_delay.cpp)
target_link_libraries(test_av_delay PRIVATE ee_dsp_core Threads::Threads)

# 9b. Tesztalkalmazás: DSD (.dsf/.dff) fejléc, FIR szűrő, PCM dekódolás, tekerés, ID3v2, DST elutasítás, DoP 1.1
add_executable(test_dsd src/test_dsd.cpp)
target_link_libraries(test_dsd PRIVATE aq_player Threads::Threads)

if(WIN32)
    # ------------------------------------------------------------------
    # Windows: Aqulify.exe motor + Aqulify.dll (Equalizer APO plugin, VST 2.4 ABI)
    # ------------------------------------------------------------------
    option(BUILD_WINDOWS_ENGINE "Aqulify.exe Windows motor (WASAPI loopback + plugin híd)" ON)
    option(BUILD_EQAPO_PLUGIN "Aqulify.dll Equalizer APO plugin (VST 2.4 bináris interfész)" ON)
    set(BUILD_PIPEWIRE_PLUGIN OFF CACHE BOOL "" FORCE)

    enable_language(RC)
    # Az .rc fájlok UTF-8 kódolásúak (ékezetes szövegek): az llvm-windres alapból ANSI kódlapot feltételez,
    # és a beemelt (#include) fájlokban a "#pragma code_page" nem hat
    if(MINGW)
        string(APPEND CMAKE_RC_FLAGS " -c 65001")
    endif()
    set(EE_RES_DIR ${CMAKE_CURRENT_SOURCE_DIR}/windows/resources)
    string(REPLACE "." "," AA_VER_COMMA "${PROJECT_VERSION},0")

    # Verzióinformáció fájlonként
    function(ee_version_rc out name file desc desc_hu filetype)
        set(AA_NAME "${name}")
        set(AA_FILE "${file}")
        set(AA_DESC "${desc}")
        set(AA_DESC_HU "${desc_hu}")
        set(AA_FILETYPE "${filetype}")
        configure_file(${EE_RES_DIR}/version.rc.in ${CMAKE_CURRENT_BINARY_DIR}/${out} @ONLY)
    endfunction()
    ee_version_rc(engine_version.rc "Aqulify" "Aqulify.exe" "Aqulify engine (tray app)" "Aqulify motor (tálcás háttéralkalmazás)" "VFT_APP")
    ee_version_rc(plugin_version.rc "Aqulify" "Aqulify.dll" "Aqulify Equalizer APO plugin (VST 2.4)" "Aqulify Equalizer APO plugin (VST 2.4)" "VFT_DLL")
    ee_version_rc(gui_version.rc "Aqulify" "AqulifyGui.exe" "Aqulify window (WebView2)" "Aqulify felület (WebView2 ablak)" "VFT_APP")
    ee_version_rc(setup_version.rc "Aqulify-Setup" "Aqulify-Setup.exe" "Aqulify Setup" "Aqulify telepítő" "VFT_APP")

    if(BUILD_WINDOWS_ENGINE)
        add_executable(Aqulify WIN32 windows/engine/aether_engine.cpp src/mic_capture.cpp ${EE_RES_DIR}/engine.rc)
        # Mikrofonfelvétel (WASAPI) alaptesztje – hangeszköz nélküli CI-gépen is fut
        add_executable(test_mic_basic src/test_mic_basic.cpp src/mic_capture.cpp)
        target_include_directories(test_mic_basic PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
        target_link_libraries(test_mic_basic PRIVATE ole32 oleaut32 uuid)
        # S3: néma próba a nyers (RAW) mikrofonfelvételhez és a hálózati brummhoz (csak felvevőeszközt nyit meg)
        # L4: a --measure-path mód a mérés valódi útját is hívja (MeasurementSession, createMicCapture)
        add_executable(test_mic_raw src/test_mic_raw.cpp src/mic_capture.cpp)
        target_include_directories(test_mic_raw PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
        target_link_libraries(test_mic_raw PRIVATE ee_dsp_core soxr Threads::Threads ole32 oleaut32 uuid advapi32)
        target_include_directories(Aqulify PRIVATE ${EE_RES_DIR} ${CMAKE_CURRENT_BINARY_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/include
            ${CMAKE_CURRENT_SOURCE_DIR}/third_party/asiosdk/common)   # ASIO-kimenet (Steinberg ASIO SDK 2.3.4, GPLv3)
        target_link_libraries(Aqulify PRIVATE ee_dsp_core aq_player ws2_32 iphlpapi ole32 oleaut32 shell32 shlwapi advapi32 user32 uuid avrt winhttp)
        # 2.x: a beépített lejátszó parancssori indítója (konzolos program)
        add_executable(aqulify-play src/aqulify_play.cpp)
        target_link_libraries(aqulify-play PRIVATE ws2_32)
        target_compile_definitions(aqulify-play PRIVATE UNICODE _UNICODE)
        if(MINGW)
            target_link_options(aqulify-play PRIVATE -municode)   # wmain: Unicode parancssor
        endif()
        # A lejátszó WASAPI-kimenetének próbája néma fájllal (hangeszköz nélkül kihagyja)
        add_executable(player_out_check windows/tools/player_out_check.cpp)
        target_include_directories(player_out_check PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/windows/engine)
        target_link_libraries(player_out_check PRIVATE aq_player ee_dsp_core ole32 uuid avrt)
        # Néma próba: melyik program szól, és mit döntene az élő korlát (csak olvas, hangfolyamot nem nyit)
        add_executable(live_source_check windows/tools/live_source_check.cpp)
        target_include_directories(live_source_check PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include ${CMAKE_CURRENT_SOURCE_DIR}/windows/engine)
        target_link_libraries(live_source_check PRIVATE aq_player ee_dsp_core ole32 uuid)
        target_compile_definitions(Aqulify PRIVATE UNICODE _UNICODE AQULIFY_VERSION="${PROJECT_VERSION}")
        # A főszál verme 1 MB: 192 KB-nál nagyobb keretnél (a main is) a fordítás hibával megáll, lásd test_dsp
        if(NOT MSVC)
            target_compile_options(Aqulify PRIVATE -Wframe-larger-than=196608 -Werror=frame-larger-than)
        endif()
        if(MINGW)
            # Térképfájl a hibajelentések címeihez (tools/crash_symbol.py); az exe tartalmát nem változtatja meg
            target_link_options(Aqulify PRIVATE "-Wl,-Map=$<TARGET_FILE_DIR:Aqulify>/Aqulify.map")
        endif()
        if(MSVC)
            target_link_options(Aqulify PRIVATE /ENTRY:mainCRTStartup /MANIFEST:NO)
            set_property(TARGET Aqulify PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded")
        endif()
    endif()

    # Grafikus felület saját ablakban (WebView2; a webview/webview 0.12.0 beépített betöltőjével, WebView2Loader.dll nélkül)
    if(BUILD_WINDOWS_ENGINE)
        # Videó az ablakban (libmpv, futás közben, ellenőrzötten betöltve): a Direct3D és a DirectComposition a rendszer része
        set(AQ_VIDEO_WIN_SRC windows/gui/video_surface_win.cpp windows/gui/video_gpu_win.cpp windows/gui/video_platform_win.cpp windows/gui/video_package_win.cpp
            windows/gui/video_mini_win.cpp src/video_mini.cpp)
        set_source_files_properties(windows/gui/video_window_win.cpp windows/tools/video_layer_check.cpp
            windows/tools/video_film_check.cpp windows/tools/video_size_check.cpp src/test_video_win.cpp ${AQ_VIDEO_WIN_SRC} PROPERTIES COMPILE_DEFINITIONS "_WIN32_WINNT=0x0A00;WINVER=0x0A00")   # Windows 10: GetDpiForWindow, DirectComposition-ablak
        set(AQ_VIDEO_WIN_LIB d3d11 dxgi dcomp dwmapi windowscodecs winhttp ole32 oleaut32 shell32 shlwapi user32 gdi32 uuid)
        add_executable(AqulifyGui WIN32 windows/gui/aether_gui.cpp windows/gui/video_window_win.cpp ${AQ_VIDEO_WIN_SRC}
            src/video_film.cpp src/video_thumbs.cpp ${EE_RES_DIR}/gui.rc)
        target_link_libraries(AqulifyGui PRIVATE ${AQ_VIDEO_WIN_LIB})
        target_include_directories(AqulifyGui PRIVATE ${EE_RES_DIR} ${CMAKE_CURRENT_BINARY_DIR} ${EE_INCLUDE_DIR}
            ${CMAKE_CURRENT_SOURCE_DIR}/windows/third_party ${CMAKE_CURRENT_SOURCE_DIR}/windows/third_party/webview2)
        target_compile_definitions(AqulifyGui PRIVATE UNICODE _UNICODE AQULIFY_VERSION="${PROJECT_VERSION}")
        target_link_libraries(AqulifyGui PRIVATE advapi32 ole32 oleaut32 shell32 shlwapi user32 version dwmapi uuid)
        if(MINGW)
            target_link_options(AqulifyGui PRIVATE -municode -static)
        endif()
        if(MSVC)
            target_link_options(AqulifyGui PRIVATE /MANIFEST:NO)
            set_property(TARGET AqulifyGui PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded")
        endif()

        # A videó windowsos részeinek tesztje; a betöltőhöz két saját próba-DLL (2-es és 3-as főverzió) a tesztbe ágyazva
        foreach(major 2 3)
            add_library(video_fake_mpv${major} SHARED src/test_video_fake_dll.cpp)
            target_include_directories(video_fake_mpv${major} PRIVATE ${EE_INCLUDE_DIR})
            target_compile_definitions(video_fake_mpv${major} PRIVATE AQ_FAKE_MAJOR=${major})
            set_target_properties(video_fake_mpv${major} PROPERTIES PREFIX "" RUNTIME_OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR})
        endforeach()
        file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/test_video_win_dll.rc
            "1 10 \"${CMAKE_CURRENT_BINARY_DIR}/video_fake_mpv2.dll\"\n2 10 \"${CMAKE_CURRENT_BINARY_DIR}/video_fake_mpv3.dll\"\n")
        set_source_files_properties(${CMAKE_CURRENT_BINARY_DIR}/test_video_win_dll.rc PROPERTIES
            OBJECT_DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/video_fake_mpv2.dll;${CMAKE_CURRENT_BINARY_DIR}/video_fake_mpv3.dll")
        add_executable(test_video_win src/test_video_win.cpp src/video_film.cpp ${AQ_VIDEO_WIN_SRC}
            ${CMAKE_CURRENT_BINARY_DIR}/test_video_win_dll.rc)
        add_dependencies(test_video_win video_fake_mpv2 video_fake_mpv3)
        target_include_directories(test_video_win PRIVATE ${EE_INCLUDE_DIR})
        target_compile_definitions(test_video_win PRIVATE UNICODE _UNICODE)
        target_link_libraries(test_video_win PRIVATE ${AQ_VIDEO_WIN_LIB})
        # Kézi próbák bejelentkezett asztalon (a tesztkörben nem futnak): a rétegek utánzott filmmel, és valódi film, hang nélkül
        add_executable(video_layer_check WIN32 EXCLUDE_FROM_ALL windows/tools/video_layer_check.cpp windows/gui/video_surface_win.cpp ${EE_RES_DIR}/gui.rc)
        add_executable(video_film_check WIN32 EXCLUDE_FROM_ALL windows/tools/video_film_check.cpp windows/gui/video_window_win.cpp ${AQ_VIDEO_WIN_SRC}
            src/video_film.cpp src/video_thumbs.cpp ${EE_RES_DIR}/gui.rc)
        add_executable(video_size_check EXCLUDE_FROM_ALL windows/tools/video_size_check.cpp src/video_film.cpp)   # ablak nélkül
        foreach(tool video_layer_check video_film_check video_size_check)
            target_include_directories(${tool} PRIVATE ${EE_RES_DIR} ${CMAKE_CURRENT_BINARY_DIR} ${EE_INCLUDE_DIR}
                ${CMAKE_CURRENT_SOURCE_DIR}/windows/third_party ${CMAKE_CURRENT_SOURCE_DIR}/windows/third_party/webview2)
            target_compile_definitions(${tool} PRIVATE UNICODE _UNICODE)
            target_link_libraries(${tool} PRIVATE advapi32 version dwmapi ${AQ_VIDEO_WIN_LIB})
            if(MINGW)
                target_link_options(${tool} PRIVATE -municode -static)
            endif()
        endforeach()
    endif()

    option(BUILD_WINDOWS_SETUP "Aqulify-Setup.exe telepítő (a motort és a plugint is beágyazza)" ON)

    if(BUILD_EQAPO_PLUGIN)
        add_library(AqulifyPlugin SHARED windows/plugin/aether_vst2.cpp windows/plugin/aether_vst2.def ${EE_RES_DIR}/plugin.rc)
        target_include_directories(AqulifyPlugin PRIVATE ${EE_RES_DIR} ${CMAKE_CURRENT_BINARY_DIR})
        set_target_properties(AqulifyPlugin PROPERTIES OUTPUT_NAME "Aqulify" PREFIX "")
        target_link_libraries(AqulifyPlugin PRIVATE ee_dsp_core advapi32)
        if(MSVC)
            # Statikus MSVC futtatókörnyezet (/MT): az audiodg.exe-be töltött DLL ne függjön a VC++ redisttől
            set_property(TARGET AqulifyPlugin PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded")
        endif()
    endif()

    # Teszt-hoszt: az Equalizer APO betöltési sorrendjét utánozza (a plugin önálló kipróbálásához)
    add_executable(eqapo_host_sim windows/tools/eqapo_host_sim.cpp)

    if(BUILD_WINDOWS_SETUP AND BUILD_WINDOWS_ENGINE AND BUILD_EQAPO_PLUGIN)
        # A beágyazandó fájlok egy átmeneti mappába kerülnek; a .rc fix útvonalakkal hivatkozik rájuk
        set(EE_PAYLOAD_DIR ${CMAKE_CURRENT_BINARY_DIR}/payload)
        # Aláírt kiadáshoz: a motor, a felület és a plugin a SignPath által aláírt példányból kerül a telepítőbe
        set(EE_SIGNED_BINARIES_DIR "" CACHE PATH "Aláírt Aqulify.exe / AqulifyGui.exe / Aqulify.dll mappája (üres: a most fordított fájlok)")
        if(EE_SIGNED_BINARIES_DIR)
            set(EE_SRC_ENGINE ${EE_SIGNED_BINARIES_DIR}/Aqulify.exe)
            set(EE_SRC_PLUGIN ${EE_SIGNED_BINARIES_DIR}/Aqulify.dll)
            set(EE_SRC_GUIAPP ${EE_SIGNED_BINARIES_DIR}/AqulifyGui.exe)
        else()
            set(EE_SRC_ENGINE $<TARGET_FILE:Aqulify>)
            set(EE_SRC_PLUGIN $<TARGET_FILE:AqulifyPlugin>)
            set(EE_SRC_GUIAPP $<TARGET_FILE:AqulifyGui>)
        endif()
        set(EE_PAYLOAD_SOURCES
            ${CMAKE_CURRENT_SOURCE_DIR}/gui_integrated_system.html
            ${CMAKE_CURRENT_SOURCE_DIR}/gui5/dist/index.html
            ${CMAKE_CURRENT_SOURCE_DIR}/gui5/dist/app.js
            ${CMAKE_CURRENT_SOURCE_DIR}/gui5/dist/app.css
            ${CMAKE_CURRENT_SOURCE_DIR}/autoeq_index.js
            ${CMAKE_CURRENT_SOURCE_DIR}/gui_i18n.js
            ${CMAKE_CURRENT_SOURCE_DIR}/import_parser.js
            ${CMAKE_CURRENT_SOURCE_DIR}/windows/third_party/three/three.min.js
            ${CMAKE_CURRENT_SOURCE_DIR}/windows/third_party/three/LICENSE
            ${CMAKE_CURRENT_SOURCE_DIR}/third_party/soxr/LICENCE
            ${CMAKE_CURRENT_SOURCE_DIR}/third_party/faad2/COPYING
            ${CMAKE_CURRENT_SOURCE_DIR}/third_party/asiosdk/LICENSE.txt
            ${CMAKE_CURRENT_SOURCE_DIR}/third_party/fonts/Inter-OFL.txt
            ${CMAKE_CURRENT_SOURCE_DIR}/third_party/THIRD-PARTY-LICENSES.txt
            ${CMAKE_CURRENT_SOURCE_DIR}/windows/README_WINDOWS.md)
        add_custom_command(
            OUTPUT ${EE_PAYLOAD_DIR}/payload.stamp
            COMMAND ${CMAKE_COMMAND} -E make_directory ${EE_PAYLOAD_DIR}
            COMMAND ${CMAKE_COMMAND} -E copy ${EE_SRC_ENGINE} ${EE_PAYLOAD_DIR}/engine.bin
            COMMAND ${CMAKE_COMMAND} -E copy ${EE_SRC_PLUGIN} ${EE_PAYLOAD_DIR}/plugin.bin
            COMMAND ${CMAKE_COMMAND} -E copy ${EE_SRC_GUIAPP} ${EE_PAYLOAD_DIR}/guiapp.bin
            COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_CURRENT_SOURCE_DIR}/gui_integrated_system.html ${EE_PAYLOAD_DIR}/gui.bin
            COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_CURRENT_SOURCE_DIR}/gui5/dist/index.html ${EE_PAYLOAD_DIR}/gui5_html.bin
            COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_CURRENT_SOURCE_DIR}/gui5/dist/app.js ${EE_PAYLOAD_DIR}/gui5_js.bin
            COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_CURRENT_SOURCE_DIR}/gui5/dist/app.css ${EE_PAYLOAD_DIR}/gui5_css.bin
            COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_CURRENT_SOURCE_DIR}/autoeq_index.js ${EE_PAYLOAD_DIR}/autoeq.bin
            COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_CURRENT_SOURCE_DIR}/gui_i18n.js ${EE_PAYLOAD_DIR}/i18n.bin
            COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_CURRENT_SOURCE_DIR}/import_parser.js ${EE_PAYLOAD_DIR}/importparser.bin
            COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_CURRENT_SOURCE_DIR}/windows/third_party/three/three.min.js ${EE_PAYLOAD_DIR}/three.bin
            COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_CURRENT_SOURCE_DIR}/windows/third_party/three/LICENSE ${EE_PAYLOAD_DIR}/threelic.bin
            COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_CURRENT_SOURCE_DIR}/third_party/soxr/LICENCE ${EE_PAYLOAD_DIR}/soxrlic.bin
            COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_CURRENT_SOURCE_DIR}/third_party/faad2/COPYING ${EE_PAYLOAD_DIR}/faadlic.bin
            COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_CURRENT_SOURCE_DIR}/third_party/asiosdk/LICENSE.txt ${EE_PAYLOAD_DIR}/asiolic.bin
            COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_CURRENT_SOURCE_DIR}/third_party/fonts/Inter-OFL.txt ${EE_PAYLOAD_DIR}/interlic.bin
            COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_CURRENT_SOURCE_DIR}/third_party/THIRD-PARTY-LICENSES.txt ${EE_PAYLOAD_DIR}/thirdpartylic.bin
            COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_CURRENT_SOURCE_DIR}/windows/README_WINDOWS.md ${EE_PAYLOAD_DIR}/readme.bin
            COMMAND ${CMAKE_COMMAND} -E touch ${EE_PAYLOAD_DIR}/payload.stamp
            DEPENDS Aqulify AqulifyPlugin AqulifyGui ${EE_PAYLOAD_SOURCES}
            COMMENT "Telepítő csomag összeállítása")
        file(WRITE ${EE_PAYLOAD_DIR}/index.txt
            "FILE_ENGINE|Aqulify.exe\n"
            "FILE_GUIAPP|AqulifyGui.exe\n"
            "FILE_PLUGIN|plugin\\Aqulify.dll\n"
            "FILE_GUI|gui\\gui_integrated_system.html\n"
            "FILE_GUI5_HTML|gui\\gui5\\index.html\n"
            "FILE_GUI5_JS|gui\\gui5\\app.js\n"
            "FILE_GUI5_CSS|gui\\gui5\\app.css\n"
            "FILE_AUTOEQ|gui\\autoeq_index.js\n"
            "FILE_I18N|gui\\gui_i18n.js\n"
            "FILE_IMPORTJS|gui\\import_parser.js\n"
            "FILE_THREE|gui\\three.min.js\n"
            "FILE_THREELIC|gui\\three.js-LICENSE.txt\n"
            "FILE_SOXRLIC|gui\\libsoxr-LICENSE.txt\n"
            "FILE_FAADLIC|gui\\faad2-COPYING.txt\n"
            "FILE_ASIOLIC|gui\\asiosdk-LICENSE.txt\n"
            "FILE_INTERLIC|gui\\Inter-OFL.txt\n"
            "FILE_THIRDPARTYLIC|gui\\THIRD-PARTY-LICENSES.txt\n"
            "FILE_README|OLVASS_EL.md\n")
        file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/setup_payload.rc
            "PAYLOAD_INDEX RCDATA \"${EE_PAYLOAD_DIR}/index.txt\"\n"
            "FILE_ENGINE RCDATA \"${EE_PAYLOAD_DIR}/engine.bin\"\n"
            "FILE_GUIAPP RCDATA \"${EE_PAYLOAD_DIR}/guiapp.bin\"\n"
            "FILE_PLUGIN RCDATA \"${EE_PAYLOAD_DIR}/plugin.bin\"\n"
            "FILE_GUI RCDATA \"${EE_PAYLOAD_DIR}/gui.bin\"\n"
            "FILE_GUI5_HTML RCDATA \"${EE_PAYLOAD_DIR}/gui5_html.bin\"\n"
            "FILE_GUI5_JS RCDATA \"${EE_PAYLOAD_DIR}/gui5_js.bin\"\n"
            "FILE_GUI5_CSS RCDATA \"${EE_PAYLOAD_DIR}/gui5_css.bin\"\n"
            "FILE_AUTOEQ RCDATA \"${EE_PAYLOAD_DIR}/autoeq.bin\"\n"
            "FILE_I18N RCDATA \"${EE_PAYLOAD_DIR}/i18n.bin\"\n"
            "FILE_IMPORTJS RCDATA \"${EE_PAYLOAD_DIR}/importparser.bin\"\n"
            "FILE_THREE RCDATA \"${EE_PAYLOAD_DIR}/three.bin\"\n"
            "FILE_THREELIC RCDATA \"${EE_PAYLOAD_DIR}/threelic.bin\"\n"
            "FILE_SOXRLIC RCDATA \"${EE_PAYLOAD_DIR}/soxrlic.bin\"\n"
            "FILE_FAADLIC RCDATA \"${EE_PAYLOAD_DIR}/faadlic.bin\"\n"
            "FILE_ASIOLIC RCDATA \"${EE_PAYLOAD_DIR}/asiolic.bin\"\n"
            "FILE_INTERLIC RCDATA \"${EE_PAYLOAD_DIR}/interlic.bin\"\n"
            "FILE_THIRDPARTYLIC RCDATA \"${EE_PAYLOAD_DIR}/thirdpartylic.bin\"\n"
            "FILE_README RCDATA \"${EE_PAYLOAD_DIR}/readme.bin\"\n")
        set_source_files_properties(${EE_RES_DIR}/setup.rc PROPERTIES OBJECT_DEPENDS ${EE_PAYLOAD_DIR}/payload.stamp)
        add_custom_target(AqulifyPayload DEPENDS ${EE_PAYLOAD_DIR}/payload.stamp)

        add_executable(AqulifySetup WIN32 windows/installer/setup.cpp ${EE_RES_DIR}/setup.rc)
        add_dependencies(AqulifySetup AqulifyPayload)
        set_target_properties(AqulifySetup PROPERTIES OUTPUT_NAME "Aqulify-Setup")
        target_include_directories(AqulifySetup PRIVATE ${EE_RES_DIR} ${CMAKE_CURRENT_BINARY_DIR} ${EE_INCLUDE_DIR})
        target_compile_definitions(AqulifySetup PRIVATE UNICODE _UNICODE AQULIFY_VERSION="${PROJECT_VERSION}")
        # wintrust, crypt32, bcrypt: a letöltött külső telepítő ellenőrzése (windows/installer/verified_fetch.hpp)
        target_link_libraries(AqulifySetup PRIVATE comctl32 ole32 oleaut32 shell32 shlwapi winhttp advapi32 user32 gdi32 uuid
            wintrust crypt32 bcrypt)
        if(MINGW)
            target_link_options(AqulifySetup PRIVATE -municode)
        endif()
        if(MSVC)
            target_link_options(AqulifySetup PRIVATE /MANIFEST:NO)
            set_property(TARGET AqulifySetup PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded")
        endif()
    endif()
endif()

# macOS: Aqulify.app (menüsor-ikon, saját ablak és a Core Audio motor egy alkalmazásban)
if(APPLE)
    if(PROJECT_VERSION VERSION_LESS 1.7.1)
        message(FATAL_ERROR "A macOS változat az 1.7.1-gyel indult: régebbi verzió nem fordítható macOS-re")
    endif()
    enable_language(OBJCXX)
    set(CMAKE_OBJCXX_STANDARD 20)
    set(CMAKE_OBJCXX_STANDARD_REQUIRED ON)
    set(AQ_MACOS_MIN "${CMAKE_OSX_DEPLOYMENT_TARGET}")   # az Info.plist LSMinimumSystemVersion értéke
    if(NOT AQ_MACOS_MIN)
        set(AQ_MACOS_MIN 12.0)
    endif()
    set(AQ_MAC_RES ${CMAKE_CURRENT_SOURCE_DIR}/macos/resources)
    set(AQ_MAC_GUI
        ${CMAKE_CURRENT_SOURCE_DIR}/gui_integrated_system.html
        ${CMAKE_CURRENT_SOURCE_DIR}/autoeq_index.js
        ${CMAKE_CURRENT_SOURCE_DIR}/gui_i18n.js
        ${CMAKE_CURRENT_SOURCE_DIR}/import_parser.js
        ${CMAKE_CURRENT_SOURCE_DIR}/windows/third_party/three/three.min.js)
    # Mikrofonfelvétel (Core Audio) alaptesztje – hangeszköz nélküli CI-gépen is fut
    add_executable(test_mic_basic src/test_mic_basic.cpp src/mic_capture.cpp)
    target_include_directories(test_mic_basic PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
    target_link_libraries(test_mic_basic PRIVATE "-framework AudioToolbox" "-framework CoreAudio" "-framework CoreFoundation")
    set(AQ_MAC_LPROJ_LANGS hu en es fr zh de it nl pl ru pt ro el tr fi da nb sv he ja ko cs uk)
    set(AQ_MAC_LPROJ_FILES)
    foreach(_lang ${AQ_MAC_LPROJ_LANGS})
        set(_f ${AQ_MAC_RES}/${_lang}.lproj/InfoPlist.strings)
        list(APPEND AQ_MAC_LPROJ_FILES ${_f})
        set_source_files_properties(${_f} PROPERTIES MACOSX_PACKAGE_LOCATION Resources/${_lang}.lproj)
    endforeach()
    add_executable(Aqulify MACOSX_BUNDLE macos/app/main.mm macos/app/video_view.mm src/film_audio_pipe.cpp macos/engine/mac_engine.mm macos/engine/mac_media.mm src/mic_capture.cpp ${AQ_MAC_GUI}
        ${AQ_MAC_RES}/Aqulify.icns ${AQ_MAC_LPROJ_FILES})
    set_source_files_properties(${AQ_MAC_GUI} PROPERTIES MACOSX_PACKAGE_LOCATION Resources/gui)
    set_source_files_properties(${AQ_MAC_RES}/Aqulify.icns PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    set_target_properties(Aqulify PROPERTIES
        MACOSX_BUNDLE_INFO_PLIST ${CMAKE_CURRENT_SOURCE_DIR}/macos/Info.plist.in
        MACOSX_BUNDLE_GUI_IDENTIFIER io.github.szorgos.Aqulify
        MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION}
        MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION})
    target_include_directories(Aqulify PRIVATE macos/engine ${CMAKE_CURRENT_SOURCE_DIR}/include)
    target_compile_options(Aqulify PRIVATE -fobjc-arc)
    target_compile_definitions(Aqulify PRIVATE AQULIFY_VERSION="${PROJECT_VERSION}")
    target_link_libraries(Aqulify PRIVATE ee_dsp_core aq_player Threads::Threads
        "-framework AppKit" "-framework AudioToolbox" "-framework CoreAudio" "-framework CoreFoundation"
        "-framework Foundation" "-framework ServiceManagement" "-framework UniformTypeIdentifiers" "-framework WebKit"
        "-framework IOSurface" "-framework QuartzCore")

    # A videófolyamat (macos/video/video_xpc.h): XPC-szolgáltatás az alkalmazásban. A libmpv csak ebbe töltődik be.
    # Kikapcsolva nem kerül az alkalmazásba: a program videó nélkül épül, és a felület sem kínálja fel (Core::videoBuiltIn).
    option(AQ_MAC_VIDEO "Videólejátszás macOS-en (kísérleti)" ON)
    if(AQ_MAC_VIDEO)
        set(AQ_MAC_VIDEO_ID io.github.szorgos.Aqulify.video)   # ugyanaz, mint az AQ_MAC_VIDEO_SERVICE
        add_executable(AqulifyVideo MACOSX_BUNDLE macos/video/video_service.mm macos/video/video_platform_mac.mm src/video_film.cpp src/video_thumbs.cpp)
        set_target_properties(AqulifyVideo PROPERTIES
            BUNDLE_EXTENSION xpc
            OUTPUT_NAME ${AQ_MAC_VIDEO_ID}
            MACOSX_BUNDLE_INFO_PLIST ${CMAKE_CURRENT_SOURCE_DIR}/macos/video/Info.plist.in
            MACOSX_BUNDLE_GUI_IDENTIFIER ${AQ_MAC_VIDEO_ID}
            MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION}
            MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION})
        target_include_directories(AqulifyVideo PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
        target_compile_options(AqulifyVideo PRIVATE -fobjc-arc)
        target_link_libraries(AqulifyVideo PRIVATE aq_player ee_dsp_core Threads::Threads "-framework Foundation" "-framework IOSurface" "-framework OpenGL"
            "-framework CoreGraphics" "-framework ImageIO")
        add_dependencies(Aqulify AqulifyVideo)
        add_custom_command(TARGET Aqulify POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_directory $<TARGET_BUNDLE_DIR:AqulifyVideo>
                    $<TARGET_BUNDLE_CONTENT_DIR:Aqulify>/XPCServices/${AQ_MAC_VIDEO_ID}.xpc)
    endif()
    add_custom_command(TARGET Aqulify POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_CURRENT_SOURCE_DIR}/windows/third_party/three/LICENSE
                $<TARGET_BUNDLE_CONTENT_DIR:Aqulify>/Resources/gui/three.js-LICENSE.txt
        COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_CURRENT_SOURCE_DIR}/third_party/soxr/LICENCE
                $<TARGET_BUNDLE_CONTENT_DIR:Aqulify>/Resources/gui/libsoxr-LICENSE.txt
        COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_CURRENT_SOURCE_DIR}/third_party/faad2/COPYING
                $<TARGET_BUNDLE_CONTENT_DIR:Aqulify>/Resources/gui/faad2-COPYING.txt
        COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_CURRENT_SOURCE_DIR}/third_party/fonts/Inter-OFL.txt
                $<TARGET_BUNDLE_CONTENT_DIR:Aqulify>/Resources/gui/Inter-OFL.txt
        COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_CURRENT_SOURCE_DIR}/third_party/THIRD-PARTY-LICENSES.txt
                $<TARGET_BUNDLE_CONTENT_DIR:Aqulify>/Resources/gui/THIRD-PARTY-LICENSES.txt
        COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/gui5/dist
                $<TARGET_BUNDLE_CONTENT_DIR:Aqulify>/Resources/gui/gui5)

    # 2.x: a beépített lejátszó parancssori indítója macOS-en is
    add_executable(aqulify-play src/aqulify_play.cpp)
    target_link_libraries(aqulify-play PRIVATE Threads::Threads)

    # A lejátszó CoreAudio-kimenetének próbája néma fájllal (hangeszköz nélkül kihagyja)
    add_executable(player_out_check macos/tools/player_out_check.mm)
    target_include_directories(player_out_check PRIVATE macos/engine ${EE_INCLUDE_DIR})
    target_compile_options(player_out_check PRIVATE -fobjc-arc)
    target_link_libraries(player_out_check PRIVATE aq_player ee_dsp_core Threads::Threads
        "-framework AudioToolbox" "-framework CoreAudio" "-framework Foundation")
endif()

# Linux: PipeWire motor (virtuális "Aqulify" kimeneti eszköz) és saját ablakos felület
option(BUILD_PIPEWIRE_PLUGIN "Aqulify PipeWire motor Linuxra" ON)
option(AQULIFY_REQUIRE_VIDEO "Hiba, ha a linuxos ablak videó nélkül épülne (a csomagokhoz)" OFF)
option(BUILD_LINUX_GUI "Saját ablakos felület (WebKitGTK), ha a fejlesztői csomag elérhető" ON)

if(BUILD_PIPEWIRE_PLUGIN AND NOT WIN32 AND NOT APPLE)
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(PIPEWIRE REQUIRED libpipewire-0.3)
    add_executable(aqulify-engine src/pipewire_plugin.cpp src/mic_capture.cpp)
    target_include_directories(aqulify-engine PRIVATE ${PIPEWIRE_INCLUDE_DIRS} ${CMAKE_CURRENT_SOURCE_DIR}/include)

    # Mikrofonfelvétel a szobaméréshez (PipeWire): élő teszt elszigetelt PipeWire-ben – tests/live/mic_live.sh
    add_executable(test_mic_live src/test_mic_live.cpp src/mic_capture.cpp)
    target_include_directories(test_mic_live PRIVATE ${PIPEWIRE_INCLUDE_DIRS} ${CMAKE_CURRENT_SOURCE_DIR}/include)
    target_link_directories(test_mic_live PRIVATE ${PIPEWIRE_LIBRARY_DIRS})
    target_link_libraries(test_mic_live PRIVATE ${PIPEWIRE_LIBRARIES} Threads::Threads)
    # A teljes szobamérés élő tesztje (a motor lejátszója + felvevő + kiértékelés): tests/live/measure_live.sh
    add_executable(test_measure_live src/test_measure_live.cpp src/mic_capture.cpp)
    target_include_directories(test_measure_live PRIVATE ${PIPEWIRE_INCLUDE_DIRS} ${CMAKE_CURRENT_SOURCE_DIR}/include)
    target_link_directories(test_measure_live PRIVATE ${PIPEWIRE_LIBRARY_DIRS})
    target_link_libraries(test_measure_live PRIVATE aq_player ee_dsp_core ${PIPEWIRE_LIBRARIES} Threads::Threads)
    # Szüneteltethető próbaforrás az élő út tesztjéhez (#118): tests/live/live_upsample_live.py, K14j (kiadásba nem kerül)
    add_executable(aq_pause_player tests/live/pause_player.cpp)
    target_include_directories(aq_pause_player PRIVATE ${PIPEWIRE_INCLUDE_DIRS})
    target_link_directories(aq_pause_player PRIVATE ${PIPEWIRE_LIBRARY_DIRS})
    target_link_libraries(aq_pause_player PRIVATE ${PIPEWIRE_LIBRARIES})
    target_link_directories(aqulify-engine PRIVATE ${PIPEWIRE_LIBRARY_DIRS})
    target_link_libraries(aqulify-engine PRIVATE ee_dsp_core aq_player ${PIPEWIRE_LIBRARIES} Threads::Threads)
    target_compile_definitions(aqulify-engine PRIVATE AQULIFY_VERSION="${PROJECT_VERSION}")
    # Csak tesztfordításhoz (alapból KI, kiadásba nem kerül): az élő hibajelentés-próba szándékosan beragaszthatja a híd
    # szálát (AQ_TEST_STALL_PULL_AFTER=<s> környezeti változó) – tests/live/hibajelento_live.py
    option(AQ_TEST_HOOKS "Tesztfordítás: szándékos beragasztás az élő őrszem-próbához" OFF)
    if(AQ_TEST_HOOKS)
        target_compile_definitions(aqulify-engine PRIVATE AQ_TEST_HOOKS=1)
    endif()

    # Tálcaikon Linuxon (StatusNotifierItem, sd-bus): csak ha a libsystemd fejléce megvan; nélküle a motor tálca nélkül fut
    pkg_check_modules(SYSTEMD libsystemd)
    if(SYSTEMD_FOUND)
        target_compile_definitions(aqulify-engine PRIVATE AQ_HAVE_SYSTEMD=1)
        target_include_directories(aqulify-engine PRIVATE ${SYSTEMD_INCLUDE_DIRS})
        target_link_directories(aqulify-engine PRIVATE ${SYSTEMD_LIBRARY_DIRS})
        target_link_libraries(aqulify-engine PRIVATE ${SYSTEMD_LIBRARIES})
        message(STATUS "Linux tálcaikon: libsystemd ${SYSTEMD_VERSION}")
    else()
        message(STATUS "Linux tálcaikon: nincs libsystemd, a motor tálca nélkül épül")
    endif()

    # Közvetlen ALSA-kimenet a beépített lejátszóhoz (kizárólagos, bitpontos mód): csak ha az ALSA fejléce megvan
    pkg_check_modules(ALSA alsa)
    if(ALSA_FOUND)
        target_compile_definitions(aqulify-engine PRIVATE AQ_HAVE_ALSA=1)
        target_include_directories(aqulify-engine PRIVATE ${ALSA_INCLUDE_DIRS})
        target_link_directories(aqulify-engine PRIVATE ${ALSA_LIBRARY_DIRS})
        target_link_libraries(aqulify-engine PRIVATE ${ALSA_LIBRARIES})
        message(STATUS "Közvetlen ALSA-kimenet: alsa ${ALSA_VERSION}")
        # a B rész natív DSD-csomagolásának tesztje az ALSA-fejléccel
        target_compile_definitions(test_hires_b PRIVATE AQ_TEST_ALSA=1)
        target_include_directories(test_hires_b PRIVATE ${ALSA_INCLUDE_DIRS})
        target_link_directories(test_hires_b PRIVATE ${ALSA_LIBRARY_DIRS})
        target_link_libraries(test_hires_b PRIVATE ${ALSA_LIBRARIES})
        if(SYSTEMD_FOUND)
            target_compile_definitions(test_hires_b PRIVATE AQ_HAVE_SYSTEMD=1)
            target_include_directories(test_hires_b PRIVATE ${SYSTEMD_INCLUDE_DIRS})
            target_link_libraries(test_hires_b PRIVATE ${SYSTEMD_LIBRARIES})
        endif()
        # Teszt: az ALSA „null” eszközével (hangkártya nélkül is fut)
        add_executable(test_alsa src/test_alsa.cpp)
        target_include_directories(test_alsa PRIVATE ${ALSA_INCLUDE_DIRS})
        target_link_directories(test_alsa PRIVATE ${ALSA_LIBRARY_DIRS})
        target_link_libraries(test_alsa PRIVATE aq_player ee_dsp_core ${ALSA_LIBRARIES} Threads::Threads)
        target_compile_definitions(test_alsa PRIVATE AQ_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data")
        if(SYSTEMD_FOUND)
            target_compile_definitions(test_alsa PRIVATE AQ_HAVE_SYSTEMD=1)
            target_include_directories(test_alsa PRIVATE ${SYSTEMD_INCLUDE_DIRS})
            target_link_libraries(test_alsa PRIVATE ${SYSTEMD_LIBRARIES})
        endif()
    else()
        message(STATUS "Közvetlen ALSA-kimenet: nincs alsa fejlesztői csomag, a lejátszó csak a PipeWire-en át szól")
    endif()

    # Parancssori indító a beépített lejátszóhoz: aqulify-play <fájl> | play | pause | stop
    add_executable(aqulify-play src/aqulify_play.cpp)

    # PipeWire lejátszó stream újracsatlakozási politika egységtesztje
    add_executable(test_pw_reconnect src/test_pw_reconnect.cpp)
    target_include_directories(test_pw_reconnect PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)

    # Linux: az „Aqulify” mint alapértelmezett kimenet (döntés) egységtesztje
    add_executable(test_linux_default_sink src/test_linux_default_sink.cpp)
    target_include_directories(test_linux_default_sink PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)

    # Linux egyetlen-példány zár (flock) és két telepítés felismerése egységtesztje
    add_executable(test_linux_lock src/test_linux_lock.cpp)
    target_include_directories(test_linux_lock PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
    target_compile_definitions(test_linux_lock PRIVATE AQULIFY_SERVICE_FILE="${CMAKE_CURRENT_BINARY_DIR}/aqulify.service")

    # Hálózati vevő (shairport-sync gyermekfolyamat): név, kimeneti modul, beállítófájl, felügyelő életciklusa
    add_executable(test_net_receiver src/test_net_receiver.cpp)
    target_include_directories(test_net_receiver PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
    target_link_libraries(test_net_receiver PRIVATE Threads::Threads)

    # A linuxos ablak mappás importjának fájlgyűjtője (szűrés, rekurzió, linkek, korlátok)
    add_executable(test_folder_collect src/test_folder_collect.cpp)
    target_include_directories(test_folder_collect PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)

    # A felület rendszerszintű alapértékei (Pi-telepítő → /etc/aqulify/ui-defaults.conf → a linuxos ablak átadja)
    add_executable(test_ui_defaults src/test_ui_defaults.cpp)
    target_include_directories(test_ui_defaults PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
    target_compile_definitions(test_ui_defaults PRIVATE AQ_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")

    # A linuxos ablak kis kijelzős döntései (--kiosk / --fullscreen / --windowed, ?mode=pi, legkisebb méret)
    add_executable(test_pi_window src/test_pi_window.cpp)
    target_include_directories(test_pi_window PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)

    if(BUILD_LINUX_GUI)
        pkg_check_modules(WEBKITGTK IMPORTED_TARGET webkit2gtk-4.1)
        if(NOT WEBKITGTK_FOUND)
            pkg_check_modules(WEBKITGTK IMPORTED_TARGET webkit2gtk-4.0)
        endif()
        pkg_check_modules(GTK3 IMPORTED_TARGET gtk+-3.0)
        if(WEBKITGTK_FOUND AND GTK3_FOUND)
            add_executable(aqulify-gui src/aether_gui_linux.cpp)
            target_include_directories(aqulify-gui PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/windows/third_party ${EE_INCLUDE_DIR}
                                       ${CMAKE_CURRENT_SOURCE_DIR}/include)
            target_link_libraries(aqulify-gui PRIVATE PkgConfig::GTK3 PkgConfig::WEBKITGTK dl)
            target_compile_definitions(aqulify-gui PRIVATE AQULIFY_VERSION="${PROJECT_VERSION}")
            # Videó az ablakban (libmpv, futás közben betöltve): a kép rajzolásához a GTK saját függőségei kellenek
            pkg_check_modules(AQ_VIDEO_WINDOW IMPORTED_TARGET epoxy wayland-client wayland-egl xcb)
            if(AQ_VIDEO_WINDOW_FOUND)
                target_sources(aqulify-gui PRIVATE src/video_window_linux.cpp src/video_mini_linux.cpp src/video_mini_xcb.cpp src/video_mini.cpp src/video_film.cpp src/video_thumbs.cpp src/video_platform_linux.cpp)
                target_link_libraries(aqulify-gui PRIVATE PkgConfig::AQ_VIDEO_WINDOW Threads::Threads)
                target_compile_definitions(aqulify-gui PRIVATE AQ_HAVE_VIDEO_WINDOW)
            else()
                if(AQULIFY_REQUIRE_VIDEO)   # a kiadott csomagokból nem maradhat ki észrevétlenül
                    message(FATAL_ERROR "Videó az ablakban: az epoxy, a wayland-client, a wayland-egl vagy az xcb fejlesztői csomag hiányzik")
                endif()
                message(STATUS "Videó az ablakban: kimarad (epoxy, wayland-client, wayland-egl vagy xcb fejlesztői csomag hiányzik)")
            endif()
            message(STATUS "Saját ablakos felület (WebKitGTK) építése engedélyezve")
        else()
            if(AQULIFY_REQUIRE_VIDEO)
                message(FATAL_ERROR "Videó az ablakban: a GTK 3 vagy a WebKitGTK fejlesztői csomagja hiányzik, saját ablak nem épülne")
            endif()
            message(STATUS "WebKitGTK nem található: a felület böngészőben nyílik (aqulify-gui.sh)")
        endif()
    endif()
endif()

# ------------------------------------------------------------------ Linux rendszerszintű telepítés (RPM / cmake --install)
if(BUILD_PIPEWIRE_PLUGIN AND NOT WIN32 AND NOT APPLE)
    include(GNUInstallDirs)
    string(TIMESTAMP AQ_RELEASE_DATE "%Y-%m-%d" UTC)
    set(BINDIR "${CMAKE_INSTALL_FULL_BINDIR}")
    set(RESET_HELPER "${CMAKE_INSTALL_FULL_LIBDIR}/aqulify/aqulify-reset-check")
    configure_file(linux/aqulify.service.in ${CMAKE_CURRENT_BINARY_DIR}/aqulify.service @ONLY)
    configure_file(linux/aqulify-reset.service.in ${CMAKE_CURRENT_BINARY_DIR}/aqulify-reset.service @ONLY)
    set(VERSION "${PROJECT_VERSION}")
    set(DATE "${AQ_RELEASE_DATE}")
    configure_file(linux/io.github.szorgos.Aqulify.metainfo.xml ${CMAKE_CURRENT_BINARY_DIR}/io.github.szorgos.Aqulify.metainfo.xml @ONLY)

    install(TARGETS aqulify-engine aqulify-play RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    if(TARGET aqulify-gui)
        install(TARGETS aqulify-gui RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
    endif()
    install(FILES gui_integrated_system.html autoeq_index.js gui_i18n.js import_parser.js windows/third_party/three/three.min.js
            DESTINATION ${CMAKE_INSTALL_DATADIR}/aqulify/gui)
    install(FILES gui5/dist/index.html gui5/dist/app.js gui5/dist/app.css
            DESTINATION ${CMAKE_INSTALL_DATADIR}/aqulify/gui/gui5)
    install(FILES windows/third_party/three/LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/aqulify/gui RENAME three.js-LICENSE.txt)
    install(FILES third_party/soxr/LICENCE DESTINATION ${CMAKE_INSTALL_DATADIR}/aqulify/gui RENAME libsoxr-LICENSE.txt)
install(FILES third_party/faad2/COPYING DESTINATION ${CMAKE_INSTALL_DATADIR}/aqulify/gui RENAME faad2-COPYING.txt)
    install(FILES third_party/fonts/Inter-OFL.txt DESTINATION ${CMAKE_INSTALL_DATADIR}/aqulify/gui RENAME Inter-OFL.txt)
    install(FILES third_party/THIRD-PARTY-LICENSES.txt DESTINATION ${CMAKE_INSTALL_DATADIR}/aqulify/gui)
    install(FILES linux/io.github.szorgos.Aqulify.desktop linux/zz-aqulify-open.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/io.github.szorgos.Aqulify.metainfo.xml DESTINATION ${CMAKE_INSTALL_DATADIR}/metainfo)
    install(FILES linux/aqulify.png DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/256x256/apps)
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/aqulify.service DESTINATION ${CMAKE_INSTALL_PREFIX}/lib/systemd/user)
    install(FILES linux/80-aqulify.preset DESTINATION ${CMAKE_INSTALL_PREFIX}/lib/systemd/user-preset)
    # Tűzfal (firewalld): a hálózati távvezérlés portjai „aqulify” szolgáltatásként; csak leírás, nem engedélyezi magát
    install(FILES linux/aqulify-firewalld.xml DESTINATION ${CMAKE_INSTALL_PREFIX}/lib/firewalld/services RENAME aqulify.xml)
    install(PROGRAMS linux/aqulify-reset-check.sh DESTINATION ${CMAKE_INSTALL_LIBDIR}/aqulify RENAME aqulify-reset-check)
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/aqulify-reset.service DESTINATION ${CMAKE_INSTALL_PREFIX}/lib/systemd/system)
    install(DIRECTORY data/claim_audio DESTINATION ${CMAKE_INSTALL_DATADIR}/aqulify)
endif()

message(STATUS "Aqulify C++ DSP Engine sikeresen konfigurálva.")

# ------------------------------------------------------------------
# Windows-only: ASIO-kimenet motor tesztje (Steinberg ASIO SDK 2.3.4, GPLv3)
# ------------------------------------------------------------------
if(WIN32)
    add_executable(test_asio src/test_asio.cpp)
    target_include_directories(test_asio PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${CMAKE_CURRENT_SOURCE_DIR}/windows/engine
        ${CMAKE_CURRENT_SOURCE_DIR}/third_party/asiosdk/common
    )
    target_link_libraries(test_asio PRIVATE aq_player ee_dsp_core ole32 uuid advapi32 avrt)
    # A motor Windowsos kimenet-váltója (WASAPI / ASIO): hamis WASAPI-kimenettel és saját hamis ASIO-meghajtóval
    # A telepítő műveletei: mappatörlés hivatkozások mellett, az Equalizer APO felderítése (windows/installer/install_ops.hpp)
    add_executable(test_install_ops src/test_install_ops.cpp)
    target_include_directories(test_install_ops PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
    target_link_libraries(test_install_ops PRIVATE ole32 oleaut32 shell32 shlwapi winhttp advapi32 user32 uuid wintrust crypt32 bcrypt)
    add_executable(test_winout src/test_winout.cpp)
    target_include_directories(test_winout PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${CMAKE_CURRENT_SOURCE_DIR}/windows/engine
        ${CMAKE_CURRENT_SOURCE_DIR}/third_party/asiosdk/common
    )
    target_link_libraries(test_winout PRIVATE aq_player ee_dsp_core ole32 oleaut32 uuid advapi32 avrt)
    # A telepítő védett letöltő–ellenőrző része: rögzített SHA-256, aláírás, indítás zárolt fájlból, védett munkamappa
    add_executable(test_verified_fetch src/test_verified_fetch.cpp)
    target_include_directories(test_verified_fetch PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
    target_link_libraries(test_verified_fetch PRIVATE winhttp wintrust crypt32 bcrypt advapi32 shell32 ole32)
    # A VB-CABLE felajánlott telepítése: parancssor, felismerés, kicsomagolás, rögzített lista, a telepítő ellenőrzése
    # A videócsomag beszerzése a telepítőben: helyi próbakiszolgálóval, ideiglenes mappákban
    add_executable(test_video_setup src/test_video_setup.cpp)
    target_include_directories(test_video_setup PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
    target_link_libraries(test_video_setup PRIVATE ws2_32 winhttp wintrust crypt32 bcrypt advapi32 shell32 shlwapi ole32 oleaut32 user32 gdi32 uuid)
    add_executable(test_cable_setup src/test_cable_setup.cpp)
    target_include_directories(test_cable_setup PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
    target_link_libraries(test_cable_setup PRIVATE winhttp wintrust crypt32 bcrypt advapi32 shell32 ole32)
endif()
