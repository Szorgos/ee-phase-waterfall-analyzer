# Monkey's Audio (MACLib 13.74), csak a dekóder magja. A lista a miénk, nem az SDK-é (részletek: ../README.md).
# A programba a src/ape_frames.cpp burkán át kerül; a fejlécei más célpontnak nem látszanak.
add_library(aq_maclib STATIC
    MACLib/FloatTransform.cpp
    MACLib/Interim.cpp
    MACLib/NewPredictor.cpp
    MACLib/NNFilter.cpp
    MACLib/NNFilterAVX2.cpp
    MACLib/NNFilterGeneric.cpp
    MACLib/NNFilterNeon.cpp
    MACLib/NNFilterSSE2.cpp
    MACLib/NNFilterSSE4.1.cpp
    MACLib/Prepare.cpp
    MACLib/UnBitArray.cpp
    MACLib/UnBitArrayBase.cpp
    MACLib/Old/AntiPredictorExtraHighOld.cpp
    MACLib/Old/AntiPredictorFastOld.cpp
    MACLib/Old/AntiPredictorHighOld.cpp
    MACLib/Old/AntiPredictorNormalOld.cpp
    MACLib/Old/AntiPredictorOld.cpp
    MACLib/Old/APEDecompressCoreOld.cpp
    MACLib/Old/NewPredictorOld.cpp
    MACLib/Old/UnBitArrayOld.cpp
    MACLib/Old/UnMACOld.cpp
    Shared/CPUFeatures.cpp
    Shared/CRC.cpp
    Shared/GlobalFunctions.cpp
)
target_include_directories(aq_maclib SYSTEM PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/MACLib ${CMAKE_CURRENT_SOURCE_DIR}/Shared)
set_target_properties(aq_maclib PROPERTIES POSITION_INDEPENDENT_CODE ON)

if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    # -fwrapv: a szűrők előjeles összegei sérült adatnál körbefordulnak; ez így meghatározott viselkedés
    target_compile_options(aq_maclib PRIVATE -w $<$<NOT:$<BOOL:${MSVC}>>:-fwrapv>)
    # A gyorsított változatok fájlonkénti kapcsolóval; hogy melyik fut, azt a CPUFeatures.cpp dönti el futás közben.
    # A közös segédfüggvények mindig beépülnek (APE_INLINE), így ezekből a fájlokból nem kerülhet közös kódba AVX-utasítás.
    # A MinGW GCC kimarad az AVX2-ből (a 32 bájtos veremigazítása Windowson hibás, lásd eq_double_cascade.cpp).
    if(APPLE)
        set_source_files_properties(MACLib/NNFilterAVX2.cpp PROPERTIES COMPILE_OPTIONS "-Xarch_x86_64;-mavx2")
        set_source_files_properties(MACLib/NNFilterSSE4.1.cpp PROPERTIES COMPILE_OPTIONS "-Xarch_x86_64;-msse4.1")
    elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64|i.86|x86)$")
        if(NOT (MINGW AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU"))
            set_source_files_properties(MACLib/NNFilterAVX2.cpp PROPERTIES COMPILE_OPTIONS "-mavx2")
        endif()
        set_source_files_properties(MACLib/NNFilterSSE4.1.cpp PROPERTIES COMPILE_OPTIONS "-msse4.1")
    endif()
elseif(MSVC)
    target_compile_options(aq_maclib PRIVATE /w)
endif()
