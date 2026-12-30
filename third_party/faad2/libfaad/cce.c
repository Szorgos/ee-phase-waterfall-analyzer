/*
** Aqulify – kiegészítés a FAAD2-höz (GPL-2.0-or-later, mint a könyvtár): csatolócsatorna (CCE, ISO/IEC 14496-3, 4.6.8.3).
**/

#include "common.h"
#include "structs.h"

#include <stdlib.h>
#include <string.h>

#include "cce.h"

#ifdef COUPLING_DEC

#include "syntax.h"
#include "specrec.h"
#include "filtbank.h"
#include "pns.h"
#include "tns.h"
#include "drc.h"
#include "ic_predict.h"
#ifdef SBR_DEC
#include "sbr_dec.h"
#endif

/* Az SBR (vagy a kényszerített kétszerezés) fut-e, tehát a célok időbeli jele az SBR kimenete-e */
static uint8_t sbr_running(const NeAACDecStruct *hDecoder)
{
#ifdef SBR_DEC
    return (hDecoder->sbr_present_flag == 1) || (hDecoder->forceUpSampling == 1);
#else
    (void)hDecoder;
    return 0;
#endif
}

static uint16_t output_len(const NeAACDecStruct *hDecoder)
{
#ifdef SBR_DEC
    if (sbr_running(hDecoder) && !hDecoder->downSampledSBR)
        return (uint16_t)(2 * hDecoder->frameLength);
#endif
    return hDecoder->frameLength;
}

cce_info *cce_get(NeAACDecStruct *hDecoder, uint8_t tag)
{
    cce_info *cce = hDecoder->cce[tag & 15];

    if (cce == NULL)
    {
        cce = (cce_info*)faad_malloc(sizeof(cce_info));
        if (cce == NULL)
            return NULL;
        memset(cce, 0, sizeof(cce_info));
        hDecoder->cce[tag & 15] = cce;
    }
    return cce;
}

void cce_free(NeAACDecStruct *hDecoder)
{
    uint8_t i;

    for (i = 0; i < MAX_CCE; i++)
    {
        cce_info *cce = hDecoder->cce[i];
        if (cce == NULL)
            continue;
        if (cce->time_out) faad_free(cce->time_out);
        if (cce->fb_intermed) faad_free(cce->fb_intermed);
#ifdef MAIN_DEC
        if (cce->pred_stat) faad_free(cce->pred_stat);
#endif
#ifdef SBR_DEC
        if (cce->sbr) sbrDecodeEnd(cce->sbr);
#endif
        faad_free(cce);
        hDecoder->cce[i] = NULL;
    }
}

uint8_t cce_reconstruct(NeAACDecStruct *hDecoder, cce_info *cce, int16_t *spec_data)
{
    ic_stream *ics = &cce->ics;
    const uint16_t frame_len = hDecoder->frameLength;
    uint8_t retval;

    retval = quant_to_spec(hDecoder, ics, spec_data, cce->spec, frame_len);
    if (retval > 0)
        return retval;

    pns_decode(ics, NULL, cce->spec, NULL, frame_len, 0, hDecoder->object_type,
        &(hDecoder->__r1), &(hDecoder->__r2));

#ifdef MAIN_DEC
    if (hDecoder->object_type == MAIN)
    {
        if (cce->pred_stat == NULL)
        {
            cce->pred_stat = (pred_state*)faad_malloc(frame_len * sizeof(pred_state));
            if (cce->pred_stat == NULL)
                return 33;
            reset_all_predictors(cce->pred_stat, frame_len);
        }
        ic_prediction(ics, cce->spec, cce->pred_stat, frame_len, hDecoder->sf_index);
        pns_reset_pred_state(ics, cce->pred_stat);
    }
#endif

    tns_decode_frame(ics, &(ics->tns), hDecoder->sf_index, hDecoder->object_type, cce->spec, frame_len);

    if (!cce->ind_sw)
        return 0;

    /* független kapcsolás: saját szűrőbank, és ha van, saját SBR; a célok a kész jelet kapják */
    if (cce->time_out == NULL)
    {
        cce->time_out = (real_t*)faad_malloc(2 * frame_len * sizeof(real_t));
        if (cce->time_out == NULL)
            return 15;
        memset(cce->time_out, 0, 2 * frame_len * sizeof(real_t));
    }
    if (cce->fb_intermed == NULL)
    {
        cce->fb_intermed = (real_t*)faad_malloc(frame_len * sizeof(real_t));
        if (cce->fb_intermed == NULL)
            return 15;
        memset(cce->fb_intermed, 0, frame_len * sizeof(real_t));
    }

#ifdef APPLY_DRC
    /* ugyanaz a hangerő-szabályozás, mint a célokon: a csatolt jel aránya nem változhat */
    if (hDecoder->drc->present && !hDecoder->drc->excluded_chns_present)
        drc_decode(hDecoder->drc, cce->spec);
#endif

    ifilter_bank(hDecoder->fb, ics->window_sequence, ics->window_shape, cce->window_shape_prev,
        cce->spec, cce->time_out, cce->fb_intermed, hDecoder->object_type, frame_len);
    cce->window_shape_prev = ics->window_shape;

#ifdef SBR_DEC
    if (sbr_running(hDecoder))
    {
        uint16_t line;

        if (cce->sbr == NULL)
        {
            cce->sbr = sbrDecodeInit(frame_len, ID_SCE, 2*get_sample_rate(hDecoder->sf_index),
                hDecoder->downSampledSBR);
            if (cce->sbr == NULL)
                return 19;
        }
        line = min(ics->swb_offset[max(ics->max_sfb-1, 0)], ics->swb_offset_max);
        cce->sbr->maxAACLine = (ics->window_sequence == EIGHT_SHORT_SEQUENCE) ? 8*line : line;
        retval = sbrDecodeSingleFrame(cce->sbr, cce->time_out, hDecoder->postSeekResetFlag,
            hDecoder->downSampledSBR);
        if (retval > 0)
            return retval;
    }
#endif
    cce->time_len = output_len(hDecoder);
    return 0;
}

