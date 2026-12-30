/* libFLAC 1.5.0 beállításai az Aqulify-hoz. A fájl a miénk, nem a csomagé: a csomag configure / CMake lépése helyett. */
#ifndef AQ_FLAC_CONFIG_H
#define AQ_FLAC_CONFIG_H

#define PACKAGE_VERSION "1.5.0"

/* Ogg FLAC a tárolóban lévő liboggal (third_party/decoders/opus/ogg) */
#define FLAC__HAS_OGG 1

#define HAVE_STDINT_H 1
#define HAVE_INTTYPES_H 1
#define HAVE_FSEEKO 1
#define HAVE_LROUND 1

#if defined(__BYTE_ORDER__) && defined(__ORDER_BIG_ENDIAN__) && __BYTE_ORDER__ == __ORDER_BIG_ENDIAN__
#define WORDS_BIGENDIAN 1
#else
#define WORDS_BIGENDIAN 0
#endif

#if defined(__x86_64__) || defined(_M_X64) || defined(__aarch64__) || defined(_M_ARM64)
#define ENABLE_64_BIT_WORDS 1
#else
#define ENABLE_64_BIT_WORDS 0
#endif

/* x86: egy gyorsabb bitolvasó (BMI2) is belefordul; hogy fut-e, azt a cpu.c dönti el futás közben */
#if defined(__x86_64__) || defined(__i386__) || defined(_M_X64) || defined(_M_IX86)
#define FLAC__HAS_X86INTRIN 1
#if defined(__GNUC__) || defined(__clang__)
#define HAVE_CPUID_H 1
#endif
#endif

/* A könyvtár saját fájlkezelőjét nem használjuk (visszahívásokkal olvas). Windowson az UTF-8-as fájlmegnyitó a csomag egy
   másik könyvtárában van; a helyére nullát adó függvény kerül, hogy ne kelljen azt is átvenni. */
#ifdef _WIN32
#define fopen_utf8 aq_flac_no_fopen
#endif

#endif
