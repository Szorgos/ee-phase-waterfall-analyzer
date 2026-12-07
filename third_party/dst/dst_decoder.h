/*
 * Direct Stream Transfer (DST) decoder - standalone C interface
 * Based on FFmpeg libavcodec/dstdec.c (commit c6e28adabac09745f3406ffbf3833b8ac7f3f46a)
 * Copyright (c) 2014 Peter Ross <pross@xvid.org>
 *
 * This file is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 2.1 of the License, or (at your option) any later version.
 *
 * This file is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this file; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA
 */

#ifndef AQ_DST_DECODER_H
#define AQ_DST_DECODER_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define AQ_DST_MAX_CHANNELS 6

typedef struct AqDstDecoder AqDstDecoder;

/*
 * Önálló, fájlformátumtól független DST-dekóder létrehozása.
 * channels:        csatornaszám (1..AQ_DST_MAX_CHANNELS)
 * dsd_sample_rate: DSD bitráta Hz-ben (pl. 2822400 = DSD64, 5644800 = DSD128)
 * frame_rate:      keretráta Hz-ben (DSDIFF/SACD szabvány szerint 75)
 * Visszatérés:     dekóder példány vagy NULL érvénytelen paramétereknél.
 */
AqDstDecoder *aq_dst_decoder_create(unsigned int channels,
                                    uint32_t dsd_sample_rate,
                                    uint32_t frame_rate);

/* A dekóder példány felszabadítása (NULL biztonságosan átadható). */
void aq_dst_decoder_destroy(AqDstDecoder *dec);

/* Egy dekódolt DST-keret mérete csatornánként, bájtban (pl. DSD64 @ 75 Hz -> 4704). */
size_t aq_dst_bytes_per_channel(const AqDstDecoder *dec);

/*
 * Egyetlen DST-keret dekódolása csatornánként összefésült, MSB-first DSD bájtokká.
 * A kimenet sorrendje: [ch0_b0, ch1_b0, ..., ch0_b1, ch1_b1, ...], minden bájt MSB-first.
 * Visszatérés: 0 siker esetén, negatív hibakód hibás/csonka/nem támogatott keretnél.
 */
int aq_dst_decode_frame(AqDstDecoder *dec,
                        const uint8_t *frame_data,
                        size_t frame_size,
                        uint8_t *out_interleaved_msb,
                        size_t out_capacity);

#ifdef __cplusplus
}
#endif

#endif /* AQ_DST_DECODER_H */
