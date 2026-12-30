#pragma once
/**
 * @file wavpack_segment.h
 * @brief WavPack blokkonkénti olvasása a lejátszónak: megmondja, melyik részt pótolta csend (sérült vagy hiányzó blokk). A könyvtár
 *        nyilvános felülete ezt nem árulja el, ezért a megvalósítás (src/wavpack_segment.c) a belső állapotát is olvassa.
 */
#include <stdint.h>
#include "wavpack.h"

#ifdef __cplusplus
extern "C" {
#endif

/** A könyvtár legfeljebb ennyi hiányzó keretet pótol csenddel; mi sem többet (44,1 kHz-en kb. 6 s). */
#define AQ_WAVPACK_MAX_GAP 262144

/**
 * Megnyitás után egyszer: ha a fájl első hangblokkja sérült, a könyvtár a következőt venné a szám elejének, és minden előbbre
 * csúszna. Ilyenkor a hiányzó kezdet hossza visszakerül (olvasáskor csend). Visszatérés: a hiányzó keretek száma, 0: nincs.
 */
uint32_t aqWavpackKeepDamagedStart(WavpackContext* wpc);

/**
 * A következő összefüggő rész (egy blokk hátraléka vagy egy hiány), legfeljebb maxFrames keret; 0: a fájl vége.
 * *gap = 1: sérült vagy hiányzó adat, a puffer végig nulla (DSD-nél a tartalma határozatlan: a csendmintát a hívó írja be).
 * A puffer maxFrames * csatornaszám elemű.
 * A maxFrames-nél hosszabb blokkot az első adag előtt végig kibontja, mert a hibája csak a végén derül ki; hogy ez blokkonként
 * egyszer történjen, az ép blokk vége az *intactEnd-be kerül (kezdőértéke -1, a hívó őrzi). nullptr: nincs előzetes vizsgálat.
 */
uint32_t aqWavpackReadSegment(WavpackContext* wpc, int32_t* buffer, uint32_t maxFrames, int* gap, int64_t* intactEnd);

/** DSD-módú-e a most betöltött blokk (OPEN_DSD_NATIVE-val megnyitott fájlnál): ilyenkor egy „keret” csatornánként 8 DSD-bit. */
int aqWavpackIsDsd(const WavpackContext* wpc);

/** Tekerés; sérült vagy hiányzó blokkba is lehet. 0: nem sikerült, 1: kész, 2: a kért helytől a fájl végéig nincs ép blokk. */
int aqWavpackSeek(WavpackContext* wpc, int64_t frame);

#ifdef __cplusplus
}
#endif
