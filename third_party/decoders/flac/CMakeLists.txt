# libFLAC 1.5.0, csak a dekóder. A lista a miénk, nem a csomagé (részletek: ../README.md).
# A programba a src/flac_stream.cpp burkán át kerül; a fejlécei más célpontnak nem látszanak.
add_library(aq_libflac STATIC
    src/libFLAC/bitmath.c
    src/libFLAC/bitreader.c
    src/libFLAC/cpu.c
    src/libFLAC/crc.c
    src/libFLAC/fixed.c
    src/libFLAC/format.c
    src/libFLAC/lpc.c
    src/libFLAC/md5.c
    src/libFLAC/memory.c
    src/libFLAC/ogg_decoder_aspect.c
    src/libFLAC/ogg_mapping.c
    src/libFLAC/stream_decoder.c
)
if(WIN32)
    target_sources(aq_libflac PRIVATE aq_no_fopen.c)
endif()
target_include_directories(aq_libflac SYSTEM PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_include_directories(aq_libflac PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/src/libFLAC/include)
# NDEBUG: a könyvtár önellenőrzése (assert) sérült fájlnál sem állíthatja le a programot
target_compile_definitions(aq_libflac PUBLIC FLAC__NO_DLL PRIVATE HAVE_CONFIG_H=1 NDEBUG)
# A nevei rejtettek, hogy ne keveredjenek a rendszer libFLAC-jával, amelyet más könyvtár (például a libsndfile) hozhat
set_target_properties(aq_libflac PROPERTIES C_STANDARD 99 C_EXTENSIONS ON POSITION_INDEPENDENT_CODE ON C_VISIBILITY_PRESET hidden)
# -fwrapv: sérült adatnál az előrejelzés összegei körbefordulnak; ez így meghatározott viselkedés, a keretet az ellenőrző összege úgyis kizárja
target_compile_options(aq_libflac PRIVATE $<IF:$<C_COMPILER_ID:MSVC>,/w,-w> $<$<NOT:$<BOOL:${MSVC}>>:-fwrapv>)
target_link_libraries(aq_libflac PRIVATE aq_decoders)   # libogg
