/*
 * Direct Stream Transfer (DST) decoder
 * Copyright (c) 2014 Peter Ross <pross@xvid.org>
 *
 * This file is part of FFmpeg.
 *
 * FFmpeg is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * FFmpeg is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with FFmpeg; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA
 */

/**
 * @file
 * Direct Stream Transfer (DST) decoder
 * ISO/IEC 14496-3 Part 3 Subpart 10: Technical description of lossless coding of oversampled audio
 *
 * Aqulify módosítások (forrás: FFmpeg libavcodec/dstdec.c, commit c6e28adabac09745f3406ffbf3833b8ac7f3f46a):
 *  - FFmpeg-belső fejlécek (get_bits.h, golomb.h, dsd.h, avcodec.h, libavutil) kiváltása
 *    saját, önálló bitolvasóval és segédfüggvényekkel.
 *  - A libswresample-os PCM-kimeneti ág eltávolítva; a dekóder közvetlenül csatornánként
 *    összefésült, MSB-first nyers DSD bájtokat ad vissza.
 *  - A 16 bájtos státuszregiszter little-endian AV_RL64A/AV_WL64A hozzáférése
 *    architektúra-független uint64_t párra cserélve.
 *  - Önálló, fájlformátumtól független C API (dst_decoder.h).
 */

#include "dst_decoder.h"

#include <stdlib.h>
#include <string.h>

#if defined(_MSC_VER)
#include <intrin.h>
#endif

#define DST_MAX_CHANNELS AQ_DST_MAX_CHANNELS
#define DST_MAX_ELEMENTS (2 * DST_MAX_CHANNELS)

#define DST_ERR_INVALID  (-1)
#define DST_ERR_UNSUPP   (-2)

/* Aqulify módosítás: DSD csendbájt (megegyezik az include/dsd.hpp kDsdSilenceByte értékével) */
#define AQ_DST_SILENCE_BYTE 0xAAu

/* Aqulify módosítás: saját, önálló bitolvasó az FFmpeg GetBitContext helyett */
typedef struct DstBitReader {
    const uint8_t *data;
    size_t size_bytes;
    size_t byte_pos;
    uint64_t cache;   /* balra igazított bitek (MSB a 63. biten) */
    int cache_bits;   /* érvényes bitek száma a cache-ben (0..64) */
    int overread;     /* 1, ha a puffer végén túl olvasott */
} DstBitReader;

static inline void dst_br_init(DstBitReader *gb, const uint8_t *data, size_t size_bytes)
{
    gb->data = data;
    gb->size_bytes = size_bytes;
    gb->byte_pos = 0;
    gb->cache = 0;
    gb->cache_bits = 0;
    gb->overread = 0;
}

static inline void dst_br_refill(DstBitReader *gb)
{
    while (gb->cache_bits <= 56 && gb->byte_pos < gb->size_bytes) {
        gb->cache |= (uint64_t)gb->data[gb->byte_pos++] << (56 - gb->cache_bits);
        gb->cache_bits += 8;
    }
}

static inline unsigned int dst_get_bits(DstBitReader *gb, int n)
{
    if (n <= 0)
        return 0;
    if (gb->cache_bits < n)
        dst_br_refill(gb);
    unsigned int v = (unsigned int)(gb->cache >> (64 - n));
    gb->cache <<= n;
    if (gb->cache_bits >= n) {
        gb->cache_bits -= n;
    } else {
        gb->cache_bits = 0;
        gb->overread = 1;
    }
    return v;
}

static inline unsigned int dst_get_bits1(DstBitReader *gb)
{
    if (gb->cache_bits < 1)
        dst_br_refill(gb);
    unsigned int v = (unsigned int)(gb->cache >> 63);
    gb->cache <<= 1;
    if (gb->cache_bits >= 1) {
        gb->cache_bits -= 1;
    } else {
        gb->cache_bits = 0;
        gb->overread = 1;
    }
    return v;
}

