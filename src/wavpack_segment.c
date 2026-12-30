/* WavPack blokkonkénti olvasása a lejátszónak (leírás: include/wavpack_segment.h). A könyvtár belső szerkezeteit csak itt használjuk,
   ugyanazokkal a fordítási kapcsolókkal, mint a könyvtár (aq_decoders). */
#include <string.h>

#include "wavpack/src/wavpack_local.h"
#include "../include/wavpack_segment.h"

/* A 4.0 előtti (régi) formátumnál nincs blokklista */
static int hasBlocks(const WavpackContext* wpc) {
    return wpc && !wpc->stream3 && wpc->streams && wpc->num_streams > 0 && wpc->streams[0];
}

int aqWavpackIsDsd(const WavpackContext* wpc) {
    return hasBlocks(wpc) && (wpc->streams[0]->wphdr.flags & DSD_FLAG) != 0;
}

/* A DSD-blokk bájtokat ad, a PCM-blokk mintákat: ha a fájl közben váltana, az a másik értelmezésben zaj volna */
static int wrongKind(const WavpackContext* wpc) {
    const uint32_t want = (wpc->open_flags & OPEN_DSD_NATIVE) ? DSD_FLAG : 0;
    for (int i = 0; i < wpc->num_streams; ++i)
        if (wpc->streams[i] && (wpc->streams[i]->wphdr.flags & DSD_FLAG) != want) return 1;
    return 0;
}

/* A blokksor csatornái nem adják ki a fájl csatornaszámát: a könyvtár a hiányzót nullával hagyja (DSD-nél az teljes egyenszint) */
static int wrongChannels(const WavpackContext* wpc) {
    int channels = 0;
    for (int i = 0; i < wpc->num_streams; ++i)
        if (wpc->streams[i]) channels += (wpc->streams[i]->wphdr.flags & MONO_FLAG) ? 1 : 2;
    return !wpc->reduced_channels && channels != wpc->config.num_channels;
}

uint32_t aqWavpackKeepDamagedStart(WavpackContext* wpc) {
    /* crc_errors: megnyitáskor volt eldobott blokk. Enélkül a nem nullával kezdődő sorszám egy szándékosan elvágott fájl. */
    if (!hasBlocks(wpc) || !wpc->crc_errors || wpc->initial_index <= 0 || wpc->initial_index > AQ_WAVPACK_MAX_GAP) return 0;
    WavpackStream* wps = wpc->streams[0];
    const int64_t missing = wpc->initial_index;
    if (!wps->wphdr.block_samples || GET_BLOCK_INDEX(wps->wphdr) != 0) return 0;
    wpc->initial_index = 0;
    SET_BLOCK_INDEX(wps->wphdr, missing);
    wps->sample_index = 0;   /* a blokk eleje előtt állunk: a könyvtár a hiányt csenddel tölti ki */
    if (wpc->total_samples != -1) wpc->total_samples += missing;
    return (uint32_t)missing;
}

/* Nem adható-e ki a mostani blokk: más fajta, hiányos a csatornaszáma, vagy valamelyik csatornája hibás */
static int damaged(const WavpackContext* wpc) {
    if (wrongKind(wpc) || wrongChannels(wpc)) return 1;
    for (int i = 0; i < wpc->num_streams; ++i)
        if (wpc->streams[i] && wpc->streams[i]->mute_error) return 1;
    return 0;
}

/* A könyvtár felejtse el a betöltött blokkot: a következő keresés elölről induljon */
static void forgetBlock(WavpackContext* wpc) {
    wpc->streams[0]->wphdr.block_samples = 0;
    wpc->filepos = 0;
}

static int seekClean(WavpackContext* wpc, int64_t frame) {
    /* Hiányban állva a következő blokk már be van töltve, de nincs előkészítve. A könyvtár tekeréskor ezt nem nézi, és a blokkba
       ugorva az előző, már felszabadított blokk adatából olvasna, vagy némán hagyná az egész blokkot */
    if (hasBlocks(wpc)) {
        const WavpackStream* wps = wpc->streams[0];
        if (!wps->init_done || wps->sample_index < GET_BLOCK_INDEX(wps->wphdr)) forgetBlock(wpc);
    }
    if (WavpackSeekSample64(wpc, frame)) return 1;
    if (hasBlocks(wpc)) forgetBlock(wpc);   /* sikertelen tekerés: a fájlhely és a fejléc félkész állapotban maradt */
    return 0;
}