/* Az erősítéslista sorszáma, amely a megadott célcsatornára vonatkozik; -1: ez a célpont-bejegyzés nem erre a csatornára szól.
   next: a következő bejegyzés első listája. */
static int gain_list(const cce_info *cce, uint8_t target, uint8_t is_cpe, uint8_t tag, uint8_t right, uint8_t *next)
{
    const uint8_t first = *next;
    const uint8_t ch = cce->target_is_cpe[target] ? cce->target_ch[target] : 2;

    *next = (uint8_t)(first + (ch == 3 ? 2 : 1));
    if (cce->target_is_cpe[target] != is_cpe || cce->target_tag[target] != tag)
        return -1;
    if (!right)
        return (ch == 1) ? -1 : first;
    if (ch == 2)
        return -1;
    return (ch == 3) ? first + 1 : first;
}

uint8_t cce_add_spectrum(NeAACDecStruct *hDecoder, uint8_t is_cpe, uint8_t tag, uint8_t right,
                         uint8_t after_tns, const ic_stream *ics, real_t *spec)
{
    uint8_t c, t;
    const uint16_t nshort = hDecoder->frameLength / 8;

    if (!hDecoder->cce_in_stream)
        return 0;

    for (c = 0; c < MAX_CCE; c++)
    {
        const cce_info *cce = hDecoder->cce[c];
        uint8_t next = 0;

        if (cce == NULL || !cce->usable || cce->ind_sw || cce->after_tns != after_tns)
            continue;

        for (t = 0; t < cce->num_targets; t++)
        {
            uint8_t g, w, sfb;
            uint16_t base = 0;
            const int list = gain_list(cce, t, is_cpe, tag, right, &next);

            if (list < 0)
                continue;
            /* a spektrumok csak azonos felosztásnál adhatók össze; a szabvány is ezt írja elő, az eltérés sérült adat */
            if ((cce->ics.window_sequence == EIGHT_SHORT_SEQUENCE) != (ics->window_sequence == EIGHT_SHORT_SEQUENCE))
                return 32;

            for (g = 0; g < cce->ics.num_window_groups; g++)
            {
                for (w = 0; w < cce->ics.window_group_length[g]; w++)
                {
                    for (sfb = 0; sfb < cce->ics.max_sfb; sfb++)
                    {
                        const real_t gain = cce->gain[list][g][sfb];
                        const uint16_t to = min(cce->ics.swb_offset[sfb+1], cce->ics.swb_offset_max);
                        uint16_t k;

                        if (cce->ics.sfb_cb[g][sfb] == ZERO_HCB)
                            continue;
                        for (k = cce->ics.swb_offset[sfb]; k < to; k++)
                            spec[base + k] += MUL_R(gain, cce->spec[base + k]);
                    }
                    base += nshort;
                }
            }
        }
    }
    return 0;
}

void cce_add_time(NeAACDecStruct *hDecoder, uint8_t is_cpe, uint8_t tag, uint8_t right, real_t *time_out)
{
    uint8_t c, t;
    const uint16_t len = output_len(hDecoder);

    if (!hDecoder->cce_in_stream)
        return;

    for (c = 0; c < MAX_CCE; c++)
    {
        const cce_info *cce = hDecoder->cce[c];
        uint8_t next = 0;

        /* a hossz csak ott térhet el, ahol az SBR épp ebben a csomagban indul: ott a két jel még nem fér össze */
        if (cce == NULL || !cce->usable || !cce->ind_sw || cce->time_len != len)
            continue;

        for (t = 0; t < cce->num_targets; t++)
        {
            const int list = gain_list(cce, t, is_cpe, tag, right, &next);
            uint16_t k;
            real_t gain;

            if (list < 0)
                continue;
            gain = cce->gain[list][0][0];
            for (k = 0; k < len; k++)
                time_out[k] += MUL_R(gain, cce->time_out[k]);
        }
    }
}

#endif
