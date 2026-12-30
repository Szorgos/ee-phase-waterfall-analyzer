# libxaac 0.1.14 (Apache-2.0), csak a dekóder, assembly nélkül. A lista a miénk, nem a csomagé (részletek: ../README.md).
# A programba a src/xaac_frames.cpp burkán át kerül; a fejlécei más célpontnak nem látszanak.
add_library(aq_xaac STATIC
    common/ixheaac_esbr_fft.c
    common/ixheaac_esbr_rom.c
    common/ixheaac_fft_ifft_32x32_rom.c
    decoder/ixheaacd_aacdecoder.c
    decoder/ixheaacd_aacpluscheck.c
    decoder/ixheaacd_aac_ec.c
    decoder/ixheaacd_aac_imdct.c
    decoder/ixheaacd_aac_rom.c
    decoder/ixheaacd_aac_tns.c
    decoder/ixheaacd_acelp_bitparse.c
    decoder/ixheaacd_acelp_decode.c
    decoder/ixheaacd_acelp_mdct.c
    decoder/ixheaacd_acelp_tools.c
    decoder/ixheaacd_adts_crc_check.c
    decoder/ixheaacd_api.c
    decoder/ixheaacd_arith_dec.c
    decoder/ixheaacd_avq_dec.c
    decoder/ixheaacd_avq_rom.c
    decoder/ixheaacd_basic_funcs.c
    decoder/ixheaacd_basic_ops.c
    decoder/ixheaacd_bitbuffer.c
    decoder/ixheaacd_block.c
    decoder/ixheaacd_channel.c
    decoder/ixheaacd_common_initfuncs.c
    decoder/ixheaacd_common_lpfuncs.c
    decoder/ixheaacd_common_rom.c
    decoder/ixheaacd_create.c
    decoder/ixheaacd_decode_main.c
    decoder/ixheaacd_drc_freq_dec.c
    decoder/ixheaacd_dsp_fft32x32s.c
    decoder/ixheaacd_ec_rom.c
    decoder/ixheaacd_env_calc.c
    decoder/ixheaacd_env_dec.c
    decoder/ixheaacd_env_extr.c
    decoder/ixheaacd_esbr_envcal.c
    decoder/ixheaacd_esbr_polyphase.c
    decoder/ixheaacd_ext_ch_ele.c
    decoder/ixheaacd_fft.c
    decoder/ixheaacd_fft_ifft_32x32.c
    decoder/ixheaacd_freq_sca.c
    decoder/ixheaacd_function_selector_x86_64.c
    decoder/ixheaacd_fwd_alias_cnx.c
    decoder/ixheaacd_hbe_dft_trans.c
    decoder/ixheaacd_hbe_trans.c
    decoder/ixheaacd_headerdecode.c
    decoder/ixheaacd_hufftables.c
    decoder/ixheaacd_huff_code_reorder.c
    decoder/ixheaacd_huff_tools.c
    decoder/ixheaacd_hybrid.c
    decoder/ixheaacd_imdct.c
    decoder/ixheaacd_initfuncs.c
    decoder/ixheaacd_init_config.c
    decoder/ixheaacd_latmdemux.c
    decoder/ixheaacd_ld_mps_config.c
    decoder/ixheaacd_ld_mps_dec.c
    decoder/ixheaacd_longblock.c
    decoder/ixheaacd_lpc.c
    decoder/ixheaacd_lpc_dec.c
    decoder/ixheaacd_lpfuncs.c
    decoder/ixheaacd_lpp_tran.c
    decoder/ixheaacd_lt_predict.c
    decoder/ixheaacd_mps_apply_common.c
    decoder/ixheaacd_mps_apply_m1.c
    decoder/ixheaacd_mps_apply_m2.c
    decoder/ixheaacd_mps_bitdec.c
    decoder/ixheaacd_mps_blind.c
    decoder/ixheaacd_mps_calc_m1m2_common.c
    decoder/ixheaacd_mps_calc_m1m2_emm.c
    decoder/ixheaacd_mps_calc_m1m2_tree_515x.c
    decoder/ixheaacd_mps_calc_m1m2_tree_51sx.c
    decoder/ixheaacd_mps_calc_m1m2_tree_52xx.c
    decoder/ixheaacd_mps_calc_m1m2_tree_727x.c
    decoder/ixheaacd_mps_calc_m1m2_tree_757x.c
    decoder/ixheaacd_mps_dec.c
    decoder/ixheaacd_mps_decorr.c
    decoder/ixheaacd_mps_get_index.c
    decoder/ixheaacd_mps_hybrid_filt.c
    decoder/ixheaacd_mps_initfuncs.c
    decoder/ixheaacd_mps_m1m2_common.c
    decoder/ixheaacd_mps_mdct_2_qmf.c
    decoder/ixheaacd_mps_parse.c
    decoder/ixheaacd_mps_polyphase.c
    decoder/ixheaacd_mps_poly_filt.c
    decoder/ixheaacd_mps_pre_mix.c
    decoder/ixheaacd_mps_process.c
    decoder/ixheaacd_mps_reshape_bb_env.c
    decoder/ixheaacd_mps_res_block.c
    decoder/ixheaacd_mps_res_channel.c
    decoder/ixheaacd_mps_res_channel_info.c
    decoder/ixheaacd_mps_res_longblock.c
    decoder/ixheaacd_mps_res_pns_js_thumb.c
    decoder/ixheaacd_mps_res_pulsedata.c
    decoder/ixheaacd_mps_res_tns.c
    decoder/ixheaacd_mps_rom.c
    decoder/ixheaacd_mps_smoothing.c
    decoder/ixheaacd_mps_temp_process.c
    decoder/ixheaacd_mps_temp_reshape.c
    decoder/ixheaacd_mps_tonality.c
    decoder/ixheaacd_multichannel.c
    decoder/ixheaacd_peak_limiter.c
    decoder/ixheaacd_pns_js_thumb.c
    decoder/ixheaacd_pred_vec_block.c
    decoder/ixheaacd_process.c
    decoder/ixheaacd_ps_bitdec.c
    decoder/ixheaacd_ps_dec.c
    decoder/ixheaacd_ps_dec_flt.c
    decoder/ixheaacd_pvc_rom.c
    decoder/ixheaacd_qmf_dec.c
    decoder/ixheaacd_qmf_dec_generic.c
    decoder/ixheaacd_rev_vlc.c
    decoder/ixheaacd_rom.c
    decoder/ixheaacd_sbrdecoder.c
    decoder/ixheaacd_sbrdec_initfuncs.c
    decoder/ixheaacd_sbrdec_lpfuncs.c
    decoder/ixheaacd_sbr_crc.c
    decoder/ixheaacd_sbr_dec.c
    decoder/ixheaacd_sbr_rom.c
    decoder/ixheaacd_spectrum_dec.c
    decoder/ixheaacd_stereo.c
    decoder/ixheaacd_tcx_fwd_alcnx.c
    decoder/ixheaacd_tcx_fwd_mdct.c
    decoder/ixheaacd_thumb_ps_dec.c
    decoder/ixheaacd_tns.c
    decoder/ixheaacd_usac_ec.c
    decoder/ixheaacd_Windowing.c
)
target_include_directories(aq_xaac SYSTEM PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/decoder ${CMAKE_CURRENT_SOURCE_DIR}/common)
set_target_properties(aq_xaac PROPERTIES C_STANDARD 99 C_EXTENSIONS ON C_VISIBILITY_PRESET hidden POSITION_INDEPENDENT_CODE ON)

if(CMAKE_C_COMPILER_ID MATCHES "Clang|GNU")
    # -fwrapv: a fixpontos számítás sérült adatnál körbefordul; ez így meghatározott viselkedés.
    # -fno-strict-aliasing: a könyvtár ugyanazt a munkaterületet 16 és 32 bites számként is használja.
    # -O2: az -O3-mal ugyanolyan gyors és bitre ugyanaz, de fél MB-tal nagyobb volna
    target_compile_options(aq_xaac PRIVATE -w -fno-strict-aliasing $<$<NOT:$<BOOL:${MSVC}>>:-fwrapv>
        $<$<AND:$<NOT:$<CONFIG:Debug>>,$<NOT:$<BOOL:${MSVC}>>>:-O2>)
elseif(MSVC)
    target_compile_options(aq_xaac PRIVATE /w)
endif()
if(NOT WIN32)
    target_link_libraries(aq_xaac PUBLIC m)
endif()