/* A mostani blokk végigbontása a puffer darabjaiban. 1: ép, és a könyvtár megint a from keretnél áll; 0: hibás. */
static int blockIntact(WavpackContext* wpc, int32_t* buffer, uint32_t maxFrames, int64_t from, int64_t end) {
    while (wpc->streams[0]->sample_index < end) {
        const int64_t left = end - wpc->streams[0]->sample_index;
        if (!WavpackUnpackSamples(wpc, buffer, left > (int64_t)maxFrames ? maxFrames : (uint32_t)left)) return 0;
    }
    return !damaged(wpc) && seekClean(wpc, from);
}

uint32_t aqWavpackReadSegment(WavpackContext* wpc, int32_t* buffer, uint32_t maxFrames, int* gap, int64_t* intactEnd) {
    *gap = 0;
    if (!wpc || !buffer || !maxFrames) return 0;
    if (!hasBlocks(wpc)) return WavpackUnpackSamples(wpc, buffer, maxFrames);

    /* Egy keret után a könyvtár már a következő blokkban áll (vagy az előtte lévő hiányban): a fejléce megmondja, meddig tart */
    uint32_t n = WavpackUnpackSamples(wpc, buffer, 1);
    if (!n) return 0;
    WavpackStream* wps = wpc->streams[0];
    const size_t ch = (size_t)(wpc->reduced_channels ? wpc->reduced_channels : wpc->config.num_channels);
    const int64_t start = GET_BLOCK_INDEX(wps->wphdr), pos = wps->sample_index;
    int64_t rest;
    if (pos <= start && wps->wphdr.block_samples) {
        *gap = 1;
        rest = start - pos;
    } else {
        rest = start + wps->wphdr.block_samples - pos;
    }
    if (rest > (int64_t)maxFrames - 1) {
        const int64_t end = pos + rest;
        /* A könyvtár csak ismert hosszú fájlban tud visszaállni a blokk elejére */
        if (!*gap && intactEnd && end != *intactEnd && pos <= wpc->total_samples && !damaged(wpc)) {
            if (!blockIntact(wpc, buffer, maxFrames, pos - 1, end)) {
                /* A blokk helye megmarad: a hibajelzés a végéig él, ezért a többi adagja is csend lesz */
                for (int i = 0; i < wpc->num_streams; ++i)
                    if (wpc->streams[i]) wpc->streams[i]->sample_index = pos - 1 + maxFrames;
                memset(buffer, 0, (size_t)maxFrames * ch * sizeof(int32_t));
                *gap = 1;
                return maxFrames;
            }
            *intactEnd = end;
            n = WavpackUnpackSamples(wpc, buffer, 1);
            if (!n) return 0;
        }
        rest = (int64_t)maxFrames - 1;
    }
    if (rest > 0) n += WavpackUnpackSamples(wpc, buffer + ch, (uint32_t)rest);

    /* Az ellenőrző összeg a blokk végén derül ki: hibás blokkból semmi nem szólhat meg */
    if (!*gap) {
        *gap = damaged(wpc);
        if (*gap) memset(buffer, 0, (size_t)n * ch * sizeof(int32_t));
    }
    return n;
}

int aqWavpackSeek(WavpackContext* wpc, int64_t frame) {
    if (!wpc) return 0;
    if (seekClean(wpc, frame)) return 1;
    if (!hasBlocks(wpc) || frame < 0 || wpc->total_samples == -1 || frame >= wpc->total_samples) return 0;

    /* A kért keret sérült vagy hiányzó blokkban van: a következő ép blokk elejét keressük, és a könyvtárat a hiányba állítjuk */
    for (int64_t step = 1024; step <= AQ_WAVPACK_MAX_GAP; step *= 2) {
        int64_t at = frame + step;
        const int last = at >= wpc->total_samples - 1;
        if (last) at = wpc->total_samples - 1;
        if (seekClean(wpc, at)) {
            for (int guard = 0; guard < 4096; ++guard) {
                WavpackStream* wps = wpc->streams[0];
                const int64_t start = GET_BLOCK_INDEX(wps->wphdr);
                if (!wps->wphdr.block_samples || start <= frame) break;   /* sérült blokkra állt: az olvasás a következőnél folytatódik */
                if (start - 1 <= frame || !seekClean(wpc, start - 1)) {
                    if (!seekClean(wpc, start)) return 0;
                    break;
                }
            }
            wpc->streams[0]->sample_index = frame;
            return 1;
        }
        if (last) return 2;
    }
    return 0;
}
