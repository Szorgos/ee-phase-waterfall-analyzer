/*
** Aqulify – kiegészítés a FAAD2-höz (GPL-2.0-or-later, mint a könyvtár): csatolócsatorna (CCE, ISO/IEC 14496-3, 4.6.8.3).
**
** A csatolócsatorna közös jel, amelyet a folyam a megadott csatornákhoz ad, saját erősítéssel. A céljánál később is állhat a
** csomagban, ezért a csomagot előbb végigolvassuk (syntax.c, scan_coupling_elements), és a célok már a kész jelet kapják.
**/

#ifndef __CCE_H__
#define __CCE_H__

#ifdef __cplusplus
extern "C" {
#endif

#ifdef COUPLING_DEC

#include "structs.h"

/* egy csatolócsatorna állapota és a mostani csomagban olvasott adatai */
struct cce_info
{
    uint8_t read;                       /* a mostani csomagban már szerepelt */
    uint8_t usable;                     /* a jele hozzáadható a célokhoz */
    uint8_t ind_sw;                     /* 1: az IMDCT után adódik hozzá, 0: a spektrumhoz */
    uint8_t after_tns;                  /* a spektrumhoz a TNS után (1) vagy előtt (0) */
    uint8_t num_targets;
    uint8_t target_is_cpe[8];
    uint8_t target_tag[8];
    uint8_t target_ch[8];               /* 0: mindkét csatorna közös erősítéssel, 1: jobb, 2: bal, 3: mindkettő, külön */
    uint32_t end_bits;                  /* a csomagban eddig a bitig tart az elem */
    uint16_t time_len;                  /* a time_out érvényes hossza */
    real_t gain[16][MAX_WINDOW_GROUPS][MAX_SFB];

    ic_stream ics;
    real_t spec[1024];

    /* csomagok között megmaradó állapot */
    uint8_t window_shape_prev;
    real_t *time_out;                   /* 2 * frameLength */
    real_t *fb_intermed;                /* frameLength */
#ifdef MAIN_DEC
    pred_state *pred_stat;
#endif
#ifdef SBR_DEC
    sbr_info *sbr;
#endif
};

/* a megadott sorszámú csatolócsatorna állapota; NULL: elfogyott a memória */
cce_info *cce_get(NeAACDecStruct *hDecoder, uint8_t tag);
void cce_free(NeAACDecStruct *hDecoder);

/* a beolvasott jel visszaállítása (független kapcsolásnál az időbeli jel is); 0: rendben, különben hibakód */
uint8_t cce_reconstruct(NeAACDecStruct *hDecoder, cce_info *cce, int16_t *spec_data);

/* a spektrumhoz csatolt jelek hozzáadása egy cél egyik csatornájához (right: a pár jobb csatornája) */
uint8_t cce_add_spectrum(NeAACDecStruct *hDecoder, uint8_t is_cpe, uint8_t tag, uint8_t right,
                         uint8_t after_tns, const ic_stream *ics, real_t *spec);

/* a független kapcsolású jelek hozzáadása a kész időbeli jelhez */
void cce_add_time(NeAACDecStruct *hDecoder, uint8_t is_cpe, uint8_t tag, uint8_t right, real_t *time_out);

#endif

#ifdef __cplusplus
}
#endif
#endif