static inline void dst_skip_bits1(DstBitReader *gb)
{
    (void)dst_get_bits1(gb);
}

static inline int dst_get_sbits(DstBitReader *gb, int n)
{
    unsigned int u = dst_get_bits(gb, n);
    unsigned int sign = 1u << (n - 1);
    return (int)((u ^ sign) - sign);
}

static inline int dst_log2(unsigned int v)
{
    if (v == 0)
        return 0;
#if defined(__GNUC__) || defined(__clang__)
    return 31 - __builtin_clz(v);
#elif defined(_MSC_VER)
    unsigned long idx = 0;
    _BitScanReverse(&idx, v);
    return (int)idx;
#else
    int r = 0;
    while (v >>= 1)
        r++;
    return r;
#endif
}

static inline uint8_t dst_reverse8(uint8_t b)
{
    b = (uint8_t)(((b & 0xF0u) >> 4) | ((b & 0x0Fu) << 4));
    b = (uint8_t)(((b & 0xCCu) >> 2) | ((b & 0x33u) << 2));
    b = (uint8_t)(((b & 0xAAu) >> 1) | ((b & 0x55u) << 1));
    return b;
}

static inline int dst_clip(int v, int lo, int hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

/* Eredeti FFmpeg táblák (ISO/IEC 14496-3 Subpart 10) */
static const int8_t fsets_code_pred_coeff[3][3] = {
    {  -8,   0,  0 },
    { -16,   8,  0 },
    {  -9,  -5,  6 },
};

static const int8_t probs_code_pred_coeff[3][3] = {
    {  -8,   0,  0 },
    { -16,   8,  0 },
    { -24,  24, -8 },
};

typedef struct ArithCoder {
    unsigned int a;
    unsigned int c;
} ArithCoder;

typedef struct Table {
    unsigned int elements;
    unsigned int length[DST_MAX_ELEMENTS];
    int coeff[DST_MAX_ELEMENTS][128];
} Table;

struct AqDstDecoder {
    unsigned int channels;
    uint32_t dsd_sample_rate;
    uint32_t frame_rate;
    unsigned int samples_per_frame;
    size_t bytes_per_channel;

    ArithCoder ac;
    Table fsets;
    Table probs;
    int16_t filter[DST_MAX_ELEMENTS][16][256];
};

static int read_map(DstBitReader *gb, Table *t, unsigned int map[DST_MAX_CHANNELS], unsigned int channels)
{
    unsigned int ch;
    t->elements = 1;
    map[0] = 0;
    if (!dst_get_bits1(gb)) {
        for (ch = 1; ch < channels; ch++) {
            int bits = dst_log2(t->elements) + 1;
            map[ch] = dst_get_bits(gb, bits);
            if (gb->overread)
                return DST_ERR_INVALID;
            if (map[ch] == t->elements) {
                t->elements++;
                if (t->elements >= DST_MAX_ELEMENTS)
                    return DST_ERR_INVALID;
            } else if (map[ch] > t->elements) {
                return DST_ERR_INVALID;
            }
        }
    } else {
        memset(map, 0, sizeof(*map) * DST_MAX_CHANNELS);
    }
    return gb->overread ? DST_ERR_INVALID : 0;
}

/* Aqulify módosítás: get_ur_golomb_jpegls kiváltása közvetlen DST Rice/Golomb olvasóval */
static inline int get_sr_golomb_dst(DstBitReader *gb, unsigned int k)
{
    unsigned int q = 0;
    while (!dst_get_bits1(gb)) {
        if (gb->overread)
            return 0;
        q++;
        if (q > 65536u) {
            gb->overread = 1;
            return 0;
        }
    }
    int v = (k == 0) ? (int)q : (int)((q << k) | dst_get_bits(gb, (int)k));
    if (v && dst_get_bits1(gb))
        v = -v;
    return v;
}

static void read_uncoded_coeff(DstBitReader *gb, int *dst, unsigned int elements,
                               int coeff_bits, int is_signed, int offset)
{
    unsigned int i;
    for (i = 0; i < elements; i++) {
        dst[i] = (is_signed ? dst_get_sbits(gb, coeff_bits) : (int)dst_get_bits(gb, coeff_bits)) + offset;
    }
}

static int read_table(DstBitReader *gb, Table *t, const int8_t code_pred_coeff[3][3],
                      int length_bits, int coeff_bits, int is_signed, int offset)
{
    unsigned int i, j, k;
    for (i = 0; i < t->elements; i++) {
        t->length[i] = dst_get_bits(gb, length_bits) + 1;
        if (gb->overread)
            return DST_ERR_INVALID;
        if (!dst_get_bits1(gb)) {
            read_uncoded_coeff(gb, t->coeff[i], t->length[i], coeff_bits, is_signed, offset);
        } else {
            int method = (int)dst_get_bits(gb, 2);
            unsigned int lsb_size;
            if (method == 3 || (unsigned int)(method + 1) > t->length[i])
                return DST_ERR_INVALID;

            read_uncoded_coeff(gb, t->coeff[i], (unsigned int)(method + 1), coeff_bits, is_signed, offset);

            lsb_size = dst_get_bits(gb, 3);
            for (j = (unsigned int)(method + 1); j < t->length[i]; j++) {
                int c;
                unsigned int ux = 0;
                for (k = 0; k < (unsigned int)(method + 1); k++)
                    ux += (unsigned int)code_pred_coeff[method][k] * (unsigned int)t->coeff[i][j - k - 1];
                int x = (int)ux;
                c = get_sr_golomb_dst(gb, lsb_size);
                if (gb->overread)
                    return DST_ERR_INVALID;
                if (x >= 0)
                    c -= (x + 4) / 8;
                else
                    c += (-x + 3) / 8;
                if (!is_signed) {
                    if (c < offset || c >= offset + (1 << coeff_bits))
                        return DST_ERR_INVALID;
                }
                t->coeff[i][j] = c;
            }
        }
        if (gb->overread)
            return DST_ERR_INVALID;
    }
    return 0;
}

static void ac_init(ArithCoder *ac, DstBitReader *gb)
{
    ac->a = 4095u;
    ac->c = dst_get_bits(gb, 12);
}

static inline void ac_get(ArithCoder *ac, DstBitReader *gb, int p, int *e)
{
    unsigned int k = (ac->a >> 8) | ((ac->a >> 7) & 1u);
    unsigned int q = k * (unsigned int)p;
    unsigned int a_q = ac->a - q;

    *e = (ac->c < a_q) ? 1 : 0;
    if (*e) {
        ac->a = a_q;
    } else {
        ac->a = q;
        ac->c -= a_q;
    }

    if (ac->a < 2048u) {
        int n = 11 - dst_log2(ac->a);
        ac->a <<= n;
        ac->c = (ac->c << n) | dst_get_bits(gb, n);
    }
}

static inline uint8_t prob_dst_x_bit(int c)
{
    return (uint8_t)((dst_reverse8((uint8_t)(c & 127)) >> 1) + 1);
}

static int build_filter(int16_t table[DST_MAX_ELEMENTS][16][256], const Table *fsets)
{
    unsigned int i;
    int j, k, l;

    for (i = 0; i < fsets->elements; i++) {
        int length = (int)fsets->length[i];

        for (j = 0; j < 16; j++) {
            int total = dst_clip(length - j * 8, 0, 8);

            for (k = 0; k < 256; k++) {
                int64_t v = 0;

                for (l = 0; l < total; l++)
                    v += (((k >> l) & 1) * 2 - 1) * (int64_t)fsets->coeff[i][j * 8 + l];
                if ((int16_t)v != v)
                    return DST_ERR_INVALID;
                table[i][j][k] = (int16_t)v;
            }
        }
    }
    return 0;
}

AqDstDecoder *aq_dst_decoder_create(unsigned int channels,
                                    uint32_t dsd_sample_rate,
                                    uint32_t frame_rate)
{
    if (channels == 0 || channels > DST_MAX_CHANNELS)
        return NULL;
    if (frame_rate == 0 || dsd_sample_rate == 0)
        return NULL;
    /* Felső korlát a keretméret védelmére (DSD512 48 kHz-es családig) */
    if (dsd_sample_rate > 512u * 48000u)
        return NULL;
    if ((dsd_sample_rate % (frame_rate * 8u)) != 0)
        return NULL;

    unsigned int samples_per_frame = dsd_sample_rate / frame_rate;
    if (samples_per_frame == 0 || (samples_per_frame & 7u) != 0)
        return NULL;

    AqDstDecoder *dec = (AqDstDecoder *)calloc(1, sizeof(AqDstDecoder));
    if (!dec)
        return NULL;

    dec->channels = channels;
    dec->dsd_sample_rate = dsd_sample_rate;
    dec->frame_rate = frame_rate;
    dec->samples_per_frame = samples_per_frame;
    dec->bytes_per_channel = (size_t)(samples_per_frame / 8u);
    return dec;
}

void aq_dst_decoder_destroy(AqDstDecoder *dec)
{
    free(dec);
}

size_t aq_dst_bytes_per_channel(const AqDstDecoder *dec)
{
    return dec ? dec->bytes_per_channel : 0;
}

int aq_dst_decode_frame(AqDstDecoder *dec,
                        const uint8_t *frame_data,
                        size_t frame_size,
                        uint8_t *out_interleaved_msb,
                        size_t out_capacity)
{
    if (!dec || !frame_data || frame_size <= 1 || !out_interleaved_msb)
        return DST_ERR_INVALID;

    const unsigned int channels = dec->channels;
    const unsigned int samples_per_frame = dec->samples_per_frame;
    const size_t total_bytes = dec->bytes_per_channel * (size_t)channels;
    if (out_capacity < total_bytes)
        return DST_ERR_INVALID;

    DstBitReader gb;
    dst_br_init(&gb, frame_data, frame_size);

    /* DSTCoded == 0: tömörítetlen (nyers DSD) DST-keret */
    if (!dst_get_bits1(&gb)) {
        size_t n = (frame_size - 1 < total_bytes) ? (frame_size - 1) : total_bytes;
        dst_skip_bits1(&gb);
        if (dst_get_bits(&gb, 6))
            return DST_ERR_INVALID;
        memcpy(out_interleaved_msb, frame_data + 1, n);
        if (n < total_bytes)
            memset(out_interleaved_msb + n, AQ_DST_SILENCE_BYTE, total_bytes - n);
        return 0;
    }

    /* Segmentation (10.4, 10.5, 10.6) */
    if (!dst_get_bits1(&gb))
        return DST_ERR_UNSUPP;
    if (!dst_get_bits1(&gb))
        return DST_ERR_UNSUPP;
    if (!dst_get_bits1(&gb))
        return DST_ERR_UNSUPP;

    /* Mapping (10.7, 10.8, 10.9) */
    unsigned int map_ch_to_felem[DST_MAX_CHANNELS];
    unsigned int map_ch_to_pelem[DST_MAX_CHANNELS];
    unsigned int same_map = dst_get_bits1(&gb);
    int ret;

    if ((ret = read_map(&gb, &dec->fsets, map_ch_to_felem, channels)) < 0)
        return ret;

    if (same_map) {
        dec->probs.elements = dec->fsets.elements;
        memcpy(map_ch_to_pelem, map_ch_to_felem, sizeof(map_ch_to_felem));
    } else {
        if ((ret = read_map(&gb, &dec->probs, map_ch_to_pelem, channels)) < 0)
            return ret;
    }

    /* Half Probability (10.10) */
    unsigned int half_prob[DST_MAX_CHANNELS];
    unsigned int ch;
    for (ch = 0; ch < channels; ch++)
        half_prob[ch] = dst_get_bits1(&gb);

    /* Filter Coef Sets (10.12) */
    ret = read_table(&gb, &dec->fsets, fsets_code_pred_coeff, 7, 9, 1, 0);
    if (ret < 0)
        return ret;

    /* Probability Tables (10.13) */
    ret = read_table(&gb, &dec->probs, probs_code_pred_coeff, 6, 7, 0, 1);
    if (ret < 0)
        return ret;

    /* Arithmetic Coded Data (10.11) */
    if (gb.overread || dst_get_bits1(&gb))
        return DST_ERR_INVALID;

    ArithCoder *ac = &dec->ac;
    ac_init(ac, &gb);

    ret = build_filter(dec->filter, &dec->fsets);
    if (ret < 0)
        return ret;

    /* Aqulify módosítás: architektúra-független 128 bites státusz (0xAA feltöltéssel) */
    uint64_t status_lo[DST_MAX_CHANNELS];
    uint64_t status_hi[DST_MAX_CHANNELS];
    for (ch = 0; ch < channels; ch++) {
        status_lo[ch] = 0xAAAAAAAAAAAAAAAAULL;
        status_hi[ch] = 0xAAAAAAAAAAAAAAAAULL;
    }

    memset(out_interleaved_msb, 0, total_bytes);

    int dst_x_bit = 0;
    ac_get(ac, &gb, prob_dst_x_bit(dec->fsets.coeff[0][0]), &dst_x_bit);

    unsigned int i;
    for (i = 0; i < samples_per_frame; i++) {
        const size_t byte_base = (size_t)(i >> 3) * (size_t)channels;
        const unsigned int bit_shift = 7u - (i & 7u);
        for (ch = 0; ch < channels; ch++) {
            const unsigned int felem = map_ch_to_felem[ch];
            const int16_t (*filter)[256] = dec->filter[felem];
            const uint64_t s0 = status_lo[ch];
            const uint64_t s1 = status_hi[ch];

            const int16_t predict = (int16_t)(
                filter[ 0][(s0 >>  0) & 0xFFu] + filter[ 1][(s0 >>  8) & 0xFFu] +
                filter[ 2][(s0 >> 16) & 0xFFu] + filter[ 3][(s0 >> 24) & 0xFFu] +
                filter[ 4][(s0 >> 32) & 0xFFu] + filter[ 5][(s0 >> 40) & 0xFFu] +
                filter[ 6][(s0 >> 48) & 0xFFu] + filter[ 7][(s0 >> 56) & 0xFFu] +
                filter[ 8][(s1 >>  0) & 0xFFu] + filter[ 9][(s1 >>  8) & 0xFFu] +
                filter[10][(s1 >> 16) & 0xFFu] + filter[11][(s1 >> 24) & 0xFFu] +
                filter[12][(s1 >> 32) & 0xFFu] + filter[13][(s1 >> 40) & 0xFFu] +
                filter[14][(s1 >> 48) & 0xFFu] + filter[15][(s1 >> 56) & 0xFFu]);

            int prob;
            if (!half_prob[ch] || i >= dec->fsets.length[felem]) {
                const unsigned int pelem = map_ch_to_pelem[ch];
                const unsigned int abs_pred = (unsigned int)(predict < 0 ? -(int)predict : (int)predict);
                unsigned int index = abs_pred >> 3;
                const unsigned int max_idx = dec->probs.length[pelem] - 1u;
                if (index > max_idx)
                    index = max_idx;
                prob = dec->probs.coeff[pelem][index];
            } else {
                prob = 128;
            }

            int residual = 0;
            ac_get(ac, &gb, prob, &residual);
            const int v = (((int)predict >> 15) ^ residual) & 1;
            out_interleaved_msb[byte_base + ch] |= (uint8_t)((unsigned int)v << bit_shift);

            status_hi[ch] = (s1 << 1) | (s0 >> 63);
            status_lo[ch] = (s0 << 1) | (uint64_t)(unsigned int)v;
        }
    }

    return 0;
}
