// SPDX-License-Identifier: GPL-2.0 OR BSD-3-Clause
// AUTO-GENERATED FILE - do not edit by hand.  Regenerate with tools that
// parse the pinned Linux snapshot and rewrite this file.
//
// Source 1: research/linux-8852a/linux/reg.h
//           torvalds/linux commit 204d9a62039b78714199e4e77b03d07618af1f3e (rtw89 AX register names)
// Source 2: research/linux-8852a/linux/rtw8852a_rfk_table.c
//           same commit; all 74 struct rtw89_rfk_tbl tables, 1232
//           struct rtw89_reg5_def entries, in upstream order.
//
// Included from rtw8852a_rfk.cpp inside namespace rtw89::ax::rfk, after the
// public Rtw8852aRfkDef / Rtw8852aRfkTable types from rtw8852a_rfk.h.

namespace reg {
inline constexpr std::uint32_t B_ADC_FIFO_RXK = 0xFFFF0000u;  // reg.h:9363
inline constexpr std::uint32_t B_ANAPAR_15 = 0xFFFF0000u;  // reg.h:8874
inline constexpr std::uint32_t B_ANAPAR_ADCCLK = 0x40000000u;  // reg.h:8876
inline constexpr std::uint32_t B_ANAPAR_CRXBB = 0x00070000u;  // reg.h:8878
inline constexpr std::uint32_t B_ANAPAR_FLTRST = 0x00400000u;  // reg.h:8877
inline constexpr std::uint32_t B_ANAPAR_PW15 = 0xFF000000u;  // reg.h:8870
inline constexpr std::uint32_t B_ANAPAR_PW15_H = 0x0F000000u;  // reg.h:8871
inline constexpr std::uint32_t B_ANAPAR_PW15_H2 = 0x0C000000u;  // reg.h:8872
inline constexpr std::uint32_t B_CFIR_LUT_G2 = 0x00000004u;  // reg.h:10292
inline constexpr std::uint32_t B_CFIR_LUT_G3 = 0x00000008u;  // reg.h:10291
inline constexpr std::uint32_t B_CFIR_LUT_GP = 0x00000003u;  // reg.h:10294
inline constexpr std::uint32_t B_CFIR_LUT_SEL = 0x00000100u;  // reg.h:10288
inline constexpr std::uint32_t B_COEF_SEL_IQC = 0x00000001u;  // reg.h:10260
inline constexpr std::uint32_t B_COEF_SEL_MDPD = 0x00000100u;  // reg.h:10262
inline constexpr std::uint32_t B_DPK_CFG2_ST = 0x00004000u;  // reg.h:10223
inline constexpr std::uint32_t B_DPK_CFG_IDX = 0x00007000u;  // reg.h:10221
inline constexpr std::uint32_t B_DPK_CTL_EN = 0x10000000u;  // reg.h:10219
inline constexpr std::uint32_t B_GAPK_ADR = 0x00000001u;  // reg.h:10236
inline constexpr std::uint32_t B_IOQ_IQK_DPK_EN = 0x00000002u;  // reg.h:9059
inline constexpr std::uint32_t B_IQKINF2_KCNT = 0x0000FF00u;  // reg.h:10368
inline constexpr std::uint32_t B_IQKINF_VER = 0xFF000000u;  // reg.h:10354
inline constexpr std::uint32_t B_IQK_CFG_SET = 0x00000030u;  // reg.h:10192
inline constexpr std::uint32_t B_IQK_DIF1_TXPI = 0x000FFFFFu;  // reg.h:10184
inline constexpr std::uint32_t B_IQK_DIF2_RXPI = 0x000FFFFFu;  // reg.h:10186
inline constexpr std::uint32_t B_IQK_DIF4_RXT = 0x0FFF0000u;  // reg.h:10188
inline constexpr std::uint32_t B_IQK_DIF4_TXT = 0x00000FFFu;  // reg.h:10189
inline constexpr std::uint32_t B_IQK_RES_RXCFIR = 0x0000000Fu;  // reg.h:10270
inline constexpr std::uint32_t B_IQK_RES_TXCFIR = 0x00000F00u;  // reg.h:10269
inline constexpr std::uint32_t B_KIP_IQP_IQSW = 0x0000003Fu;  // reg.h:10316
inline constexpr std::uint32_t B_KIP_RFGAIN = 0x00000100u;  // reg.h:10279
inline constexpr std::uint32_t B_KIP_RPT1_SEL = 0x003F0000u;  // reg.h:10228
inline constexpr std::uint32_t B_LDL_NORM_OP = 0x00000003u;  // reg.h:10217
inline constexpr std::uint32_t B_LDL_NORM_PN = 0x00001F00u;  // reg.h:10216
inline constexpr std::uint32_t B_LOAD_COEF_CFIR = 0x00000003u;  // reg.h:10322
inline constexpr std::uint32_t B_LOAD_COEF_MDPD = 0x00010000u;  // reg.h:10321
inline constexpr std::uint32_t B_MDPK_SYNC_MAN = 0xF0000000u;  // reg.h:10200
inline constexpr std::uint32_t B_MDPK_SYNC_SEL = 0x80000000u;  // reg.h:10199
inline constexpr std::uint32_t B_NCTL_CFG_SPAGE = 0x00000006u;  // reg.h:10174
inline constexpr std::uint32_t B_NCTL_N1_CIP = 0x000000FFu;  // reg.h:10178
inline constexpr std::uint32_t B_P0_NRBW_DBG = 0x40000000u;  // reg.h:9136
inline constexpr std::uint32_t B_P0_RFCTM_VAL = 0x03F00000u;  // reg.h:9945
inline constexpr std::uint32_t B_P0_RXCK_ON = 0x00080000u;  // reg.h:9124
inline constexpr std::uint32_t B_P0_RXCK_VAL = 0x00070000u;  // reg.h:9125
inline constexpr std::uint32_t B_P0_TMETER = 0x0000FC00u;  // reg.h:9924
inline constexpr std::uint32_t B_P0_TMETER_DIS = 0x00010000u;  // reg.h:9925
inline constexpr std::uint32_t B_P0_TMETER_TRK = 0x01000000u;  // reg.h:9926
inline constexpr std::uint32_t B_P0_TSSI_TRK_EN = 0x40000000u;  // reg.h:9932
inline constexpr std::uint32_t B_P1_DBGMOD_ON = 0x40000000u;  // reg.h:9484
inline constexpr std::uint32_t B_P1_RFCTM_VAL = 0x03F00000u;  // reg.h:10135
inline constexpr std::uint32_t B_P1_TMETER = 0x0000FC00u;  // reg.h:10120
inline constexpr std::uint32_t B_P1_TMETER_DIS = 0x00010000u;  // reg.h:10121
inline constexpr std::uint32_t B_P1_TMETER_TRK = 0x01000000u;  // reg.h:10122
inline constexpr std::uint32_t B_PRT_COM_CORI = 0x000000FFu;  // reg.h:10254
inline constexpr std::uint32_t B_PRT_COM_CORV = 0x0000FF00u;  // reg.h:10249
inline constexpr std::uint32_t B_PRT_COM_DCI = 0x0FFF0000u;  // reg.h:10248
inline constexpr std::uint32_t B_PRT_COM_DCQ = 0x00000FFFu;  // reg.h:10251
inline constexpr std::uint32_t B_PRT_COM_GL = 0x000000F0u;  // reg.h:10253
inline constexpr std::uint32_t B_PRT_COM_SYNERR = 0x40000000u;  // reg.h:10247
inline constexpr std::uint32_t B_RFGAIN_BND = 0x0000001Fu;  // reg.h:10284
inline constexpr std::uint32_t B_RFGAIN_PAD = 0x0000001Fu;  // reg.h:10281
inline constexpr std::uint32_t B_RFGAIN_TXBB = 0x00001F00u;  // reg.h:10282
inline constexpr std::uint32_t B_RXIQC_BYPASS = 0x00000001u;  // reg.h:10273
inline constexpr std::uint32_t B_RXIQC_BYPASS2 = 0x00000004u;  // reg.h:10274
inline constexpr std::uint32_t B_S0_ADDCK_I = 0x000003FFu;  // reg.h:9354
inline constexpr std::uint32_t B_S0_ADDCK_Q = 0x000FFC00u;  // reg.h:9355
inline constexpr std::uint32_t B_S0_DACKI2_K = 0x003FF000u;  // reg.h:9998
inline constexpr std::uint32_t B_S0_DACKI7_K = 0x0000FF00u;  // reg.h:10000
inline constexpr std::uint32_t B_S0_DACKI8_K = 0x0000FF00u;  // reg.h:10002
inline constexpr std::uint32_t B_S0_DACKI_AR = 0xF0000000u;  // reg.h:9995
inline constexpr std::uint32_t B_S0_DACKI_EN = 0x00000008u;  // reg.h:9996
inline constexpr std::uint32_t B_S0_DACKQ2_K = 0x003FF000u;  // reg.h:10007
inline constexpr std::uint32_t B_S0_DACKQ7_K = 0x0000FF00u;  // reg.h:10009
inline constexpr std::uint32_t B_S0_DACKQ8_K = 0x0000FF00u;  // reg.h:10011
inline constexpr std::uint32_t B_S0_DACKQ_AR = 0xF0000000u;  // reg.h:10004
inline constexpr std::uint32_t B_S0_DACKQ_EN = 0x00000008u;  // reg.h:10005
inline constexpr std::uint32_t B_S0_RXDC2_AVG = 0x000000C0u;  // reg.h:9143
inline constexpr std::uint32_t B_S0_RXDC2_MEN = 0x00000030u;  // reg.h:9144
inline constexpr std::uint32_t B_S0_RXDC2_Q2 = 0x0000000Fu;  // reg.h:9145
inline constexpr std::uint32_t B_S0_RXDC2_SEL = 0x00000300u;  // reg.h:9142
inline constexpr std::uint32_t B_S0_RXDC_I = 0x03FF0000u;  // reg.h:9139
inline constexpr std::uint32_t B_S0_RXDC_Q = 0xFC000000u;  // reg.h:9140
inline constexpr std::uint32_t B_S1_ADDCK_I = 0x000003FFu;  // reg.h:9500
inline constexpr std::uint32_t B_S1_ADDCK_Q = 0x000FFC00u;  // reg.h:9501
inline constexpr std::uint32_t B_S1_DACKI2_K = 0x003FF000u;  // reg.h:10156
inline constexpr std::uint32_t B_S1_DACKI8_K = 0x0000FF00u;  // reg.h:10160
inline constexpr std::uint32_t B_S1_DACKI_AR = 0xF0000000u;  // reg.h:10153
inline constexpr std::uint32_t B_S1_DACKI_EN = 0x00000008u;  // reg.h:10154
inline constexpr std::uint32_t B_S1_DACKI_K = 0x0000FF00u;  // reg.h:10158
inline constexpr std::uint32_t B_S1_DACKQ2_K = 0x003FF000u;  // reg.h:10165
inline constexpr std::uint32_t B_S1_DACKQ7_K = 0x0000FF00u;  // reg.h:10167
inline constexpr std::uint32_t B_S1_DACKQ8_K = 0x0000FF00u;  // reg.h:10169
inline constexpr std::uint32_t B_S1_DACKQ_AR = 0xF0000000u;  // reg.h:10162
inline constexpr std::uint32_t B_S1_DACKQ_EN = 0x00000008u;  // reg.h:10163
inline constexpr std::uint32_t B_S1_RXDC2_EN = 0x00000030u;  // reg.h:9489
inline constexpr std::uint32_t B_S1_RXDC2_Q2 = 0x0000000Fu;  // reg.h:9491
inline constexpr std::uint32_t B_S1_RXDC2_SEL = 0x00000300u;  // reg.h:9490
inline constexpr std::uint32_t B_S1_RXDC_I = 0x03FF0000u;  // reg.h:9486
inline constexpr std::uint32_t B_S1_RXDC_Q = 0xFC000000u;  // reg.h:9487
inline constexpr std::uint32_t B_TPG_MOD_F = 0x00000006u;  // reg.h:10197
inline constexpr std::uint32_t B_TSSI_THER = 0x3F000000u;  // reg.h:9339
inline constexpr std::uint32_t B_UPD_CLK_ADC_ON = 0x01000000u;  // reg.h:8919
inline constexpr std::uint32_t B_UPD_CLK_ADC_VAL = 0x06000000u;  // reg.h:8918
inline constexpr std::uint32_t RR_BIAS = 0x0000005Eu;  // reg.h:8697
inline constexpr std::uint32_t RR_BIASA = 0x00000060u;  // reg.h:8701
inline constexpr std::uint32_t RR_BIASA2 = 0x00000063u;  // reg.h:8709
inline constexpr std::uint32_t RR_BIASA2_LB = 0x0000001Cu;  // reg.h:8710
inline constexpr std::uint32_t RR_BIASA_A = 0x00000007u;  // reg.h:8708
inline constexpr std::uint32_t RR_BIAS_GAPK = 0x00080000u;  // reg.h:8698
inline constexpr std::uint32_t RR_BTC = 0x0000001Au;  // reg.h:8639
inline constexpr std::uint32_t RR_BTC_RXBB = 0x00000C00u;  // reg.h:8641
inline constexpr std::uint32_t RR_BTC_TXBB = 0x00007000u;  // reg.h:8640
inline constexpr std::uint32_t RR_CFGCH = 0x00000018u;  // reg.h:8611
inline constexpr std::uint32_t RR_DCK = 0x00000092u;  // reg.h:8764
inline constexpr std::uint32_t RR_DCK1 = 0x00000093u;  // reg.h:8770
inline constexpr std::uint32_t RR_DCK1_SEL = 0x00000008u;  // reg.h:8775
inline constexpr std::uint32_t RR_DCK2 = 0x00000094u;  // reg.h:8776
inline constexpr std::uint32_t RR_DCK2_CYCLE = 0x000000FCu;  // reg.h:8777
inline constexpr std::uint32_t RR_DCK_FINE = 0x00000002u;  // reg.h:8768
inline constexpr std::uint32_t RR_DCK_LV = 0x00000001u;  // reg.h:8769
inline constexpr std::uint32_t RR_DTXLOK = 0x00000008u;  // reg.h:8599
inline constexpr std::uint32_t RR_EN_TIA_IDA = 0x00000C00u;  // reg.h:8758
inline constexpr std::uint32_t RR_GAINTX = 0x00000056u;  // reg.h:8684
inline constexpr std::uint32_t RR_GAINTX_ALL = 0x0000FFFFu;  // reg.h:8685
inline constexpr std::uint32_t RR_GAINTX_BB = 0x0000001Fu;  // reg.h:8687
inline constexpr std::uint32_t RR_GAINTX_PAD = 0x000003E0u;  // reg.h:8686
inline constexpr std::uint32_t RR_LUTDBG = 0x000000DFu;  // reg.h:8830
inline constexpr std::uint32_t RR_LUTDBG_LOK = 0x00000004u;  // reg.h:8832
inline constexpr std::uint32_t RR_LUTWA = 0x00000033u;  // reg.h:8657
inline constexpr std::uint32_t RR_LUTWA_MASK = 0x000003FFu;  // reg.h:8658
inline constexpr std::uint32_t RR_LUTWD0 = 0x0000003Fu;  // reg.h:8662
inline constexpr std::uint32_t RR_LUTWE = 0x000000EFu;  // reg.h:8838
inline constexpr std::uint32_t RR_LUTWE_LOK = 0x00000004u;  // reg.h:8839
inline constexpr std::uint32_t RR_MIXER = 0x0000009Fu;  // reg.h:8787
inline constexpr std::uint32_t RR_MIXER_GN = 0x00000018u;  // reg.h:8788
inline constexpr std::uint32_t RR_MOD = 0x00000000u;  // reg.h:8563
inline constexpr std::uint32_t RR_MODOPT = 0x00000001u;  // reg.h:8584
inline constexpr std::uint32_t RR_MOD_DPK = 0x000FFFE0u;  // reg.h:8566
inline constexpr std::uint32_t RR_MOD_MASK = 0x000F0000u;  // reg.h:8567
inline constexpr std::uint32_t RR_MOD_M_RXBB = 0x000003E0u;  // reg.h:8582
inline constexpr std::uint32_t RR_MOD_M_RXG = 0x00003FF0u;  // reg.h:8581
inline constexpr std::uint32_t RR_MOD_V_DPK = 0x00000005u;  // reg.h:8577
inline constexpr std::uint32_t RR_MOD_V_RX = 0x00000003u;  // reg.h:8575
inline constexpr std::uint32_t RR_MOD_V_RXK2 = 0x00000007u;  // reg.h:8579
inline constexpr std::uint32_t RR_RCKC = 0x0000001Bu;  // reg.h:8642
inline constexpr std::uint32_t RR_RCKC_CA = 0x00007C00u;  // reg.h:8643
inline constexpr std::uint32_t RR_RCKD = 0x000000DEu;  // reg.h:8826
inline constexpr std::uint32_t RR_RCKD_BW = 0x00000004u;  // reg.h:8828
inline constexpr std::uint32_t RR_RCKD_POW = 0x000FE000u;  // reg.h:8827
inline constexpr std::uint32_t RR_RCKO = 0x0000001Du;  // reg.h:8645
inline constexpr std::uint32_t RR_RCKO_OFF = 0x00003E00u;  // reg.h:8646
inline constexpr std::uint32_t RR_RCKS = 0x0000001Cu;  // reg.h:8644
inline constexpr std::uint32_t RR_RFC = 0x000000F0u;  // reg.h:8840
inline constexpr std::uint32_t RR_RFC_CKEN = 0x00000002u;  // reg.h:8842
inline constexpr std::uint32_t RR_RSV1 = 0x00000005u;  // reg.h:8595
inline constexpr std::uint32_t RR_RSV1_RST = 0x00000001u;  // reg.h:8596
inline constexpr std::uint32_t RR_RSV2 = 0x00000009u;  // reg.h:8600
inline constexpr std::uint32_t RR_RSV4 = 0x0000001Fu;  // reg.h:8650
inline constexpr std::uint32_t RR_RXA = 0x0000008Au;  // reg.h:8740
inline constexpr std::uint32_t RR_RXA2 = 0x0000008Cu;  // reg.h:8743
inline constexpr std::uint32_t RR_RXA2_C1 = 0x00001C00u;  // reg.h:8746
inline constexpr std::uint32_t RR_RXA2_C2 = 0x000003F8u;  // reg.h:8747
inline constexpr std::uint32_t RR_RXA_DPK = 0x00000300u;  // reg.h:8741
inline constexpr std::uint32_t RR_RXBB = 0x00000083u;  // reg.h:8726
inline constexpr std::uint32_t RR_RXBB2 = 0x0000008Fu;  // reg.h:8755
inline constexpr std::uint32_t RR_RXBB_ATTC = 0x00000007u;  // reg.h:8733
inline constexpr std::uint32_t RR_RXBB_ATTR = 0x000000F0u;  // reg.h:8732
inline constexpr std::uint32_t RR_RXBB_C1G = 0x00000300u;  // reg.h:8730
inline constexpr std::uint32_t RR_RXBB_C2G = 0x0001FC00u;  // reg.h:8728
inline constexpr std::uint32_t RR_RXIQGEN = 0x0000008Du;  // reg.h:8752
inline constexpr std::uint32_t RR_RXIQGEN_ATTH = 0x00006000u;  // reg.h:8754
inline constexpr std::uint32_t RR_RXIQGEN_ATTL = 0x00001F00u;  // reg.h:8753
inline constexpr std::uint32_t RR_RXK = 0x00000020u;  // reg.h:8653
inline constexpr std::uint32_t RR_RXKPLL = 0x0000001Eu;  // reg.h:8647
inline constexpr std::uint32_t RR_RXKPLL_OFF = 0x0000003Fu;  // reg.h:8648
inline constexpr std::uint32_t RR_RXKPLL_POW = 0x00080000u;  // reg.h:8649
inline constexpr std::uint32_t RR_RXK_PLLEN = 0x00000020u;  // reg.h:8656
inline constexpr std::uint32_t RR_RXK_SEL2G = 0x00000100u;  // reg.h:8654
inline constexpr std::uint32_t RR_RXK_SEL5G = 0x00000080u;  // reg.h:8655
inline constexpr std::uint32_t RR_RXPOW = 0x00000080u;  // reg.h:8724
inline constexpr std::uint32_t RR_RXPOW_IQK = 0x00030000u;  // reg.h:8725
inline constexpr std::uint32_t RR_TXATANK = 0x00000064u;  // reg.h:8711
inline constexpr std::uint32_t RR_TXATANK_LBSW = 0x00018000u;  // reg.h:8713
inline constexpr std::uint32_t RR_TXG1 = 0x00000051u;  // reg.h:8672
inline constexpr std::uint32_t RR_TXG1_ATT1 = 0x00000800u;  // reg.h:8674
inline constexpr std::uint32_t RR_TXG1_ATT2 = 0x00080000u;  // reg.h:8673
inline constexpr std::uint32_t RR_TXG2 = 0x00000052u;  // reg.h:8675
inline constexpr std::uint32_t RR_TXG2_ATT0 = 0x00000800u;  // reg.h:8676
inline constexpr std::uint32_t RR_TXGA = 0x00000055u;  // reg.h:8678
inline constexpr std::uint32_t RR_TXGA_LOK_EN = 0x00000001u;  // reg.h:8681
inline constexpr std::uint32_t RR_TXMO = 0x00000058u;  // reg.h:8688
inline constexpr std::uint32_t RR_TXMO_COI = 0x000F8000u;  // reg.h:8689
inline constexpr std::uint32_t RR_TXMO_COQ = 0x00007C00u;  // reg.h:8690
inline constexpr std::uint32_t RR_TXPOW = 0x0000007Fu;  // reg.h:8720
inline constexpr std::uint32_t RR_TXPOW_TXA = 0x00000100u;  // reg.h:8721
inline constexpr std::uint32_t RR_TXPOW_TXG = 0x00000002u;  // reg.h:8723
inline constexpr std::uint32_t RR_TXRSV = 0x0000005Cu;  // reg.h:8695
inline constexpr std::uint32_t RR_TXRSV_GAPK = 0x00080000u;  // reg.h:8696
inline constexpr std::uint32_t RR_WLSEL = 0x00000002u;  // reg.h:8591
inline constexpr std::uint32_t RR_WLSEL_AG = 0x00070000u;  // reg.h:8592
inline constexpr std::uint32_t RR_XALNA2 = 0x00000090u;  // reg.h:8761
inline constexpr std::uint32_t RR_XALNA2_SW = 0x00000003u;  // reg.h:8763
inline constexpr std::uint32_t RR_XGLNA2 = 0x00000085u;  // reg.h:8736
inline constexpr std::uint32_t RR_XGLNA2_SW = 0x00000003u;  // reg.h:8737
inline constexpr std::uint32_t R_ADC_FIFO = 0x000020FCu;  // reg.h:9361
inline constexpr std::uint32_t R_ANAPAR = 0x0000032Cu;  // reg.h:8873
inline constexpr std::uint32_t R_ANAPAR_PW15 = 0x0000030Cu;  // reg.h:8869
inline constexpr std::uint32_t R_CFIR_LUT = 0x00008154u;  // reg.h:10286
inline constexpr std::uint32_t R_CFIR_MAP = 0x00008150u;  // reg.h:10285
inline constexpr std::uint32_t R_CFIR_SYS = 0x00008120u;  // reg.h:10266
inline constexpr std::uint32_t R_COEF_SEL = 0x00008104u;  // reg.h:10258
inline constexpr std::uint32_t R_DBG32_D = 0x00001730u;  // reg.h:9164
inline constexpr std::uint32_t R_DPD_BND = 0x000081B4u;  // reg.h:10301
inline constexpr std::uint32_t R_DPD_CH0 = 0x000081ACu;  // reg.h:10300
inline constexpr std::uint32_t R_DPD_CH0A = 0x000081BCu;  // reg.h:10304
inline constexpr std::uint32_t R_DPD_COM = 0x000081C8u;  // reg.h:10312
inline constexpr std::uint32_t R_DPD_V1 = 0x000081A0u;  // reg.h:10298
inline constexpr std::uint32_t R_DPK_CFG = 0x000080B8u;  // reg.h:10220
inline constexpr std::uint32_t R_DPK_CFG2 = 0x000080BCu;  // reg.h:10222
inline constexpr std::uint32_t R_DPK_CFG3 = 0x000080C0u;  // reg.h:10224
inline constexpr std::uint32_t R_DPK_CTL = 0x000080B0u;  // reg.h:10218
inline constexpr std::uint32_t R_GAPK = 0x000080E0u;  // reg.h:10235
inline constexpr std::uint32_t R_IOQ_IQK_DPK = 0x00000C60u;  // reg.h:9056
inline constexpr std::uint32_t R_IQKCH = 0x00009FE4u;  // reg.h:10362
inline constexpr std::uint32_t R_IQKINF = 0x00009FE0u;  // reg.h:10353
inline constexpr std::uint32_t R_IQKINF2 = 0x00009FE8u;  // reg.h:10366
inline constexpr std::uint32_t R_IQK_CFG = 0x00008034u;  // reg.h:10191
inline constexpr std::uint32_t R_IQK_COM = 0x00008018u;  // reg.h:10180
inline constexpr std::uint32_t R_IQK_DIF1 = 0x00008020u;  // reg.h:10183
inline constexpr std::uint32_t R_IQK_DIF2 = 0x00008024u;  // reg.h:10185
inline constexpr std::uint32_t R_IQK_DIF4 = 0x0000802Cu;  // reg.h:10187
inline constexpr std::uint32_t R_IQK_RES = 0x00008124u;  // reg.h:10267
inline constexpr std::uint32_t R_KIP = 0x00008140u;  // reg.h:10277
inline constexpr std::uint32_t R_KIP_CLK = 0x0000808Cu;  // reg.h:10210
inline constexpr std::uint32_t R_KIP_IQP = 0x000081CCu;  // reg.h:10314
inline constexpr std::uint32_t R_KIP_RPT1 = 0x000080D4u;  // reg.h:10227
inline constexpr std::uint32_t R_KIP_SYSCFG = 0x00008088u;  // reg.h:10209
inline constexpr std::uint32_t R_KPATH_CFG = 0x000080D0u;  // reg.h:10225
inline constexpr std::uint32_t R_LDL_NORM = 0x000080A0u;  // reg.h:10214
inline constexpr std::uint32_t R_LOAD_COEF = 0x000081DCu;  // reg.h:10320
inline constexpr std::uint32_t R_MDPK_RX_DCK = 0x00008074u;  // reg.h:10202
inline constexpr std::uint32_t R_MDPK_SYNC = 0x00008070u;  // reg.h:10198
inline constexpr std::uint32_t R_NCTL_CFG = 0x00008000u;  // reg.h:10170
inline constexpr std::uint32_t R_NCTL_N1 = 0x00008010u;  // reg.h:10177
inline constexpr std::uint32_t R_NCTL_RPT = 0x00008008u;  // reg.h:10175
inline constexpr std::uint32_t R_NCTL_RW = 0x00008080u;  // reg.h:10206
inline constexpr std::uint32_t R_P0_NRBW = 0x000012B8u;  // reg.h:9135
inline constexpr std::uint32_t R_P0_RFCTM = 0x00005864u;  // reg.h:9941
inline constexpr std::uint32_t R_P0_RFCTM_RDY = 0x04000000u;  // reg.h:9946
inline constexpr std::uint32_t R_P0_RXCK = 0x000012A0u;  // reg.h:9120
inline constexpr std::uint32_t R_P0_TMETER = 0x00005810u;  // reg.h:9923
inline constexpr std::uint32_t R_P0_TSSI_BASE = 0x00005C00u;  // reg.h:9993
inline constexpr std::uint32_t R_P0_TSSI_TRK = 0x00005818u;  // reg.h:9931
inline constexpr std::uint32_t R_P1_DBGMOD = 0x000032B8u;  // reg.h:9483
inline constexpr std::uint32_t R_P1_RFCTM = 0x00007864u;  // reg.h:10131
inline constexpr std::uint32_t R_P1_RFCTM_RDY = 0x04000000u;  // reg.h:10134
inline constexpr std::uint32_t R_P1_TMETER = 0x00007810u;  // reg.h:10119
inline constexpr std::uint32_t R_RFGAIN = 0x00008144u;  // reg.h:10280
inline constexpr std::uint32_t R_RFGAIN_BND = 0x00008148u;  // reg.h:10283
inline constexpr std::uint32_t R_RPT_COM = 0x000080FCu;  // reg.h:10246
inline constexpr std::uint32_t R_RXIQC = 0x0000813Cu;  // reg.h:10272
inline constexpr std::uint32_t R_S0_ADDCK = 0x00001E00u;  // reg.h:9353
inline constexpr std::uint32_t R_S0_DACKI = 0x00005E00u;  // reg.h:9994
inline constexpr std::uint32_t R_S0_DACKI2 = 0x00005E30u;  // reg.h:9997
inline constexpr std::uint32_t R_S0_DACKI7 = 0x00005E44u;  // reg.h:9999
inline constexpr std::uint32_t R_S0_DACKI8 = 0x00005E48u;  // reg.h:10001
inline constexpr std::uint32_t R_S0_DACKQ = 0x00005E50u;  // reg.h:10003
inline constexpr std::uint32_t R_S0_DACKQ2 = 0x00005E80u;  // reg.h:10006
inline constexpr std::uint32_t R_S0_DACKQ7 = 0x00005E94u;  // reg.h:10008
inline constexpr std::uint32_t R_S0_DACKQ8 = 0x00005E98u;  // reg.h:10010
inline constexpr std::uint32_t R_S0_RXDC = 0x000012D4u;  // reg.h:9138
inline constexpr std::uint32_t R_S0_RXDC2 = 0x000012D8u;  // reg.h:9141
inline constexpr std::uint32_t R_S1_ADDCK = 0x00003E00u;  // reg.h:9499
inline constexpr std::uint32_t R_S1_DACKI = 0x00007E00u;  // reg.h:10152
inline constexpr std::uint32_t R_S1_DACKI2 = 0x00007E30u;  // reg.h:10155
inline constexpr std::uint32_t R_S1_DACKI7 = 0x00007E44u;  // reg.h:10157
inline constexpr std::uint32_t R_S1_DACKI8 = 0x00007E48u;  // reg.h:10159
inline constexpr std::uint32_t R_S1_DACKQ = 0x00007E50u;  // reg.h:10161
inline constexpr std::uint32_t R_S1_DACKQ2 = 0x00007E80u;  // reg.h:10164
inline constexpr std::uint32_t R_S1_DACKQ7 = 0x00007E94u;  // reg.h:10166
inline constexpr std::uint32_t R_S1_DACKQ8 = 0x00007E98u;  // reg.h:10168
inline constexpr std::uint32_t R_S1_RXDC = 0x000032D4u;  // reg.h:9485
inline constexpr std::uint32_t R_S1_RXDC2 = 0x000032D8u;  // reg.h:9488
inline constexpr std::uint32_t R_TPG_MOD = 0x0000806Cu;  // reg.h:10196
inline constexpr std::uint32_t R_TSSI_THER = 0x00001C10u;  // reg.h:9338
inline constexpr std::uint32_t R_TSSI_THOF = 0x00007C00u;  // reg.h:10151
inline constexpr std::uint32_t R_TXAGC_RFK = 0x000081C4u;  // reg.h:10310
inline constexpr std::uint32_t R_TXIQC = 0x00008138u;  // reg.h:10271
inline constexpr std::uint32_t R_UPD_CLK_ADC = 0x00000700u;  // reg.h:8916
} // namespace reg

// ---------------------------------------------------------------------------
// rtw8852a_rfk_table.c: 74 tables, 1232 definitions
// ---------------------------------------------------------------------------

// rtw8852a_rfk_table.c:7-38 rtw8852a_tssi_sys_defs (30 defs: WM=30)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_tssi_sys_defs[] = {
    {kWm, 0, 0x000012A8u, 0x00000001u, 0x00000001u},
    {kWm, 0, 0x000012A8u, 0x0000000Eu, 0x00000002u},
    {kWm, 0, 0x000032A8u, 0x00000001u, 0x00000001u},
    {kWm, 0, 0x000032A8u, 0x0000000Eu, 0x00000002u},
    {kWm, 0, 0x000012BCu, 0x000000F0u, 0x00000005u},
    {kWm, 0, 0x000012BCu, 0x00000F00u, 0x00000005u},
    {kWm, 0, 0x000012BCu, 0x000F0000u, 0x00000005u},
    {kWm, 0, 0x000012BCu, 0x0000F000u, 0x00000005u},
    {kWm, 0, 0x0000120Cu, 0x000000FFu, 0x00000033u},
    {kWm, 0, 0x000012C0u, 0x0FF00000u, 0x00000033u},
    {kWm, 0, 0x000032BCu, 0x000000F0u, 0x00000005u},
    {kWm, 0, 0x000032BCu, 0x00000F00u, 0x00000005u},
    {kWm, 0, 0x000032BCu, 0x000F0000u, 0x00000005u},
    {kWm, 0, 0x000032BCu, 0x0000F000u, 0x00000005u},
    {kWm, 0, 0x0000320Cu, 0x000000FFu, 0x00000033u},
    {kWm, 0, 0x000032C0u, 0x0FF00000u, 0x00000033u},
    {kWm, 0, 0x00000300u, 0xFF000000u, 0x00000019u},
    {kWm, 0, 0x00000304u, 0x000000FFu, 0x00000019u},
    {kWm, 0, 0x00000304u, 0x0000FF00u, 0x0000001Du},
    {kWm, 0, 0x00000314u, 0xFFFF0000u, 0x00002044u},
    {kWm, 0, 0x00000318u, 0x0000FFFFu, 0x00002042u},
    {kWm, 0, 0x00000318u, 0xFFFF0000u, 0x00002002u},
    {kWm, 0, 0x00000020u, 0x00006000u, 0x00000003u},
    {kWm, 0, 0x00000024u, 0x00006000u, 0x00000003u},
    {kWm, 0, 0x00000704u, 0xFFFF0000u, 0x0000601Eu},
    {kWm, 0, 0x00002704u, 0xFFFF0000u, 0x0000601Eu},
    {kWm, 0, 0x00000700u, 0xF0000000u, 0x00000004u},
    {kWm, 0, 0x00002700u, 0xF0000000u, 0x00000004u},
    {kWm, 0, 0x00000650u, 0x3C000000u, 0x00000000u},
    {kWm, 0, 0x00002650u, 0x3C000000u, 0x00000000u},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_tssi_sys_defs = {
    "rtw8852a_tssi_sys_defs", kDefs_rtw8852a_tssi_sys_defs, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_tssi_sys_defs))};

// rtw8852a_rfk_table.c:42-47 rtw8852a_tssi_sys_defs_2g (4 defs: WM=4)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_tssi_sys_defs_2g[] = {
    {kWm, 0, 0x0000120Cu, 0x000000FFu, 0x00000033u},
    {kWm, 0, 0x000012C0u, 0x0FF00000u, 0x00000033u},
    {kWm, 0, 0x000032C0u, 0x0FF00000u, 0x00000033u},
    {kWm, 0, 0x0000320Cu, 0x000000FFu, 0x00000033u},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_tssi_sys_defs_2g = {
    "rtw8852a_tssi_sys_defs_2g", kDefs_rtw8852a_tssi_sys_defs_2g, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_tssi_sys_defs_2g))};

// rtw8852a_rfk_table.c:51-56 rtw8852a_tssi_sys_defs_5g (4 defs: WM=4)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_tssi_sys_defs_5g[] = {
    {kWm, 0, 0x0000120Cu, 0x000000FFu, 0x00000044u},
    {kWm, 0, 0x000012C0u, 0x0FF00000u, 0x00000044u},
    {kWm, 0, 0x000032C0u, 0x0FF00000u, 0x00000044u},
    {kWm, 0, 0x0000320Cu, 0x000000FFu, 0x00000044u},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_tssi_sys_defs_5g = {
    "rtw8852a_tssi_sys_defs_5g", kDefs_rtw8852a_tssi_sys_defs_5g, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_tssi_sys_defs_5g))};

// rtw8852a_rfk_table.c:60-217 rtw8852a_tssi_txpwr_ctrl_bb_defs_a (156 defs: WM=156)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_tssi_txpwr_ctrl_bb_defs_a[] = {
    {kWm, 0, 0x00005800u, 0x000000FFu, 0x0000007Fu},
    {kWm, 0, 0x00005800u, 0x0000FF00u, 0x00000080u},
    {kWm, 0, 0x00005800u, 0x003F0000u, 0x0000003Fu},
    {kWm, 0, 0x00005800u, 0x10000000u, 0x00000000u},
    {kWm, 0, 0x00005800u, 0x20000000u, 0x00000000u},
    {kWm, 0, 0x00005800u, 0xC0000000u, 0x00000000u},
    {kWm, 0, 0x00005804u, 0xF8000000u, 0x00000000u},
    {kWm, 0, 0x0000580Cu, 0x0000007Fu, 0x00000040u},
    {kWm, 0, 0x0000580Cu, 0x00007F00u, 0x00000040u},
    {kWm, 0, 0x0000580Cu, 0x00008000u, 0x00000000u},
    {kWm, 0, 0x0000580Cu, 0x0FFF0000u, 0x00000000u},
    {kWm, 0, 0x00005810u, 0x000001FFu, 0x00000000u},
    {kWm, 0, 0x00005810u, 0x00000200u, 0x00000000u},
    {kWm, 0, 0x00005810u, 0x0000FC00u, 0x00000000u},
    {kWm, 0, 0x00005810u, 0x00010000u, 0x00000001u},
    {kWm, 0, 0x00005810u, 0x00FE0000u, 0x00000000u},
    {kWm, 0, 0x00005810u, 0x01000000u, 0x00000001u},
    {kWm, 0, 0x00005810u, 0x06000000u, 0x00000000u},
    {kWm, 0, 0x00005810u, 0x38000000u, 0x00000003u},
    {kWm, 0, 0x00005810u, 0x40000000u, 0x00000001u},
    {kWm, 0, 0x00005810u, 0x80000000u, 0x00000000u},
    {kWm, 0, 0x00005814u, 0x000003FFu, 0x00000000u},
    {kWm, 0, 0x00005814u, 0x00000C00u, 0x00000000u},
    {kWm, 0, 0x00005814u, 0x00001000u, 0x00000001u},
    {kWm, 0, 0x00005814u, 0x00002000u, 0x00000000u},
    {kWm, 0, 0x00005814u, 0x00004000u, 0x00000001u},
    {kWm, 0, 0x00005814u, 0x00038000u, 0x00000005u},
    {kWm, 0, 0x00005814u, 0x003C0000u, 0x00000000u},
    {kWm, 0, 0x00005814u, 0x01C00000u, 0x00000000u},
    {kWm, 0, 0x00005814u, 0x18000000u, 0x00000000u},
    {kWm, 0, 0x00005814u, 0xE0000000u, 0x00000000u},
    {kWm, 0, 0x00005818u, 0x000000FFu, 0x00000000u},
    {kWm, 0, 0x00005818u, 0x0001FF00u, 0x00000018u},
    {kWm, 0, 0x00005818u, 0x03FE0000u, 0x00000016u},
    {kWm, 0, 0x00005818u, 0xFC000000u, 0x00000000u},
    {kWm, 0, 0x0000581Cu, 0x000003FFu, 0x00000280u},
    {kWm, 0, 0x0000581Cu, 0x000FFC00u, 0x00000200u},
    {kWm, 0, 0x0000581Cu, 0x00100000u, 0x00000000u},
    {kWm, 0, 0x0000581Cu, 0x01E00000u, 0x00000008u},
    {kWm, 0, 0x0000581Cu, 0x01E00000u, 0x0000000Eu},
    {kWm, 0, 0x0000581Cu, 0x1E000000u, 0x00000008u},
    {kWm, 0, 0x0000581Cu, 0x1E000000u, 0x0000000Eu},
    {kWm, 0, 0x0000581Cu, 0x20000000u, 0x00000000u},
    {kWm, 0, 0x00005820u, 0x00000FFFu, 0x00000080u},
    {kWm, 0, 0x00005820u, 0x0000F000u, 0x0000000Fu},
    {kWm, 0, 0x00005820u, 0x001F0000u, 0x00000000u},
    {kWm, 0, 0x00005820u, 0xFFE00000u, 0x00000000u},
    {kWm, 0, 0x00005824u, 0x0003FFFFu, 0x000115F2u},
    {kWm, 0, 0x00005824u, 0x3FFC0000u, 0x00000000u},
    {kWm, 0, 0x00005828u, 0x00000FFFu, 0x00000121u},
    {kWm, 0, 0x0000582Cu, 0x0003FFFFu, 0x000115F2u},
    {kWm, 0, 0x0000582Cu, 0x3FFC0000u, 0x00000000u},
    {kWm, 0, 0x00005830u, 0x00000FFFu, 0x00000121u},
    {kWm, 0, 0x00005834u, 0x0003FFFFu, 0x000115F2u},
    {kWm, 0, 0x00005834u, 0x3FFC0000u, 0x00000000u},
    {kWm, 0, 0x00005838u, 0x00000FFFu, 0x00000121u},
    {kWm, 0, 0x0000583Cu, 0x0003FFFFu, 0x000115F2u},
    {kWm, 0, 0x0000583Cu, 0x3FFC0000u, 0x00000000u},
    {kWm, 0, 0x00005840u, 0x00000FFFu, 0x00000121u},
    {kWm, 0, 0x00005844u, 0x0003FFFFu, 0x000115F2u},
    {kWm, 0, 0x00005844u, 0x3FFC0000u, 0x00000000u},
    {kWm, 0, 0x00005848u, 0x00000FFFu, 0x00000121u},
    {kWm, 0, 0x0000584Cu, 0x0003FFFFu, 0x000115F2u},
    {kWm, 0, 0x0000584Cu, 0x3FFC0000u, 0x00000000u},
    {kWm, 0, 0x00005850u, 0x00000FFFu, 0x00000121u},
    {kWm, 0, 0x00005854u, 0x0003FFFFu, 0x000115F2u},
    {kWm, 0, 0x00005854u, 0x3FFC0000u, 0x00000000u},
    {kWm, 0, 0x00005858u, 0x00000FFFu, 0x00000121u},
    {kWm, 0, 0x0000585Cu, 0x0003FFFFu, 0x000115F2u},
    {kWm, 0, 0x0000585Cu, 0x3FFC0000u, 0x00000000u},
    {kWm, 0, 0x00005860u, 0x00000FFFu, 0x00000121u},
    {kWm, 0, 0x00005828u, 0x003FF000u, 0x00000000u},
    {kWm, 0, 0x00005828u, 0x7FC00000u, 0x00000000u},
    {kWm, 0, 0x00005830u, 0x003FF000u, 0x00000000u},
    {kWm, 0, 0x00005830u, 0x7FC00000u, 0x00000000u},
    {kWm, 0, 0x00005838u, 0x003FF000u, 0x00000000u},
    {kWm, 0, 0x00005838u, 0x7FC00000u, 0x00000000u},
    {kWm, 0, 0x00005840u, 0x003FF000u, 0x00000000u},
    {kWm, 0, 0x00005840u, 0x7FC00000u, 0x00000000u},
    {kWm, 0, 0x00005848u, 0x003FF000u, 0x00000000u},
    {kWm, 0, 0x00005848u, 0x7FC00000u, 0x00000000u},
    {kWm, 0, 0x00005850u, 0x003FF000u, 0x00000000u},
    {kWm, 0, 0x00005850u, 0x7FC00000u, 0x00000000u},
    {kWm, 0, 0x00005858u, 0x003FF000u, 0x00000000u},
    {kWm, 0, 0x00005858u, 0x7FC00000u, 0x00000000u},
    {kWm, 0, 0x00005860u, 0x003FF000u, 0x00000000u},
    {kWm, 0, 0x00005860u, 0x7FC00000u, 0x00000000u},
    {kWm, 0, 0x00005860u, 0x80000000u, 0x00000000u},
    {kWm, 0, 0x00005864u, 0x000003FFu, 0x000001FFu},
    {kWm, 0, 0x00005864u, 0x000FFC00u, 0x00000200u},
    {kWm, 0, 0x00005864u, 0x03F00000u, 0x00000000u},
    {kWm, 0, 0x00005864u, 0x04000000u, 0x00000000u},
    {kWm, 0, 0x00005898u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x0000589Cu, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x000058A0u, 0x000000FFu, 0x000000FDu},
    {kWm, 0, 0x000058A0u, 0x0000FF00u, 0x000000E5u},
    {kWm, 0, 0x000058A0u, 0x00FF0000u, 0x000000CDu},
    {kWm, 0, 0x000058A0u, 0xFF000000u, 0x000000B5u},
    {kWm, 0, 0x000058A4u, 0x000000FFu, 0x00000016u},
    {kWm, 0, 0x000058A4u, 0x0001FF00u, 0x00000000u},
    {kWm, 0, 0x000058A4u, 0x03FE0000u, 0x00000000u},
    {kWm, 0, 0x000058A8u, 0x000001FFu, 0x00000000u},
    {kWm, 0, 0x000058A8u, 0x0003FE00u, 0x00000000u},
    {kWm, 0, 0x000058A8u, 0x07FC0000u, 0x00000000u},
    {kWm, 0, 0x000058ACu, 0x000001FFu, 0x00000000u},
    {kWm, 0, 0x000058ACu, 0x0003FE00u, 0x00000000u},
    {kWm, 0, 0x000058ACu, 0x07FC0000u, 0x00000000u},
    {kWm, 0, 0x000058B0u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x000058B4u, 0x0000001Fu, 0x00000000u},
    {kWm, 0, 0x000058B4u, 0x00000020u, 0x00000000u},
    {kWm, 0, 0x000058B4u, 0x000001C0u, 0x00000000u},
    {kWm, 0, 0x000058B4u, 0x00000200u, 0x00000000u},
    {kWm, 0, 0x000058B4u, 0x0000F000u, 0x00000002u},
    {kWm, 0, 0x000058B4u, 0x00FF0000u, 0x00000000u},
    {kWm, 0, 0x000058B4u, 0x7F000000u, 0x0000000Au},
    {kWm, 0, 0x000058B8u, 0x0000007Fu, 0x00000028u},
    {kWm, 0, 0x000058B8u, 0x00007F00u, 0x00000076u},
    {kWm, 0, 0x000058B8u, 0x007F0000u, 0x00000000u},
    {kWm, 0, 0x000058B8u, 0x7F000000u, 0x00000000u},
    {kWm, 0, 0x000058BCu, 0x000000FFu, 0x0000007Fu},
    {kWm, 0, 0x000058BCu, 0x0000FF00u, 0x00000080u},
    {kWm, 0, 0x000058BCu, 0x00030000u, 0x00000003u},
    {kWm, 0, 0x000058BCu, 0x000C0000u, 0x00000001u},
    {kWm, 0, 0x000058BCu, 0x00300000u, 0x00000002u},
    {kWm, 0, 0x000058BCu, 0x00C00000u, 0x00000002u},
    {kWm, 0, 0x000058BCu, 0x07000000u, 0x00000007u},
    {kWm, 0, 0x000058C0u, 0x00FE0000u, 0x0000003Fu},
    {kWm, 0, 0x000058C0u, 0xFF000000u, 0x00000000u},
    {kWm, 0, 0x000058C4u, 0x0003FFFFu, 0x0003FFFFu},
    {kWm, 0, 0x000058C4u, 0x3FFC0000u, 0x00000000u},
    {kWm, 0, 0x000058C4u, 0xC0000000u, 0x00000000u},
    {kWm, 0, 0x000058C8u, 0x00FFFFFFu, 0x00000000u},
    {kWm, 0, 0x000058C8u, 0xF0000000u, 0x00000000u},
    {kWm, 0, 0x000058CCu, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x000058D0u, 0x00001FFFu, 0x00000101u},
    {kWm, 0, 0x000058D0u, 0x0001E000u, 0x00000004u},
    {kWm, 0, 0x000058D0u, 0x03FE0000u, 0x00000100u},
    {kWm, 0, 0x000058D0u, 0x04000000u, 0x00000000u},
    {kWm, 0, 0x000058D4u, 0x000000FFu, 0x00000000u},
    {kWm, 0, 0x000058D4u, 0x0003FE00u, 0x000000FFu},
    {kWm, 0, 0x000058D4u, 0x07FC0000u, 0x00000100u},
    {kWm, 0, 0x000058D8u, 0x000001FFu, 0x0000016Cu},
    {kWm, 0, 0x000058D8u, 0x0003FE00u, 0x0000005Cu},
    {kWm, 0, 0x000058D8u, 0x000C0000u, 0x00000002u},
    {kWm, 0, 0x000058D8u, 0xFFF00000u, 0x00000800u},
    {kWm, 0, 0x000058DCu, 0x000000FFu, 0x0000007Fu},
    {kWm, 0, 0x000058DCu, 0x0000FF00u, 0x00000080u},
    {kWm, 0, 0x000058DCu, 0x00010000u, 0x00000000u},
    {kWm, 0, 0x000058DCu, 0x3FF00000u, 0x00000000u},
    {kWm, 0, 0x000058DCu, 0x80000000u, 0x00000001u},
    {kWm, 0, 0x000058F0u, 0x000001FFu, 0x000001FFu},
    {kWm, 0, 0x000058F0u, 0x0003FE00u, 0x00000000u},
    {kWm, 0, 0x000058F4u, 0x000003FFu, 0x00000000u},
    {kWm, 0, 0x000058F4u, 0x000FFC00u, 0x00000000u},
    {kWm, 0, 0x000058F4u, 0x000003FFu, 0x00000000u},
    {kWm, 0, 0x000058F4u, 0x000FFC00u, 0x00000000u},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_tssi_txpwr_ctrl_bb_defs_a = {
    "rtw8852a_tssi_txpwr_ctrl_bb_defs_a", kDefs_rtw8852a_tssi_txpwr_ctrl_bb_defs_a, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_tssi_txpwr_ctrl_bb_defs_a))};

// rtw8852a_rfk_table.c:221-378 rtw8852a_tssi_txpwr_ctrl_bb_defs_b (156 defs: WM=156)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_tssi_txpwr_ctrl_bb_defs_b[] = {
    {kWm, 0, 0x00007800u, 0x000000FFu, 0x0000007Fu},
    {kWm, 0, 0x00007800u, 0x0000FF00u, 0x00000080u},
    {kWm, 0, 0x00007800u, 0x003F0000u, 0x0000003Fu},
    {kWm, 0, 0x00007800u, 0x10000000u, 0x00000000u},
    {kWm, 0, 0x00007800u, 0x20000000u, 0x00000000u},
    {kWm, 0, 0x00007800u, 0xC0000000u, 0x00000000u},
    {kWm, 0, 0x00007804u, 0xF8000000u, 0x00000000u},
    {kWm, 0, 0x0000780Cu, 0x0000007Fu, 0x00000040u},
    {kWm, 0, 0x0000780Cu, 0x00007F00u, 0x00000040u},
    {kWm, 0, 0x0000780Cu, 0x00008000u, 0x00000000u},
    {kWm, 0, 0x0000780Cu, 0x0FFF0000u, 0x00000000u},
    {kWm, 0, 0x00007810u, 0x000001FFu, 0x00000000u},
    {kWm, 0, 0x00007810u, 0x00000200u, 0x00000000u},
    {kWm, 0, 0x00007810u, 0x0000FC00u, 0x00000000u},
    {kWm, 0, 0x00007810u, 0x00010000u, 0x00000001u},
    {kWm, 0, 0x00007810u, 0x00FE0000u, 0x00000000u},
    {kWm, 0, 0x00007810u, 0x01000000u, 0x00000001u},
    {kWm, 0, 0x00007810u, 0x06000000u, 0x00000000u},
    {kWm, 0, 0x00007810u, 0x38000000u, 0x00000003u},
    {kWm, 0, 0x00007810u, 0x40000000u, 0x00000001u},
    {kWm, 0, 0x00007810u, 0x80000000u, 0x00000000u},
    {kWm, 0, 0x00007814u, 0x000003FFu, 0x00000000u},
    {kWm, 0, 0x00007814u, 0x00000C00u, 0x00000000u},
    {kWm, 0, 0x00007814u, 0x00001000u, 0x00000001u},
    {kWm, 0, 0x00007814u, 0x00002000u, 0x00000000u},
    {kWm, 0, 0x00007814u, 0x00004000u, 0x00000001u},
    {kWm, 0, 0x00007814u, 0x00038000u, 0x00000005u},
    {kWm, 0, 0x00007814u, 0x003C0000u, 0x00000000u},
    {kWm, 0, 0x00007814u, 0x01C00000u, 0x00000000u},
    {kWm, 0, 0x00007814u, 0x18000000u, 0x00000000u},
    {kWm, 0, 0x00007814u, 0xE0000000u, 0x00000000u},
    {kWm, 0, 0x00007818u, 0x000000FFu, 0x00000000u},
    {kWm, 0, 0x00007818u, 0x0001FF00u, 0x00000018u},
    {kWm, 0, 0x00007818u, 0x03FE0000u, 0x00000016u},
    {kWm, 0, 0x00007818u, 0xFC000000u, 0x00000000u},
    {kWm, 0, 0x0000781Cu, 0x000003FFu, 0x00000280u},
    {kWm, 0, 0x0000781Cu, 0x000FFC00u, 0x00000200u},
    {kWm, 0, 0x0000781Cu, 0x00100000u, 0x00000000u},
    {kWm, 0, 0x0000781Cu, 0x01E00000u, 0x00000008u},
    {kWm, 0, 0x0000781Cu, 0x01E00000u, 0x0000000Eu},
    {kWm, 0, 0x0000781Cu, 0x1E000000u, 0x00000008u},
    {kWm, 0, 0x0000781Cu, 0x1E000000u, 0x0000000Eu},
    {kWm, 0, 0x0000781Cu, 0x20000000u, 0x00000000u},
    {kWm, 0, 0x00007820u, 0x00000FFFu, 0x00000080u},
    {kWm, 0, 0x00007820u, 0x0000F000u, 0x00000000u},
    {kWm, 0, 0x00007820u, 0x001F0000u, 0x00000000u},
    {kWm, 0, 0x00007820u, 0xFFE00000u, 0x00000000u},
    {kWm, 0, 0x00007824u, 0x0003FFFFu, 0x000115F2u},
    {kWm, 0, 0x00007824u, 0x3FFC0000u, 0x00000000u},
    {kWm, 0, 0x00007828u, 0x00000FFFu, 0x00000121u},
    {kWm, 0, 0x0000782Cu, 0x0003FFFFu, 0x000115F2u},
    {kWm, 0, 0x0000782Cu, 0x3FFC0000u, 0x00000000u},
    {kWm, 0, 0x00007830u, 0x00000FFFu, 0x00000121u},
    {kWm, 0, 0x00007834u, 0x0003FFFFu, 0x000115F2u},
    {kWm, 0, 0x00007834u, 0x3FFC0000u, 0x00000000u},
    {kWm, 0, 0x00007838u, 0x00000FFFu, 0x00000121u},
    {kWm, 0, 0x0000783Cu, 0x0003FFFFu, 0x000115F2u},
    {kWm, 0, 0x0000783Cu, 0x3FFC0000u, 0x00000000u},
    {kWm, 0, 0x00007840u, 0x00000FFFu, 0x00000121u},
    {kWm, 0, 0x00007844u, 0x0003FFFFu, 0x000115F2u},
    {kWm, 0, 0x00007844u, 0x3FFC0000u, 0x00000000u},
    {kWm, 0, 0x00007848u, 0x00000FFFu, 0x00000121u},
    {kWm, 0, 0x0000784Cu, 0x0003FFFFu, 0x000115F2u},
    {kWm, 0, 0x0000784Cu, 0x3FFC0000u, 0x00000000u},
    {kWm, 0, 0x00007850u, 0x00000FFFu, 0x00000121u},
    {kWm, 0, 0x00007854u, 0x0003FFFFu, 0x000115F2u},
    {kWm, 0, 0x00007854u, 0x3FFC0000u, 0x00000000u},
    {kWm, 0, 0x00007858u, 0x00000FFFu, 0x00000121u},
    {kWm, 0, 0x0000785Cu, 0x0003FFFFu, 0x000115F2u},
    {kWm, 0, 0x0000785Cu, 0x3FFC0000u, 0x00000000u},
    {kWm, 0, 0x00007860u, 0x00000FFFu, 0x00000121u},
    {kWm, 0, 0x00007828u, 0x003FF000u, 0x00000000u},
    {kWm, 0, 0x00007828u, 0x7FC00000u, 0x00000000u},
    {kWm, 0, 0x00007830u, 0x003FF000u, 0x00000000u},
    {kWm, 0, 0x00007830u, 0x7FC00000u, 0x00000000u},
    {kWm, 0, 0x00007838u, 0x003FF000u, 0x00000000u},
    {kWm, 0, 0x00007838u, 0x7FC00000u, 0x00000000u},
    {kWm, 0, 0x00007840u, 0x003FF000u, 0x00000000u},
    {kWm, 0, 0x00007840u, 0x7FC00000u, 0x00000000u},
    {kWm, 0, 0x00007848u, 0x003FF000u, 0x00000000u},
    {kWm, 0, 0x00007848u, 0x7FC00000u, 0x00000000u},
    {kWm, 0, 0x00007850u, 0x003FF000u, 0x00000000u},
    {kWm, 0, 0x00007850u, 0x7FC00000u, 0x00000000u},
    {kWm, 0, 0x00007858u, 0x003FF000u, 0x00000000u},
    {kWm, 0, 0x00007858u, 0x7FC00000u, 0x00000000u},
    {kWm, 0, 0x00007860u, 0x003FF000u, 0x00000000u},
    {kWm, 0, 0x00007860u, 0x7FC00000u, 0x00000000u},
    {kWm, 0, 0x00007860u, 0x80000000u, 0x00000000u},
    {kWm, 0, 0x00007864u, 0x000003FFu, 0x000001FFu},
    {kWm, 0, 0x00007864u, 0x000FFC00u, 0x00000200u},
    {kWm, 0, 0x00007864u, 0x03F00000u, 0x00000000u},
    {kWm, 0, 0x00007864u, 0x04000000u, 0x00000000u},
    {kWm, 0, 0x00007898u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x0000789Cu, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x000078A0u, 0x000000FFu, 0x000000FDu},
    {kWm, 0, 0x000078A0u, 0x0000FF00u, 0x000000E5u},
    {kWm, 0, 0x000078A0u, 0x00FF0000u, 0x000000CDu},
    {kWm, 0, 0x000078A0u, 0xFF000000u, 0x000000B5u},
    {kWm, 0, 0x000078A4u, 0x000000FFu, 0x00000016u},
    {kWm, 0, 0x000078A4u, 0x0001FF00u, 0x00000000u},
    {kWm, 0, 0x000078A4u, 0x03FE0000u, 0x00000000u},
    {kWm, 0, 0x000078A8u, 0x000001FFu, 0x00000000u},
    {kWm, 0, 0x000078A8u, 0x0003FE00u, 0x00000000u},
    {kWm, 0, 0x000078A8u, 0x07FC0000u, 0x00000000u},
    {kWm, 0, 0x000078ACu, 0x000001FFu, 0x00000000u},
    {kWm, 0, 0x000078ACu, 0x0003FE00u, 0x00000000u},
    {kWm, 0, 0x000078ACu, 0x07FC0000u, 0x00000000u},
    {kWm, 0, 0x000078B0u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x000078B4u, 0x0000001Fu, 0x00000000u},
    {kWm, 0, 0x000078B4u, 0x00000020u, 0x00000000u},
    {kWm, 0, 0x000078B4u, 0x000001C0u, 0x00000000u},
    {kWm, 0, 0x000078B4u, 0x00000200u, 0x00000000u},
    {kWm, 0, 0x000078B4u, 0x0000F000u, 0x00000002u},
    {kWm, 0, 0x000078B4u, 0x00FF0000u, 0x00000000u},
    {kWm, 0, 0x000078B4u, 0x7F000000u, 0x0000000Au},
    {kWm, 0, 0x000078B8u, 0x0000007Fu, 0x00000028u},
    {kWm, 0, 0x000078B8u, 0x00007F00u, 0x00000076u},
    {kWm, 0, 0x000078B8u, 0x007F0000u, 0x00000000u},
    {kWm, 0, 0x000078B8u, 0x7F000000u, 0x00000000u},
    {kWm, 0, 0x000078BCu, 0x000000FFu, 0x0000007Fu},
    {kWm, 0, 0x000078BCu, 0x0000FF00u, 0x00000080u},
    {kWm, 0, 0x000078BCu, 0x00030000u, 0x00000003u},
    {kWm, 0, 0x000078BCu, 0x000C0000u, 0x00000001u},
    {kWm, 0, 0x000078BCu, 0x00300000u, 0x00000002u},
    {kWm, 0, 0x000078BCu, 0x00C00000u, 0x00000002u},
    {kWm, 0, 0x000078BCu, 0x07000000u, 0x00000007u},
    {kWm, 0, 0x000078C0u, 0x00FE0000u, 0x0000003Fu},
    {kWm, 0, 0x000078C0u, 0xFF000000u, 0x00000000u},
    {kWm, 0, 0x000078C4u, 0x0003FFFFu, 0x0003FFFFu},
    {kWm, 0, 0x000078C4u, 0x3FFC0000u, 0x00000000u},
    {kWm, 0, 0x000078C4u, 0xC0000000u, 0x00000000u},
    {kWm, 0, 0x000078C8u, 0x00FFFFFFu, 0x00000000u},
    {kWm, 0, 0x000078C8u, 0xF0000000u, 0x00000000u},
    {kWm, 0, 0x000078CCu, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x000078D0u, 0x00001FFFu, 0x00000101u},
    {kWm, 0, 0x000078D0u, 0x0001E000u, 0x00000004u},
    {kWm, 0, 0x000078D0u, 0x03FE0000u, 0x00000100u},
    {kWm, 0, 0x000078D0u, 0x04000000u, 0x00000000u},
    {kWm, 0, 0x000078D4u, 0x000000FFu, 0x00000000u},
    {kWm, 0, 0x000078D4u, 0x0003FE00u, 0x000000FFu},
    {kWm, 0, 0x000078D4u, 0x07FC0000u, 0x00000100u},
    {kWm, 0, 0x000078D8u, 0x000001FFu, 0x0000016Cu},
    {kWm, 0, 0x000078D8u, 0x0003FE00u, 0x0000005Cu},
    {kWm, 0, 0x000078D8u, 0x000C0000u, 0x00000002u},
    {kWm, 0, 0x000078D8u, 0xFFF00000u, 0x00000800u},
    {kWm, 0, 0x000078DCu, 0x000000FFu, 0x0000007Fu},
    {kWm, 0, 0x000078DCu, 0x0000FF00u, 0x00000080u},
    {kWm, 0, 0x000078DCu, 0x00010000u, 0x00000000u},
    {kWm, 0, 0x000078DCu, 0x3FF00000u, 0x00000000u},
    {kWm, 0, 0x000078DCu, 0x80000000u, 0x00000001u},
    {kWm, 0, 0x000078F0u, 0x000001FFu, 0x000001FFu},
    {kWm, 0, 0x000078F0u, 0x0003FE00u, 0x00000000u},
    {kWm, 0, 0x000078F4u, 0x000003FFu, 0x00000000u},
    {kWm, 0, 0x000078F4u, 0x000FFC00u, 0x00000000u},
    {kWm, 0, 0x000078F4u, 0x000003FFu, 0x00000000u},
    {kWm, 0, 0x000078F4u, 0x000FFC00u, 0x00000000u},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_tssi_txpwr_ctrl_bb_defs_b = {
    "rtw8852a_tssi_txpwr_ctrl_bb_defs_b", kDefs_rtw8852a_tssi_txpwr_ctrl_bb_defs_b, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_tssi_txpwr_ctrl_bb_defs_b))};

// rtw8852a_rfk_table.c:382-385 rtw8852a_tssi_txpwr_ctrl_bb_defs_2g (2 defs: WM=2)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_tssi_txpwr_ctrl_bb_defs_2g[] = {
    {kWm, 0, 0x000058D8u, 0x000001FFu, 0x0000013Cu},
    {kWm, 0, 0x000078D8u, 0x000001FFu, 0x0000013Cu},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_tssi_txpwr_ctrl_bb_defs_2g = {
    "rtw8852a_tssi_txpwr_ctrl_bb_defs_2g", kDefs_rtw8852a_tssi_txpwr_ctrl_bb_defs_2g, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_tssi_txpwr_ctrl_bb_defs_2g))};

// rtw8852a_rfk_table.c:389-392 rtw8852a_tssi_txpwr_ctrl_bb_defs_5g (2 defs: WM=2)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_tssi_txpwr_ctrl_bb_defs_5g[] = {
    {kWm, 0, 0x000058D8u, 0x000001FFu, 0x0000016Cu},
    {kWm, 0, 0x000078D8u, 0x000001FFu, 0x0000016Cu},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_tssi_txpwr_ctrl_bb_defs_5g = {
    "rtw8852a_tssi_txpwr_ctrl_bb_defs_5g", kDefs_rtw8852a_tssi_txpwr_ctrl_bb_defs_5g, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_tssi_txpwr_ctrl_bb_defs_5g))};

// rtw8852a_rfk_table.c:396-399 rtw8852a_tssi_txpwr_ctrl_bb_he_tb_defs_a (2 defs: WM=2)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_tssi_txpwr_ctrl_bb_he_tb_defs_a[] = {
    {kWm, 0, 0x000058A0u, 0xFFFFFFFFu, 0x000000FCu},
    {kWm, 0, 0x000058E4u, 0x0000007Fu, 0x00000020u},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_tssi_txpwr_ctrl_bb_he_tb_defs_a = {
    "rtw8852a_tssi_txpwr_ctrl_bb_he_tb_defs_a", kDefs_rtw8852a_tssi_txpwr_ctrl_bb_he_tb_defs_a, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_tssi_txpwr_ctrl_bb_he_tb_defs_a))};

// rtw8852a_rfk_table.c:403-406 rtw8852a_tssi_txpwr_ctrl_bb_he_tb_defs_b (2 defs: WM=2)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_tssi_txpwr_ctrl_bb_he_tb_defs_b[] = {
    {kWm, 0, 0x000078A0u, 0xFFFFFFFFu, 0x000000FCu},
    {kWm, 0, 0x000078E4u, 0x0000007Fu, 0x00000020u},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_tssi_txpwr_ctrl_bb_he_tb_defs_b = {
    "rtw8852a_tssi_txpwr_ctrl_bb_he_tb_defs_b", kDefs_rtw8852a_tssi_txpwr_ctrl_bb_he_tb_defs_b, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_tssi_txpwr_ctrl_bb_he_tb_defs_b))};

// rtw8852a_rfk_table.c:410-418 rtw8852a_tssi_dck_defs_a (7 defs: WM=7)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_tssi_dck_defs_a[] = {
    {kWm, 0, 0x0000580Cu, 0x0FFF0000u, 0x00000000u},
    {kWm, 0, 0x00005814u, 0x00001000u, 0x00000001u},
    {kWm, 0, 0x00005814u, 0x00002000u, 0x00000001u},
    {kWm, 0, 0x00005814u, 0x00004000u, 0x00000001u},
    {kWm, 0, 0x00005814u, 0x00038000u, 0x00000005u},
    {kWm, 0, 0x00005814u, 0x003C0000u, 0x00000003u},
    {kWm, 0, 0x00005814u, 0x18000000u, 0x00000000u},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_tssi_dck_defs_a = {
    "rtw8852a_tssi_dck_defs_a", kDefs_rtw8852a_tssi_dck_defs_a, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_tssi_dck_defs_a))};

// rtw8852a_rfk_table.c:422-430 rtw8852a_tssi_dck_defs_b (7 defs: WM=7)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_tssi_dck_defs_b[] = {
    {kWm, 0, 0x0000780Cu, 0x0FFF0000u, 0x00000000u},
    {kWm, 0, 0x00007814u, 0x00001000u, 0x00000001u},
    {kWm, 0, 0x00007814u, 0x00002000u, 0x00000001u},
    {kWm, 0, 0x00007814u, 0x00004000u, 0x00000001u},
    {kWm, 0, 0x00007814u, 0x00038000u, 0x00000005u},
    {kWm, 0, 0x00007814u, 0x003C0000u, 0x00000003u},
    {kWm, 0, 0x00007814u, 0x18000000u, 0x00000000u},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_tssi_dck_defs_b = {
    "rtw8852a_tssi_dck_defs_b", kDefs_rtw8852a_tssi_dck_defs_b, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_tssi_dck_defs_b))};

// rtw8852a_rfk_table.c:434-486 rtw8852a_tssi_dac_gain_tbl_defs_a (51 defs: WM=51)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_tssi_dac_gain_tbl_defs_a[] = {
    {kWm, 0, 0x000058B0u, 0x00000FFFu, 0x00000000u},
    {kWm, 0, 0x000058B0u, 0x00000800u, 0x00000001u},
    {kWm, 0, 0x00005A00u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00005A04u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00005A08u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00005A0Cu, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00005A10u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00005A14u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00005A18u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00005A1Cu, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00005A20u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00005A24u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00005A28u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00005A2Cu, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00005A30u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00005A34u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00005A38u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00005A3Cu, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00005A40u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00005A44u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00005A48u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00005A4Cu, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00005A50u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00005A54u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00005A58u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00005A5Cu, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00005A60u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00005A64u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00005A68u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00005A6Cu, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00005A70u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00005A74u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00005A78u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00005A7Cu, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00005A80u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00005A84u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00005A88u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00005A8Cu, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00005A90u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00005A94u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00005A98u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00005A9Cu, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00005AA0u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00005AA4u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00005AA8u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00005AACu, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00005AB0u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00005AB4u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00005AB8u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00005ABCu, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00005AC0u, 0xFFFFFFFFu, 0x00000000u},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_tssi_dac_gain_tbl_defs_a = {
    "rtw8852a_tssi_dac_gain_tbl_defs_a", kDefs_rtw8852a_tssi_dac_gain_tbl_defs_a, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_tssi_dac_gain_tbl_defs_a))};

// rtw8852a_rfk_table.c:490-542 rtw8852a_tssi_dac_gain_tbl_defs_b (51 defs: WM=51)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_tssi_dac_gain_tbl_defs_b[] = {
    {kWm, 0, 0x000078B0u, 0x00000FFFu, 0x00000000u},
    {kWm, 0, 0x000078B0u, 0x00000800u, 0x00000001u},
    {kWm, 0, 0x00007A00u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00007A04u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00007A08u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00007A0Cu, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00007A10u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00007A14u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00007A18u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00007A1Cu, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00007A20u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00007A24u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00007A28u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00007A2Cu, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00007A30u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00007A34u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00007A38u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00007A3Cu, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00007A40u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00007A44u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00007A48u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00007A4Cu, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00007A50u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00007A54u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00007A58u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00007A5Cu, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00007A60u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00007A64u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00007A68u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00007A6Cu, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00007A70u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00007A74u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00007A78u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00007A7Cu, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00007A80u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00007A84u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00007A88u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00007A8Cu, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00007A90u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00007A94u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00007A98u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00007A9Cu, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00007AA0u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00007AA4u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00007AA8u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00007AACu, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00007AB0u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00007AB4u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00007AB8u, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00007ABCu, 0xFFFFFFFFu, 0x00000000u},
    {kWm, 0, 0x00007AC0u, 0xFFFFFFFFu, 0x00000000u},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_tssi_dac_gain_tbl_defs_b = {
    "rtw8852a_tssi_dac_gain_tbl_defs_b", kDefs_rtw8852a_tssi_dac_gain_tbl_defs_b, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_tssi_dac_gain_tbl_defs_b))};

// rtw8852a_rfk_table.c:546-569 rtw8852a_tssi_slope_cal_org_defs_a (22 defs: WM=22)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_tssi_slope_cal_org_defs_a[] = {
    {kWm, 0, 0x0000581Cu, 0x00100000u, 0x00000000u},
    {kWm, 0, 0x000058CCu, 0x00001000u, 0x00000001u},
    {kWm, 0, 0x000058CCu, 0x00000007u, 0x00000000u},
    {kWm, 0, 0x000058CCu, 0x00000038u, 0x00000001u},
    {kWm, 0, 0x000058CCu, 0x000001C0u, 0x00000002u},
    {kWm, 0, 0x000058CCu, 0x00000E00u, 0x00000003u},
    {kWm, 0, 0x00005828u, 0x7FC00000u, 0x00000040u},
    {kWm, 0, 0x00005898u, 0x000000FFu, 0x00000040u},
    {kWm, 0, 0x00005830u, 0x7FC00000u, 0x00000040u},
    {kWm, 0, 0x00005898u, 0x0000FF00u, 0x00000040u},
    {kWm, 0, 0x00005838u, 0x7FC00000u, 0x00000040u},
    {kWm, 0, 0x00005898u, 0x00FF0000u, 0x00000040u},
    {kWm, 0, 0x00005840u, 0x7FC00000u, 0x00000040u},
    {kWm, 0, 0x00005898u, 0xFF000000u, 0x00000040u},
    {kWm, 0, 0x00005848u, 0x7FC00000u, 0x00000040u},
    {kWm, 0, 0x0000589Cu, 0x000000FFu, 0x00000040u},
    {kWm, 0, 0x00005850u, 0x7FC00000u, 0x00000040u},
    {kWm, 0, 0x0000589Cu, 0x0000FF00u, 0x00000040u},
    {kWm, 0, 0x00005858u, 0x7FC00000u, 0x00000040u},
    {kWm, 0, 0x0000589Cu, 0x00FF0000u, 0x00000040u},
    {kWm, 0, 0x00005860u, 0x7FC00000u, 0x00000040u},
    {kWm, 0, 0x0000589Cu, 0xFF000000u, 0x00000040u},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_tssi_slope_cal_org_defs_a = {
    "rtw8852a_tssi_slope_cal_org_defs_a", kDefs_rtw8852a_tssi_slope_cal_org_defs_a, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_tssi_slope_cal_org_defs_a))};

// rtw8852a_rfk_table.c:573-596 rtw8852a_tssi_slope_cal_org_defs_b (22 defs: WM=22)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_tssi_slope_cal_org_defs_b[] = {
    {kWm, 0, 0x0000781Cu, 0x00100000u, 0x00000000u},
    {kWm, 0, 0x000078CCu, 0x00001000u, 0x00000001u},
    {kWm, 0, 0x000078CCu, 0x00000007u, 0x00000000u},
    {kWm, 0, 0x000078CCu, 0x00000038u, 0x00000001u},
    {kWm, 0, 0x000078CCu, 0x000001C0u, 0x00000002u},
    {kWm, 0, 0x000078CCu, 0x00000E00u, 0x00000003u},
    {kWm, 0, 0x00007828u, 0x7FC00000u, 0x00000040u},
    {kWm, 0, 0x00007898u, 0x000000FFu, 0x00000040u},
    {kWm, 0, 0x00007830u, 0x7FC00000u, 0x00000040u},
    {kWm, 0, 0x00007898u, 0x0000FF00u, 0x00000040u},
    {kWm, 0, 0x00007838u, 0x7FC00000u, 0x00000040u},
    {kWm, 0, 0x00007898u, 0x00FF0000u, 0x00000040u},
    {kWm, 0, 0x00007840u, 0x7FC00000u, 0x00000040u},
    {kWm, 0, 0x00007898u, 0xFF000000u, 0x00000040u},
    {kWm, 0, 0x00007848u, 0x7FC00000u, 0x00000040u},
    {kWm, 0, 0x0000789Cu, 0x000000FFu, 0x00000040u},
    {kWm, 0, 0x00007850u, 0x7FC00000u, 0x00000040u},
    {kWm, 0, 0x0000789Cu, 0x0000FF00u, 0x00000040u},
    {kWm, 0, 0x00007878u, 0x7FC00000u, 0x00000040u},
    {kWm, 0, 0x0000789Cu, 0x00FF0000u, 0x00000040u},
    {kWm, 0, 0x00007860u, 0x7FC00000u, 0x00000040u},
    {kWm, 0, 0x0000789Cu, 0xFF000000u, 0x00000040u},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_tssi_slope_cal_org_defs_b = {
    "rtw8852a_tssi_slope_cal_org_defs_b", kDefs_rtw8852a_tssi_slope_cal_org_defs_b, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_tssi_slope_cal_org_defs_b))};

// rtw8852a_rfk_table.c:600-614 rtw8852a_tssi_rf_gap_tbl_defs_a (13 defs: WM=13)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_tssi_rf_gap_tbl_defs_a[] = {
    {kWm, 0, 0x00005814u, 0x000003FFu, 0x00000000u},
    {kWm, 0, 0x000058F4u, 0x000003FFu, 0x00000000u},
    {kWm, 0, 0x000058F4u, 0x000FFC00u, 0x00000000u},
    {kWm, 0, 0x000058F8u, 0x000003FFu, 0x00000000u},
    {kWm, 0, 0x000058F8u, 0x000FFC00u, 0x00000000u},
    {kWm, 0, 0x000058A4u, 0x0001FF00u, 0x00000000u},
    {kWm, 0, 0x000058A4u, 0x03FE0000u, 0x00000000u},
    {kWm, 0, 0x000058A8u, 0x000001FFu, 0x00000000u},
    {kWm, 0, 0x000058A8u, 0x0003FE00u, 0x00000000u},
    {kWm, 0, 0x000058A8u, 0x07FC0000u, 0x00000000u},
    {kWm, 0, 0x000058ACu, 0x000001FFu, 0x00000000u},
    {kWm, 0, 0x000058ACu, 0x0003FE00u, 0x00000000u},
    {kWm, 0, 0x000058ACu, 0x07FC0000u, 0x00000000u},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_tssi_rf_gap_tbl_defs_a = {
    "rtw8852a_tssi_rf_gap_tbl_defs_a", kDefs_rtw8852a_tssi_rf_gap_tbl_defs_a, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_tssi_rf_gap_tbl_defs_a))};

// rtw8852a_rfk_table.c:618-632 rtw8852a_tssi_rf_gap_tbl_defs_b (13 defs: WM=13)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_tssi_rf_gap_tbl_defs_b[] = {
    {kWm, 0, 0x00007814u, 0x000003FFu, 0x00000000u},
    {kWm, 0, 0x000078F4u, 0x000003FFu, 0x00000000u},
    {kWm, 0, 0x000078F4u, 0x000FFC00u, 0x00000000u},
    {kWm, 0, 0x000078F8u, 0x000003FFu, 0x00000000u},
    {kWm, 0, 0x000078F8u, 0x000FFC00u, 0x00000000u},
    {kWm, 0, 0x000078A4u, 0x0001FF00u, 0x00000000u},
    {kWm, 0, 0x000078A4u, 0x03FE0000u, 0x00000000u},
    {kWm, 0, 0x000078A8u, 0x000001FFu, 0x00000000u},
    {kWm, 0, 0x000078A8u, 0x0003FE00u, 0x00000000u},
    {kWm, 0, 0x000078A8u, 0x07FC0000u, 0x00000000u},
    {kWm, 0, 0x000078ACu, 0x000001FFu, 0x00000000u},
    {kWm, 0, 0x000078ACu, 0x0003FE00u, 0x00000000u},
    {kWm, 0, 0x000078ACu, 0x07FC0000u, 0x00000000u},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_tssi_rf_gap_tbl_defs_b = {
    "rtw8852a_tssi_rf_gap_tbl_defs_b", kDefs_rtw8852a_tssi_rf_gap_tbl_defs_b, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_tssi_rf_gap_tbl_defs_b))};

// rtw8852a_rfk_table.c:636-685 rtw8852a_tssi_slope_defs_a (48 defs: WM=48)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_tssi_slope_defs_a[] = {
    {kWm, 0, 0x00005820u, 0x80000000u, 0x00000000u},
    {kWm, 0, 0x00005818u, 0x10000000u, 0x00000000u},
    {kWm, 0, 0x00005814u, 0x00000800u, 0x00000001u},
    {kWm, 0, 0x0000581Cu, 0x20000000u, 0x00000001u},
    {kWm, 0, 0x00005820u, 0x0000F000u, 0x00000001u},
    {kWm, 0, 0x0000581Cu, 0x000003FFu, 0x00000280u},
    {kWm, 0, 0x0000581Cu, 0x000FFC00u, 0x00000200u},
    {kWm, 0, 0x000058B8u, 0x007F0000u, 0x00000000u},
    {kWm, 0, 0x000058B8u, 0x7F000000u, 0x00000000u},
    {kWm, 0, 0x000058B4u, 0x7F000000u, 0x0000000Au},
    {kWm, 0, 0x000058B8u, 0x0000007Fu, 0x00000028u},
    {kWm, 0, 0x000058B8u, 0x00007F00u, 0x00000076u},
    {kWm, 0, 0x00005810u, 0x20000000u, 0x00000000u},
    {kWm, 0, 0x00005814u, 0x20000000u, 0x00000001u},
    {kWm, 0, 0x0000580Cu, 0x10000000u, 0x00000001u},
    {kWm, 0, 0x0000580Cu, 0x40000000u, 0x00000001u},
    {kWm, 0, 0x00005838u, 0x003FF000u, 0x00000000u},
    {kWm, 0, 0x00005858u, 0x003FF000u, 0x00000000u},
    {kWm, 0, 0x00005834u, 0x0003FFFFu, 0x000115F2u},
    {kWm, 0, 0x00005834u, 0x3FFC0000u, 0x00000000u},
    {kWm, 0, 0x00005838u, 0x00000FFFu, 0x00000121u},
    {kWm, 0, 0x00005854u, 0x0003FFFFu, 0x000115F2u},
    {kWm, 0, 0x00005854u, 0x3FFC0000u, 0x00000000u},
    {kWm, 0, 0x00005858u, 0x00000FFFu, 0x00000121u},
    {kWm, 0, 0x00005824u, 0x0003FFFFu, 0x000115F2u},
    {kWm, 0, 0x00005824u, 0x3FFC0000u, 0x00000000u},
    {kWm, 0, 0x00005828u, 0x00000FFFu, 0x00000121u},
    {kWm, 0, 0x0000582Cu, 0x0003FFFFu, 0x000115F2u},
    {kWm, 0, 0x0000582Cu, 0x3FFC0000u, 0x00000000u},
    {kWm, 0, 0x00005830u, 0x00000FFFu, 0x00000121u},
    {kWm, 0, 0x0000583Cu, 0x0003FFFFu, 0x000115F2u},
    {kWm, 0, 0x0000583Cu, 0x3FFC0000u, 0x00000000u},
    {kWm, 0, 0x00005840u, 0x00000FFFu, 0x00000121u},
    {kWm, 0, 0x00005844u, 0x0003FFFFu, 0x000115F2u},
    {kWm, 0, 0x00005844u, 0x3FFC0000u, 0x00000000u},
    {kWm, 0, 0x00005848u, 0x00000FFFu, 0x00000121u},
    {kWm, 0, 0x0000584Cu, 0x0003FFFFu, 0x000115F2u},
    {kWm, 0, 0x0000584Cu, 0x3FFC0000u, 0x00000000u},
    {kWm, 0, 0x00005850u, 0x00000FFFu, 0x00000121u},
    {kWm, 0, 0x0000585Cu, 0x0003FFFFu, 0x000115F2u},
    {kWm, 0, 0x0000585Cu, 0x3FFC0000u, 0x00000000u},
    {kWm, 0, 0x00005860u, 0x00000FFFu, 0x00000121u},
    {kWm, 0, 0x00005828u, 0x003FF000u, 0x00000000u},
    {kWm, 0, 0x00005830u, 0x003FF000u, 0x00000000u},
    {kWm, 0, 0x00005840u, 0x003FF000u, 0x00000000u},
    {kWm, 0, 0x00005848u, 0x003FF000u, 0x00000000u},
    {kWm, 0, 0x00005850u, 0x003FF000u, 0x00000000u},
    {kWm, 0, 0x00005860u, 0x003FF000u, 0x00000000u},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_tssi_slope_defs_a = {
    "rtw8852a_tssi_slope_defs_a", kDefs_rtw8852a_tssi_slope_defs_a, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_tssi_slope_defs_a))};

// rtw8852a_rfk_table.c:689-738 rtw8852a_tssi_slope_defs_b (48 defs: WM=48)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_tssi_slope_defs_b[] = {
    {kWm, 0, 0x00007820u, 0x80000000u, 0x00000000u},
    {kWm, 0, 0x00007818u, 0x10000000u, 0x00000000u},
    {kWm, 0, 0x00007814u, 0x00000800u, 0x00000001u},
    {kWm, 0, 0x0000781Cu, 0x20000000u, 0x00000001u},
    {kWm, 0, 0x00007820u, 0x0000F000u, 0x00000001u},
    {kWm, 0, 0x0000781Cu, 0x000003FFu, 0x00000280u},
    {kWm, 0, 0x0000781Cu, 0x000FFC00u, 0x00000200u},
    {kWm, 0, 0x000078B8u, 0x007F0000u, 0x00000000u},
    {kWm, 0, 0x000078B8u, 0x7F000000u, 0x00000000u},
    {kWm, 0, 0x000078B4u, 0x7F000000u, 0x0000000Au},
    {kWm, 0, 0x000078B8u, 0x0000007Fu, 0x00000028u},
    {kWm, 0, 0x000078B8u, 0x00007F00u, 0x00000076u},
    {kWm, 0, 0x00007810u, 0x20000000u, 0x00000000u},
    {kWm, 0, 0x00007814u, 0x20000000u, 0x00000001u},
    {kWm, 0, 0x0000780Cu, 0x10000000u, 0x00000001u},
    {kWm, 0, 0x0000780Cu, 0x40000000u, 0x00000001u},
    {kWm, 0, 0x00007838u, 0x003FF000u, 0x00000000u},
    {kWm, 0, 0x00007858u, 0x003FF000u, 0x00000000u},
    {kWm, 0, 0x00007834u, 0x0003FFFFu, 0x000115F2u},
    {kWm, 0, 0x00007834u, 0x3FFC0000u, 0x00000000u},
    {kWm, 0, 0x00007838u, 0x00000FFFu, 0x00000121u},
    {kWm, 0, 0x00007854u, 0x0003FFFFu, 0x000115F2u},
    {kWm, 0, 0x00007854u, 0x3FFC0000u, 0x00000000u},
    {kWm, 0, 0x00007858u, 0x00000FFFu, 0x00000121u},
    {kWm, 0, 0x00007824u, 0x0003FFFFu, 0x000115F2u},
    {kWm, 0, 0x00007824u, 0x3FFC0000u, 0x00000000u},
    {kWm, 0, 0x00007828u, 0x00000FFFu, 0x00000121u},
    {kWm, 0, 0x0000782Cu, 0x0003FFFFu, 0x000115F2u},
    {kWm, 0, 0x0000782Cu, 0x3FFC0000u, 0x00000000u},
    {kWm, 0, 0x00007830u, 0x00000FFFu, 0x00000121u},
    {kWm, 0, 0x0000783Cu, 0x0003FFFFu, 0x000115F2u},
    {kWm, 0, 0x0000783Cu, 0x3FFC0000u, 0x00000000u},
    {kWm, 0, 0x00007840u, 0x00000FFFu, 0x00000121u},
    {kWm, 0, 0x00007844u, 0x0003FFFFu, 0x000115F2u},
    {kWm, 0, 0x00007844u, 0x3FFC0000u, 0x00000000u},
    {kWm, 0, 0x00007848u, 0x00000FFFu, 0x00000121u},
    {kWm, 0, 0x0000784Cu, 0x0003FFFFu, 0x000115F2u},
    {kWm, 0, 0x0000784Cu, 0x3FFC0000u, 0x00000000u},
    {kWm, 0, 0x00007850u, 0x00000FFFu, 0x00000121u},
    {kWm, 0, 0x0000785Cu, 0x0003FFFFu, 0x000115F2u},
    {kWm, 0, 0x0000785Cu, 0x3FFC0000u, 0x00000000u},
    {kWm, 0, 0x00007860u, 0x00000FFFu, 0x00000121u},
    {kWm, 0, 0x00007828u, 0x003FF000u, 0x00000000u},
    {kWm, 0, 0x00007830u, 0x003FF000u, 0x00000000u},
    {kWm, 0, 0x00007840u, 0x003FF000u, 0x00000000u},
    {kWm, 0, 0x00007848u, 0x003FF000u, 0x00000000u},
    {kWm, 0, 0x00007850u, 0x003FF000u, 0x00000000u},
    {kWm, 0, 0x00007860u, 0x003FF000u, 0x00000000u},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_tssi_slope_defs_b = {
    "rtw8852a_tssi_slope_defs_b", kDefs_rtw8852a_tssi_slope_defs_b, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_tssi_slope_defs_b))};

// rtw8852a_rfk_table.c:742-751 rtw8852a_tssi_track_defs_a (8 defs: WM=8)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_tssi_track_defs_a[] = {
    {kWm, 0, 0x00005820u, 0x80000000u, 0x00000000u},
    {kWm, 0, 0x00005818u, 0x18000000u, 0x00000000u},
    {kWm, 0, 0x00005814u, 0x00000800u, 0x00000000u},
    {kWm, 0, 0x0000581Cu, 0x20000000u, 0x00000001u},
    {kWm, 0, 0x00005864u, 0x000003FFu, 0x000001FFu},
    {kWm, 0, 0x00005864u, 0x000FFC00u, 0x00000200u},
    {kWm, 0, 0x00005820u, 0x00000FFFu, 0x00000080u},
    {kWm, 0, 0x00005814u, 0x01000000u, 0x00000000u},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_tssi_track_defs_a = {
    "rtw8852a_tssi_track_defs_a", kDefs_rtw8852a_tssi_track_defs_a, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_tssi_track_defs_a))};

// rtw8852a_rfk_table.c:755-764 rtw8852a_tssi_track_defs_b (8 defs: WM=8)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_tssi_track_defs_b[] = {
    {kWm, 0, 0x00007820u, 0x80000000u, 0x00000000u},
    {kWm, 0, 0x00007818u, 0x18000000u, 0x00000000u},
    {kWm, 0, 0x00007814u, 0x00000800u, 0x00000000u},
    {kWm, 0, 0x0000781Cu, 0x20000000u, 0x00000001u},
    {kWm, 0, 0x00007864u, 0x000003FFu, 0x000001FFu},
    {kWm, 0, 0x00007864u, 0x000FFC00u, 0x00000200u},
    {kWm, 0, 0x00007820u, 0x00000FFFu, 0x00000080u},
    {kWm, 0, 0x00007814u, 0x01000000u, 0x00000000u},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_tssi_track_defs_b = {
    "rtw8852a_tssi_track_defs_b", kDefs_rtw8852a_tssi_track_defs_b, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_tssi_track_defs_b))};

// rtw8852a_rfk_table.c:768-774 rtw8852a_tssi_txagc_ofst_mv_avg_defs_a (5 defs: WM=5)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_tssi_txagc_ofst_mv_avg_defs_a[] = {
    {kWm, 0, 0x000058E4u, 0x00004000u, 0x00000000u},
    {kWm, 0, 0x000058E4u, 0x00004000u, 0x00000001u},
    {kWm, 0, 0x000058E4u, 0x00004000u, 0x00000000u},
    {kWm, 0, 0x000058E4u, 0x00008000u, 0x00000000u},
    {kWm, 0, 0x000058E4u, 0x000F0000u, 0x00000000u},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_tssi_txagc_ofst_mv_avg_defs_a = {
    "rtw8852a_tssi_txagc_ofst_mv_avg_defs_a", kDefs_rtw8852a_tssi_txagc_ofst_mv_avg_defs_a, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_tssi_txagc_ofst_mv_avg_defs_a))};

// rtw8852a_rfk_table.c:778-784 rtw8852a_tssi_txagc_ofst_mv_avg_defs_b (5 defs: WM=5)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_tssi_txagc_ofst_mv_avg_defs_b[] = {
    {kWm, 0, 0x000078E4u, 0x00004000u, 0x00000000u},
    {kWm, 0, 0x000078E4u, 0x00004000u, 0x00000001u},
    {kWm, 0, 0x000078E4u, 0x00004000u, 0x00000000u},
    {kWm, 0, 0x000078E4u, 0x00008000u, 0x00000000u},
    {kWm, 0, 0x000078E4u, 0x000F0000u, 0x00000000u},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_tssi_txagc_ofst_mv_avg_defs_b = {
    "rtw8852a_tssi_txagc_ofst_mv_avg_defs_b", kDefs_rtw8852a_tssi_txagc_ofst_mv_avg_defs_b, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_tssi_txagc_ofst_mv_avg_defs_b))};

// rtw8852a_rfk_table.c:788-802 rtw8852a_tssi_pak_defs_a_2g (13 defs: WM=13)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_tssi_pak_defs_a_2g[] = {
    {kWm, 0, 0x00005814u, 0x000003FFu, 0x00000000u},
    {kWm, 0, 0x000058F4u, 0x000003FFu, 0x00000000u},
    {kWm, 0, 0x000058F4u, 0x000FFC00u, 0x00000000u},
    {kWm, 0, 0x000058F8u, 0x000003FFu, 0x00000000u},
    {kWm, 0, 0x000058F8u, 0x000FFC00u, 0x00000000u},
    {kWm, 0, 0x000058A4u, 0x0001FF00u, 0x00000000u},
    {kWm, 0, 0x000058A4u, 0x03FE0000u, 0x000001D0u},
    {kWm, 0, 0x000058A8u, 0x000001FFu, 0x00000000u},
    {kWm, 0, 0x000058A8u, 0x0003FE00u, 0x000001E8u},
    {kWm, 0, 0x000058A8u, 0x07FC0000u, 0x00000000u},
    {kWm, 0, 0x000058ACu, 0x000001FFu, 0x0000000Bu},
    {kWm, 0, 0x000058ACu, 0x0003FE00u, 0x00000000u},
    {kWm, 0, 0x000058ACu, 0x07FC0000u, 0x00000088u},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_tssi_pak_defs_a_2g = {
    "rtw8852a_tssi_pak_defs_a_2g", kDefs_rtw8852a_tssi_pak_defs_a_2g, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_tssi_pak_defs_a_2g))};

// rtw8852a_rfk_table.c:806-820 rtw8852a_tssi_pak_defs_a_5g_1 (13 defs: WM=13)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_tssi_pak_defs_a_5g_1[] = {
    {kWm, 0, 0x00005814u, 0x000003FFu, 0x00000000u},
    {kWm, 0, 0x000058F4u, 0x000003FFu, 0x00000000u},
    {kWm, 0, 0x000058F4u, 0x000FFC00u, 0x00000000u},
    {kWm, 0, 0x000058F8u, 0x000003FFu, 0x00000000u},
    {kWm, 0, 0x000058F8u, 0x000FFC00u, 0x00000000u},
    {kWm, 0, 0x000058A4u, 0x0001FF00u, 0x00000000u},
    {kWm, 0, 0x000058A4u, 0x03FE0000u, 0x000001D7u},
    {kWm, 0, 0x000058A8u, 0x000001FFu, 0x00000000u},
    {kWm, 0, 0x000058A8u, 0x0003FE00u, 0x000001FBu},
    {kWm, 0, 0x000058A8u, 0x07FC0000u, 0x00000000u},
    {kWm, 0, 0x000058ACu, 0x000001FFu, 0x00000000u},
    {kWm, 0, 0x000058ACu, 0x0003FE00u, 0x00000005u},
    {kWm, 0, 0x000058ACu, 0x07FC0000u, 0x0000007Cu},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_tssi_pak_defs_a_5g_1 = {
    "rtw8852a_tssi_pak_defs_a_5g_1", kDefs_rtw8852a_tssi_pak_defs_a_5g_1, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_tssi_pak_defs_a_5g_1))};

// rtw8852a_rfk_table.c:824-838 rtw8852a_tssi_pak_defs_a_5g_3 (13 defs: WM=13)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_tssi_pak_defs_a_5g_3[] = {
    {kWm, 0, 0x00005814u, 0x000003FFu, 0x00000000u},
    {kWm, 0, 0x000058F4u, 0x000003FFu, 0x00000000u},
    {kWm, 0, 0x000058F4u, 0x000FFC00u, 0x00000000u},
    {kWm, 0, 0x000058F8u, 0x000003FFu, 0x00000000u},
    {kWm, 0, 0x000058F8u, 0x000FFC00u, 0x00000000u},
    {kWm, 0, 0x000058A4u, 0x0001FF00u, 0x00000000u},
    {kWm, 0, 0x000058A4u, 0x03FE0000u, 0x000001D8u},
    {kWm, 0, 0x000058A8u, 0x000001FFu, 0x00000000u},
    {kWm, 0, 0x000058A8u, 0x0003FE00u, 0x000001FCu},
    {kWm, 0, 0x000058A8u, 0x07FC0000u, 0x00000000u},
    {kWm, 0, 0x000058ACu, 0x000001FFu, 0x00000000u},
    {kWm, 0, 0x000058ACu, 0x0003FE00u, 0x00000006u},
    {kWm, 0, 0x000058ACu, 0x07FC0000u, 0x00000078u},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_tssi_pak_defs_a_5g_3 = {
    "rtw8852a_tssi_pak_defs_a_5g_3", kDefs_rtw8852a_tssi_pak_defs_a_5g_3, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_tssi_pak_defs_a_5g_3))};

// rtw8852a_rfk_table.c:842-856 rtw8852a_tssi_pak_defs_a_5g_4 (13 defs: WM=13)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_tssi_pak_defs_a_5g_4[] = {
    {kWm, 0, 0x00005814u, 0x000003FFu, 0x00000000u},
    {kWm, 0, 0x000058F4u, 0x000003FFu, 0x00000000u},
    {kWm, 0, 0x000058F4u, 0x000FFC00u, 0x00000000u},
    {kWm, 0, 0x000058F8u, 0x000003FFu, 0x00000000u},
    {kWm, 0, 0x000058F8u, 0x000FFC00u, 0x00000000u},
    {kWm, 0, 0x000058A4u, 0x0001FF00u, 0x00000000u},
    {kWm, 0, 0x000058A4u, 0x03FE0000u, 0x000001E5u},
    {kWm, 0, 0x000058A8u, 0x000001FFu, 0x00000000u},
    {kWm, 0, 0x000058A8u, 0x0003FE00u, 0x0000000Au},
    {kWm, 0, 0x000058A8u, 0x07FC0000u, 0x00000000u},
    {kWm, 0, 0x000058ACu, 0x000001FFu, 0x00000000u},
    {kWm, 0, 0x000058ACu, 0x0003FE00u, 0x00000011u},
    {kWm, 0, 0x000058ACu, 0x07FC0000u, 0x00000075u},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_tssi_pak_defs_a_5g_4 = {
    "rtw8852a_tssi_pak_defs_a_5g_4", kDefs_rtw8852a_tssi_pak_defs_a_5g_4, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_tssi_pak_defs_a_5g_4))};

// rtw8852a_rfk_table.c:860-874 rtw8852a_tssi_pak_defs_b_2g (13 defs: WM=13)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_tssi_pak_defs_b_2g[] = {
    {kWm, 0, 0x00007814u, 0x000003FFu, 0x00000000u},
    {kWm, 0, 0x000078F4u, 0x000003FFu, 0x00000000u},
    {kWm, 0, 0x000078F4u, 0x000FFC00u, 0x00000000u},
    {kWm, 0, 0x000078F8u, 0x000003FFu, 0x00000000u},
    {kWm, 0, 0x000078F8u, 0x000FFC00u, 0x00000000u},
    {kWm, 0, 0x000078A4u, 0x0001FF00u, 0x00000000u},
    {kWm, 0, 0x000078A4u, 0x03FE0000u, 0x000001CCu},
    {kWm, 0, 0x000078A8u, 0x000001FFu, 0x00000000u},
    {kWm, 0, 0x000078A8u, 0x0003FE00u, 0x000001E2u},
    {kWm, 0, 0x000078A8u, 0x07FC0000u, 0x00000000u},
    {kWm, 0, 0x000078ACu, 0x000001FFu, 0x00000005u},
    {kWm, 0, 0x000078ACu, 0x0003FE00u, 0x00000000u},
    {kWm, 0, 0x000078ACu, 0x07FC0000u, 0x00000089u},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_tssi_pak_defs_b_2g = {
    "rtw8852a_tssi_pak_defs_b_2g", kDefs_rtw8852a_tssi_pak_defs_b_2g, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_tssi_pak_defs_b_2g))};

// rtw8852a_rfk_table.c:878-892 rtw8852a_tssi_pak_defs_b_5g_1 (13 defs: WM=13)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_tssi_pak_defs_b_5g_1[] = {
    {kWm, 0, 0x00007814u, 0x000003FFu, 0x00000000u},
    {kWm, 0, 0x000078F4u, 0x000003FFu, 0x00000000u},
    {kWm, 0, 0x000078F4u, 0x000FFC00u, 0x00000000u},
    {kWm, 0, 0x000078F8u, 0x000003FFu, 0x00000000u},
    {kWm, 0, 0x000078F8u, 0x000FFC00u, 0x00000000u},
    {kWm, 0, 0x000078A4u, 0x0001FF00u, 0x00000000u},
    {kWm, 0, 0x000078A4u, 0x03FE0000u, 0x000001D5u},
    {kWm, 0, 0x000078A8u, 0x000001FFu, 0x00000000u},
    {kWm, 0, 0x000078A8u, 0x0003FE00u, 0x000001FCu},
    {kWm, 0, 0x000078A8u, 0x07FC0000u, 0x00000000u},
    {kWm, 0, 0x000078ACu, 0x000001FFu, 0x00000000u},
    {kWm, 0, 0x000078ACu, 0x0003FE00u, 0x00000005u},
    {kWm, 0, 0x000078ACu, 0x07FC0000u, 0x00000079u},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_tssi_pak_defs_b_5g_1 = {
    "rtw8852a_tssi_pak_defs_b_5g_1", kDefs_rtw8852a_tssi_pak_defs_b_5g_1, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_tssi_pak_defs_b_5g_1))};

// rtw8852a_rfk_table.c:896-910 rtw8852a_tssi_pak_defs_b_5g_3 (13 defs: WM=13)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_tssi_pak_defs_b_5g_3[] = {
    {kWm, 0, 0x00007814u, 0x000003FFu, 0x00000000u},
    {kWm, 0, 0x000078F4u, 0x000003FFu, 0x00000000u},
    {kWm, 0, 0x000078F4u, 0x000FFC00u, 0x00000000u},
    {kWm, 0, 0x000078F8u, 0x000003FFu, 0x00000000u},
    {kWm, 0, 0x000078F8u, 0x000FFC00u, 0x00000000u},
    {kWm, 0, 0x000078A4u, 0x0001FF00u, 0x00000000u},
    {kWm, 0, 0x000078A4u, 0x03FE0000u, 0x000001DCu},
    {kWm, 0, 0x000078A8u, 0x000001FFu, 0x00000000u},
    {kWm, 0, 0x000078A8u, 0x0003FE00u, 0x00000002u},
    {kWm, 0, 0x000078A8u, 0x07FC0000u, 0x00000000u},
    {kWm, 0, 0x000078ACu, 0x000001FFu, 0x00000000u},
    {kWm, 0, 0x000078ACu, 0x0003FE00u, 0x0000000Bu},
    {kWm, 0, 0x000078ACu, 0x07FC0000u, 0x00000076u},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_tssi_pak_defs_b_5g_3 = {
    "rtw8852a_tssi_pak_defs_b_5g_3", kDefs_rtw8852a_tssi_pak_defs_b_5g_3, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_tssi_pak_defs_b_5g_3))};

// rtw8852a_rfk_table.c:914-928 rtw8852a_tssi_pak_defs_b_5g_4 (13 defs: WM=13)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_tssi_pak_defs_b_5g_4[] = {
    {kWm, 0, 0x00007814u, 0x000003FFu, 0x00000000u},
    {kWm, 0, 0x000078F4u, 0x000003FFu, 0x00000000u},
    {kWm, 0, 0x000078F4u, 0x000FFC00u, 0x00000000u},
    {kWm, 0, 0x000078F8u, 0x000003FFu, 0x00000000u},
    {kWm, 0, 0x000078F8u, 0x000FFC00u, 0x00000000u},
    {kWm, 0, 0x000078A4u, 0x0001FF00u, 0x00000000u},
    {kWm, 0, 0x000078A4u, 0x03FE0000u, 0x000001F0u},
    {kWm, 0, 0x000078A8u, 0x000001FFu, 0x00000000u},
    {kWm, 0, 0x000078A8u, 0x0003FE00u, 0x00000016u},
    {kWm, 0, 0x000078A8u, 0x07FC0000u, 0x00000000u},
    {kWm, 0, 0x000078ACu, 0x000001FFu, 0x00000000u},
    {kWm, 0, 0x000078ACu, 0x0003FE00u, 0x0000001Fu},
    {kWm, 0, 0x000078ACu, 0x07FC0000u, 0x00000072u},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_tssi_pak_defs_b_5g_4 = {
    "rtw8852a_tssi_pak_defs_b_5g_4", kDefs_rtw8852a_tssi_pak_defs_b_5g_4, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_tssi_pak_defs_b_5g_4))};

// rtw8852a_rfk_table.c:932-940 rtw8852a_tssi_enable_defs_a (7 defs: WM=6 WRF=1)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_tssi_enable_defs_a[] = {
    {kWrf, 0, 0x00000055u, 0x00000080u, 0x00000001u},
    {kWm, 0, 0x00005818u, 0x000000FFu, 0x000000C0u},
    {kWm, 0, 0x00005818u, 0x10000000u, 0x00000000u},
    {kWm, 0, 0x00005818u, 0x10000000u, 0x00000001u},
    {kWm, 0, 0x00005820u, 0x80000000u, 0x00000000u},
    {kWm, 0, 0x00005820u, 0x80000000u, 0x00000001u},
    {kWm, 0, 0x00005818u, 0x18000000u, 0x00000003u},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_tssi_enable_defs_a = {
    "rtw8852a_tssi_enable_defs_a", kDefs_rtw8852a_tssi_enable_defs_a, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_tssi_enable_defs_a))};

// rtw8852a_rfk_table.c:944-952 rtw8852a_tssi_enable_defs_b (7 defs: WM=6 WRF=1)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_tssi_enable_defs_b[] = {
    {kWrf, 1, 0x00000055u, 0x00000080u, 0x00000001u},
    {kWm, 0, 0x00007818u, 0x000000FFu, 0x000000C0u},
    {kWm, 0, 0x00007818u, 0x10000000u, 0x00000000u},
    {kWm, 0, 0x00007818u, 0x10000000u, 0x00000001u},
    {kWm, 0, 0x00007820u, 0x80000000u, 0x00000000u},
    {kWm, 0, 0x00007820u, 0x80000000u, 0x00000001u},
    {kWm, 0, 0x00007818u, 0x18000000u, 0x00000003u},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_tssi_enable_defs_b = {
    "rtw8852a_tssi_enable_defs_b", kDefs_rtw8852a_tssi_enable_defs_b, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_tssi_enable_defs_b))};

// rtw8852a_rfk_table.c:956-961 rtw8852a_tssi_disable_defs (4 defs: WM=4)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_tssi_disable_defs[] = {
    {kWm, 0, 0x00005820u, 0x80000000u, 0x00000000u},
    {kWm, 0, 0x00005818u, 0x18000000u, 0x00000001u},
    {kWm, 0, 0x00007820u, 0x80000000u, 0x00000000u},
    {kWm, 0, 0x00007818u, 0x18000000u, 0x00000001u},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_tssi_disable_defs = {
    "rtw8852a_tssi_disable_defs", kDefs_rtw8852a_tssi_disable_defs, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_tssi_disable_defs))};

// rtw8852a_rfk_table.c:965-972 rtw8852a_tssi_enable_defs_ab (6 defs: WM=6)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_tssi_enable_defs_ab[] = {
    {kWm, 0, 0x00005820u, 0x80000000u, 0x00000000u},
    {kWm, 0, 0x00005820u, 0x80000000u, 0x00000001u},
    {kWm, 0, 0x00005818u, 0x18000000u, 0x00000003u},
    {kWm, 0, 0x00007820u, 0x80000000u, 0x00000000u},
    {kWm, 0, 0x00007820u, 0x80000000u, 0x00000001u},
    {kWm, 0, 0x00007818u, 0x18000000u, 0x00000003u},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_tssi_enable_defs_ab = {
    "rtw8852a_tssi_enable_defs_ab", kDefs_rtw8852a_tssi_enable_defs_ab, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_tssi_enable_defs_ab))};

// rtw8852a_rfk_table.c:976-985 rtw8852a_tssi_tracking_defs (8 defs: WM=8)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_tssi_tracking_defs[] = {
    {kWm, 0, 0x00005800u, 0x10000000u, 0x00000000u},
    {kWm, 0, 0x000058F0u, 0x00080000u, 0x00000000u},
    {kWm, 0, 0x00005804u, 0xF8000000u, 0x00000000u},
    {kWm, 0, 0x000058F0u, 0xFFF00000u, 0x00000400u},
    {kWm, 0, 0x00007800u, 0x10000000u, 0x00000000u},
    {kWm, 0, 0x000078F0u, 0x00080000u, 0x00000000u},
    {kWm, 0, 0x00007804u, 0xF8000000u, 0x00000000u},
    {kWm, 0, 0x000078F0u, 0xFFF00000u, 0x00000400u},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_tssi_tracking_defs = {
    "rtw8852a_tssi_tracking_defs", kDefs_rtw8852a_tssi_tracking_defs, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_tssi_tracking_defs))};

// rtw8852a_rfk_table.c:989-998 rtw8852a_rfk_afe_init_defs (8 defs: WS=4 WC=4)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_rfk_afe_init_defs[] = {
    {kWc, 0, 0x000012ECu, 0x00008000u, 0},
    {kWs, 0, 0x000012ECu, 0x00008000u, 0},
    {kWc, 0, 0x00005E00u, 0x00000001u, 0},
    {kWs, 0, 0x00005E00u, 0x00000001u, 0},
    {kWc, 0, 0x000032ECu, 0x00008000u, 0},
    {kWs, 0, 0x000032ECu, 0x00008000u, 0},
    {kWc, 0, 0x00007E00u, 0x00000001u, 0},
    {kWs, 0, 0x00007E00u, 0x00000001u, 0},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_rfk_afe_init_defs = {
    "rtw8852a_rfk_afe_init_defs", kDefs_rtw8852a_rfk_afe_init_defs, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_rfk_afe_init_defs))};

// rtw8852a_rfk_table.c:1002-1009 rtw8852a_rfk_dack_reload_defs_a (6 defs: WS=4 WC=2)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_rfk_dack_reload_defs_a[] = {
    {kWs, 0, 0x00005E00u, 0x00000008u, 0},
    {kWs, 0, 0x00005E50u, 0x00000008u, 0},
    {kWs, 0, 0x00005E10u, 0x80000000u, 0},
    {kWs, 0, 0x00005E60u, 0x80000000u, 0},
    {kWc, 0, 0x00005E00u, 0x00000008u, 0},
    {kWc, 0, 0x00005E50u, 0x00000008u, 0},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_rfk_dack_reload_defs_a = {
    "rtw8852a_rfk_dack_reload_defs_a", kDefs_rtw8852a_rfk_dack_reload_defs_a, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_rfk_dack_reload_defs_a))};

// rtw8852a_rfk_table.c:1013-1020 rtw8852a_rfk_dack_reload_defs_b (6 defs: WS=4 WC=2)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_rfk_dack_reload_defs_b[] = {
    {kWs, 0, 0x00007E00u, 0x00000008u, 0},
    {kWs, 0, 0x00007E50u, 0x00000008u, 0},
    {kWs, 0, 0x00007E10u, 0x80000000u, 0},
    {kWs, 0, 0x00007E60u, 0x80000000u, 0},
    {kWc, 0, 0x00007E00u, 0x00000008u, 0},
    {kWc, 0, 0x00007E50u, 0x00000008u, 0},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_rfk_dack_reload_defs_b = {
    "rtw8852a_rfk_dack_reload_defs_b", kDefs_rtw8852a_rfk_dack_reload_defs_b, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_rfk_dack_reload_defs_b))};

// rtw8852a_rfk_table.c:1024-1031 rtw8852a_rfk_check_addc_defs_a (6 defs: WM=3 WS=1 WC=2)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_rfk_check_addc_defs_a[] = {
    {kWc, 0, 0x000020F4u, 0x01000000u, 0},
    {kWs, 0, 0x000020F8u, 0x80000000u, 0},
    {kWm, 0, 0x000020F0u, 0x00FF0000u, 0x00000001u},
    {kWm, 0, 0x000020F0u, 0x00000F00u, 0x00000002u},
    {kWc, 0, 0x000020F0u, 0x0000000Fu, 0},
    {kWm, 0, 0x000020F0u, 0x000000C0u, 0x00000002u},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_rfk_check_addc_defs_a = {
    "rtw8852a_rfk_check_addc_defs_a", kDefs_rtw8852a_rfk_check_addc_defs_a, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_rfk_check_addc_defs_a))};

// rtw8852a_rfk_table.c:1035-1042 rtw8852a_rfk_check_addc_defs_b (6 defs: WM=3 WS=1 WC=2)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_rfk_check_addc_defs_b[] = {
    {kWc, 0, 0x000020F4u, 0x01000000u, 0},
    {kWs, 0, 0x000020F8u, 0x80000000u, 0},
    {kWm, 0, 0x000020F0u, 0x00FF0000u, 0x00000001u},
    {kWm, 0, 0x000020F0u, 0x00000F00u, 0x00000002u},
    {kWc, 0, 0x000020F0u, 0x0000000Fu, 0},
    {kWm, 0, 0x000020F0u, 0x000000C0u, 0x00000003u},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_rfk_check_addc_defs_b = {
    "rtw8852a_rfk_check_addc_defs_b", kDefs_rtw8852a_rfk_check_addc_defs_b, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_rfk_check_addc_defs_b))};

// rtw8852a_rfk_table.c:1046-1057 rtw8852a_rfk_addck_reset_defs_a (10 defs: WM=1 WS=4 WC=5)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_rfk_addck_reset_defs_a[] = {
    {kWc, 0, 0x000012D8u, 0x00000030u, 0},
    {kWc, 0, 0x000032D8u, 0x00000030u, 0},
    {kWs, 0, 0x000012B8u, 0x40000000u, 0},
    {kWc, 0, 0x0000032Cu, 0x40000000u, 0},
    {kWc, 0, 0x0000032Cu, 0x00400000u, 0},
    {kWs, 0, 0x0000032Cu, 0x00400000u, 0},
    {kWs, 0, 0x0000030Cu, 0x0F000000u, 0},
    {kWc, 0, 0x0000032Cu, 0x00010000u, 0},
    {kWs, 0, 0x000012DCu, 0x00000002u, 0},
    {kWm, 0, 0x0000030Cu, 0x0F000000u, 0x00000003u},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_rfk_addck_reset_defs_a = {
    "rtw8852a_rfk_addck_reset_defs_a", kDefs_rtw8852a_rfk_addck_reset_defs_a, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_rfk_addck_reset_defs_a))};

// rtw8852a_rfk_table.c:1061-1067 rtw8852a_rfk_addck_trigger_defs_a (5 defs: WM=1 WS=2 WC=1 DELAY=1)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_rfk_addck_trigger_defs_a[] = {
    {kWs, 0, 0x000012D8u, 0x000000C0u, 0},
    {kWs, 0, 0x000012D8u, 0x00000800u, 0},
    {kWc, 0, 0x000012D8u, 0x00000800u, 0},
    {kDelay, 0, 0, 0, 1},
    {kWm, 0, 0x000012D8u, 0x00000300u, 0x00000001u},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_rfk_addck_trigger_defs_a = {
    "rtw8852a_rfk_addck_trigger_defs_a", kDefs_rtw8852a_rfk_addck_trigger_defs_a, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_rfk_addck_trigger_defs_a))};

// rtw8852a_rfk_table.c:1071-1077 rtw8852a_rfk_addck_restore_defs_a (5 defs: WM=1 WS=2 WC=2)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_rfk_addck_restore_defs_a[] = {
    {kWc, 0, 0x000012DCu, 0x00000002u, 0},
    {kWs, 0, 0x0000032Cu, 0x00010000u, 0},
    {kWm, 0, 0x0000030Cu, 0x0F000000u, 0x0000000Cu},
    {kWs, 0, 0x0000032Cu, 0x40000000u, 0},
    {kWc, 0, 0x000012B8u, 0x40000000u, 0},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_rfk_addck_restore_defs_a = {
    "rtw8852a_rfk_addck_restore_defs_a", kDefs_rtw8852a_rfk_addck_restore_defs_a, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_rfk_addck_restore_defs_a))};

// rtw8852a_rfk_table.c:1081-1090 rtw8852a_rfk_addck_reset_defs_b (8 defs: WM=1 WS=4 WC=3)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_rfk_addck_reset_defs_b[] = {
    {kWs, 0, 0x000032B8u, 0x40000000u, 0},
    {kWc, 0, 0x0000032Cu, 0x40000000u, 0},
    {kWc, 0, 0x0000032Cu, 0x00400000u, 0},
    {kWs, 0, 0x0000032Cu, 0x00400000u, 0},
    {kWs, 0, 0x0000030Cu, 0x0F000000u, 0},
    {kWc, 0, 0x0000032Cu, 0x00010000u, 0},
    {kWs, 0, 0x000032DCu, 0x00000002u, 0},
    {kWm, 0, 0x0000030Cu, 0x0F000000u, 0x00000003u},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_rfk_addck_reset_defs_b = {
    "rtw8852a_rfk_addck_reset_defs_b", kDefs_rtw8852a_rfk_addck_reset_defs_b, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_rfk_addck_reset_defs_b))};

// rtw8852a_rfk_table.c:1094-1100 rtw8852a_rfk_addck_trigger_defs_b (5 defs: WM=1 WS=2 WC=1 DELAY=1)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_rfk_addck_trigger_defs_b[] = {
    {kWs, 0, 0x000032D8u, 0x000000C0u, 0},
    {kWs, 0, 0x000032D8u, 0x00000800u, 0},
    {kWc, 0, 0x000032D8u, 0x00000800u, 0},
    {kDelay, 0, 0, 0, 1},
    {kWm, 0, 0x000032D8u, 0x00000300u, 0x00000001u},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_rfk_addck_trigger_defs_b = {
    "rtw8852a_rfk_addck_trigger_defs_b", kDefs_rtw8852a_rfk_addck_trigger_defs_b, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_rfk_addck_trigger_defs_b))};

// rtw8852a_rfk_table.c:1104-1110 rtw8852a_rfk_addck_restore_defs_b (5 defs: WM=1 WS=2 WC=2)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_rfk_addck_restore_defs_b[] = {
    {kWc, 0, 0x000032DCu, 0x00000002u, 0},
    {kWs, 0, 0x0000032Cu, 0x00010000u, 0},
    {kWm, 0, 0x0000030Cu, 0x0F000000u, 0x0000000Cu},
    {kWs, 0, 0x0000032Cu, 0x40000000u, 0},
    {kWc, 0, 0x000032B8u, 0x40000000u, 0},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_rfk_addck_restore_defs_b = {
    "rtw8852a_rfk_addck_restore_defs_b", kDefs_rtw8852a_rfk_addck_restore_defs_b, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_rfk_addck_restore_defs_b))};

// rtw8852a_rfk_table.c:1114-1122 rtw8852a_rfk_check_dadc_defs_f_a (7 defs: WM=1 WS=3 WC=2 WRF=1)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_rfk_check_dadc_defs_f_a[] = {
    {kWc, 0, 0x0000032Cu, 0x40000000u, 0},
    {kWs, 0, 0x0000030Cu, 0x0F000000u, 0},
    {kWm, 0, 0x0000030Cu, 0x0F000000u, 0x00000003u},
    {kWc, 0, 0x0000032Cu, 0x00010000u, 0},
    {kWs, 0, 0x000012DCu, 0x00000001u, 0},
    {kWs, 0, 0x000012E8u, 0x00000004u, 0},
    {kWrf, 0, 0x0000008Fu, 0x00002000u, 0x00000001u},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_rfk_check_dadc_defs_f_a = {
    "rtw8852a_rfk_check_dadc_defs_f_a", kDefs_rtw8852a_rfk_check_dadc_defs_f_a, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_rfk_check_dadc_defs_f_a))};

// rtw8852a_rfk_table.c:1126-1134 rtw8852a_rfk_check_dadc_defs_f_b (7 defs: WM=1 WS=3 WC=2 WRF=1)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_rfk_check_dadc_defs_f_b[] = {
    {kWc, 0, 0x0000032Cu, 0x40000000u, 0},
    {kWs, 0, 0x0000030Cu, 0x0F000000u, 0},
    {kWm, 0, 0x0000030Cu, 0x0F000000u, 0x00000003u},
    {kWc, 0, 0x0000032Cu, 0x00010000u, 0},
    {kWs, 0, 0x000032DCu, 0x00000001u, 0},
    {kWs, 0, 0x000032E8u, 0x00000004u, 0},
    {kWrf, 1, 0x0000008Fu, 0x00002000u, 0x00000001u},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_rfk_check_dadc_defs_f_b = {
    "rtw8852a_rfk_check_dadc_defs_f_b", kDefs_rtw8852a_rfk_check_dadc_defs_f_b, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_rfk_check_dadc_defs_f_b))};

// rtw8852a_rfk_table.c:1138-1143 rtw8852a_rfk_check_dadc_defs_r_a (4 defs: WM=1 WC=2 WRF=1)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_rfk_check_dadc_defs_r_a[] = {
    {kWc, 0, 0x000012DCu, 0x00000001u, 0},
    {kWc, 0, 0x000012E8u, 0x00000004u, 0},
    {kWrf, 0, 0x0000008Fu, 0x00002000u, 0x00000000u},
    {kWm, 0, 0x0000032Cu, 0x00010000u, 0x00000001u},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_rfk_check_dadc_defs_r_a = {
    "rtw8852a_rfk_check_dadc_defs_r_a", kDefs_rtw8852a_rfk_check_dadc_defs_r_a, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_rfk_check_dadc_defs_r_a))};

// rtw8852a_rfk_table.c:1147-1152 rtw8852a_rfk_check_dadc_defs_r_b (4 defs: WM=1 WC=2 WRF=1)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_rfk_check_dadc_defs_r_b[] = {
    {kWc, 0, 0x000032DCu, 0x00000001u, 0},
    {kWc, 0, 0x000032E8u, 0x00000004u, 0},
    {kWrf, 1, 0x0000008Fu, 0x00002000u, 0x00000000u},
    {kWm, 0, 0x0000032Cu, 0x00010000u, 0x00000001u},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_rfk_check_dadc_defs_r_b = {
    "rtw8852a_rfk_check_dadc_defs_r_b", kDefs_rtw8852a_rfk_check_dadc_defs_r_b, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_rfk_check_dadc_defs_r_b))};

// rtw8852a_rfk_table.c:1156-1177 rtw8852a_rfk_dack_defs_f_a (20 defs: WM=3 WS=9 WC=7 DELAY=1)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_rfk_dack_defs_f_a[] = {
    {kWs, 0, 0x00005E00u, 0x00000008u, 0},
    {kWc, 0, 0x00005E10u, 0x80000000u, 0},
    {kWs, 0, 0x00005E50u, 0x00000008u, 0},
    {kWc, 0, 0x00005E60u, 0x80000000u, 0},
    {kWs, 0, 0x000012A0u, 0x00008000u, 0},
    {kWm, 0, 0x000012A0u, 0x00007000u, 0x00000003u},
    {kWs, 0, 0x000012B8u, 0x40000000u, 0},
    {kWs, 0, 0x0000030Cu, 0x10000000u, 0},
    {kWc, 0, 0x0000032Cu, 0x80000000u, 0},
    {kWs, 0, 0x000012E0u, 0x00010000u, 0},
    {kWs, 0, 0x000012E4u, 0x0C000000u, 0},
    {kWm, 0, 0x00005E00u, 0x03FF0000u, 0x00000030u},
    {kWm, 0, 0x00005E50u, 0x03FF0000u, 0x00000030u},
    {kWc, 0, 0x00005E00u, 0x0C000000u, 0},
    {kWc, 0, 0x00005E50u, 0x0C000000u, 0},
    {kWc, 0, 0x00005E0Cu, 0x00000008u, 0},
    {kWc, 0, 0x00005E5Cu, 0x00000008u, 0},
    {kWs, 0, 0x00005E0Cu, 0x00000001u, 0},
    {kWs, 0, 0x00005E5Cu, 0x00000001u, 0},
    {kDelay, 0, 0, 0, 1},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_rfk_dack_defs_f_a = {
    "rtw8852a_rfk_dack_defs_f_a", kDefs_rtw8852a_rfk_dack_defs_f_a, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_rfk_dack_defs_f_a))};

// rtw8852a_rfk_table.c:1181-1186 rtw8852a_rfk_dack_defs_m_a (4 defs: WS=2 WC=1 DELAY=1)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_rfk_dack_defs_m_a[] = {
    {kWc, 0, 0x000012E4u, 0x0C000000u, 0},
    {kWs, 0, 0x00005E0Cu, 0x00000008u, 0},
    {kWs, 0, 0x00005E5Cu, 0x00000008u, 0},
    {kDelay, 0, 0, 0, 1},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_rfk_dack_defs_m_a = {
    "rtw8852a_rfk_dack_defs_m_a", kDefs_rtw8852a_rfk_dack_defs_m_a, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_rfk_dack_defs_m_a))};

// rtw8852a_rfk_table.c:1190-1196 rtw8852a_rfk_dack_defs_r_a (5 defs: WS=1 WC=4)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_rfk_dack_defs_r_a[] = {
    {kWc, 0, 0x00005E0Cu, 0x00000001u, 0},
    {kWc, 0, 0x00005E5Cu, 0x00000001u, 0},
    {kWc, 0, 0x000012E0u, 0x00010000u, 0},
    {kWc, 0, 0x000012A0u, 0x00008000u, 0},
    {kWs, 0, 0x000012A0u, 0x00007000u, 0},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_rfk_dack_defs_r_a = {
    "rtw8852a_rfk_dack_defs_r_a", kDefs_rtw8852a_rfk_dack_defs_r_a, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_rfk_dack_defs_r_a))};

// rtw8852a_rfk_table.c:1200-1221 rtw8852a_rfk_dack_defs_f_b (20 defs: WM=3 WS=9 WC=7 DELAY=1)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_rfk_dack_defs_f_b[] = {
    {kWs, 0, 0x00007E00u, 0x00000008u, 0},
    {kWc, 0, 0x00007E10u, 0x80000000u, 0},
    {kWs, 0, 0x00007E50u, 0x00000008u, 0},
    {kWc, 0, 0x00007E60u, 0x80000000u, 0},
    {kWs, 0, 0x000032A0u, 0x00008000u, 0},
    {kWm, 0, 0x000032A0u, 0x00007000u, 0x00000003u},
    {kWs, 0, 0x000032B8u, 0x40000000u, 0},
    {kWs, 0, 0x0000030Cu, 0x10000000u, 0},
    {kWc, 0, 0x0000032Cu, 0x80000000u, 0},
    {kWs, 0, 0x000032E0u, 0x00010000u, 0},
    {kWs, 0, 0x000032E4u, 0x0C000000u, 0},
    {kWm, 0, 0x00007E00u, 0x03FF0000u, 0x00000030u},
    {kWm, 0, 0x00007E50u, 0x03FF0000u, 0x00000030u},
    {kWc, 0, 0x00007E00u, 0x0C000000u, 0},
    {kWc, 0, 0x00007E50u, 0x0C000000u, 0},
    {kWc, 0, 0x00007E0Cu, 0x00000008u, 0},
    {kWc, 0, 0x00007E5Cu, 0x00000008u, 0},
    {kWs, 0, 0x00007E0Cu, 0x00000001u, 0},
    {kWs, 0, 0x00007E5Cu, 0x00000001u, 0},
    {kDelay, 0, 0, 0, 1},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_rfk_dack_defs_f_b = {
    "rtw8852a_rfk_dack_defs_f_b", kDefs_rtw8852a_rfk_dack_defs_f_b, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_rfk_dack_defs_f_b))};

// rtw8852a_rfk_table.c:1225-1230 rtw8852a_rfk_dack_defs_m_b (4 defs: WM=2 WC=1 DELAY=1)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_rfk_dack_defs_m_b[] = {
    {kWc, 0, 0x000032E4u, 0x0C000000u, 0},
    {kWm, 0, 0x00007E0Cu, 0x00000008u, 0x00000001u},
    {kWm, 0, 0x00007E5Cu, 0x00000008u, 0x00000001u},
    {kDelay, 0, 0, 0, 1},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_rfk_dack_defs_m_b = {
    "rtw8852a_rfk_dack_defs_m_b", kDefs_rtw8852a_rfk_dack_defs_m_b, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_rfk_dack_defs_m_b))};

// rtw8852a_rfk_table.c:1234-1240 rtw8852a_rfk_dack_defs_r_b (5 defs: WS=1 WC=4)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_rfk_dack_defs_r_b[] = {
    {kWc, 0, 0x00007E0Cu, 0x00000001u, 0},
    {kWc, 0, 0x00007E5Cu, 0x00000001u, 0},
    {kWc, 0, 0x000032E0u, 0x00010000u, 0},
    {kWc, 0, 0x000032A0u, 0x00008000u, 0},
    {kWs, 0, 0x000032A0u, 0x00007000u, 0},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_rfk_dack_defs_r_b = {
    "rtw8852a_rfk_dack_defs_r_b", kDefs_rtw8852a_rfk_dack_defs_r_b, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_rfk_dack_defs_r_b))};

// rtw8852a_rfk_table.c:1244-1260 rtw8852a_rfk_dpk_bb_afe_sf_defs_a (15 defs: WM=3 WS=12)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_rfk_dpk_bb_afe_sf_defs_a[] = {
    {kWm, 0, 0x000020FCu, 0xFFFF0000u, 0x00000101u},
    {kWs, 0, 0x000012B8u, 0x40000000u, 0},
    {kWm, 0, 0x0000030Cu, 0xFF000000u, 0x00000013u},
    {kWm, 0, 0x0000032Cu, 0xFFFF0000u, 0x00000041u},
    {kWs, 0, 0x000012B8u, 0x10000000u, 0},
    {kWs, 0, 0x000058C8u, 0x01000000u, 0},
    {kWs, 0, 0x00005864u, 0xC0000000u, 0},
    {kWs, 0, 0x00002008u, 0x01FFFFFFu, 0},
    {kWs, 0, 0x00000C1Cu, 0x00000004u, 0},
    {kWs, 0, 0x00000700u, 0x08000000u, 0},
    {kWs, 0, 0x00000C70u, 0x000003FFu, 0},
    {kWs, 0, 0x00000C60u, 0x00000003u, 0},
    {kWs, 0, 0x00000C6Cu, 0x00000001u, 0},
    {kWs, 0, 0x000058ACu, 0x08000000u, 0},
    {kWs, 0, 0x00000C3Cu, 0x00000200u, 0},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_rfk_dpk_bb_afe_sf_defs_a = {
    "rtw8852a_rfk_dpk_bb_afe_sf_defs_a", kDefs_rtw8852a_rfk_dpk_bb_afe_sf_defs_a, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_rfk_dpk_bb_afe_sf_defs_a))};

// rtw8852a_rfk_table.c:1264-1274 rtw8852a_rfk_dpk_bb_afe_sr_defs_a (9 defs: WM=4 WS=5)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_rfk_dpk_bb_afe_sr_defs_a[] = {
    {kWs, 0, 0x00004490u, 0x80000000u, 0},
    {kWs, 0, 0x000012A0u, 0x00007000u, 0},
    {kWs, 0, 0x000012A0u, 0x00008000u, 0},
    {kWm, 0, 0x000012A0u, 0x00070000u, 0x00000003u},
    {kWs, 0, 0x000012A0u, 0x00080000u, 0},
    {kWs, 0, 0x00000700u, 0x01000000u, 0},
    {kWm, 0, 0x00000700u, 0x06000000u, 0x00000002u},
    {kWm, 0, 0x000020FCu, 0xFFFF0000u, 0x00001111u},
    {kWm, 0, 0x000058F0u, 0x00080000u, 0x00000000u},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_rfk_dpk_bb_afe_sr_defs_a = {
    "rtw8852a_rfk_dpk_bb_afe_sr_defs_a", kDefs_rtw8852a_rfk_dpk_bb_afe_sr_defs_a, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_rfk_dpk_bb_afe_sr_defs_a))};

// rtw8852a_rfk_table.c:1278-1294 rtw8852a_rfk_dpk_bb_afe_sf_defs_b (15 defs: WM=3 WS=12)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_rfk_dpk_bb_afe_sf_defs_b[] = {
    {kWm, 0, 0x000020FCu, 0xFFFF0000u, 0x00000202u},
    {kWs, 0, 0x000032B8u, 0x40000000u, 0},
    {kWm, 0, 0x0000030Cu, 0xFF000000u, 0x00000013u},
    {kWm, 0, 0x0000032Cu, 0xFFFF0000u, 0x00000041u},
    {kWs, 0, 0x000032B8u, 0x10000000u, 0},
    {kWs, 0, 0x000078C8u, 0x01000000u, 0},
    {kWs, 0, 0x00007864u, 0xC0000000u, 0},
    {kWs, 0, 0x00002008u, 0x01FFFFFFu, 0},
    {kWs, 0, 0x00002C1Cu, 0x00000004u, 0},
    {kWs, 0, 0x00002700u, 0x08000000u, 0},
    {kWs, 0, 0x00000C70u, 0x000003FFu, 0},
    {kWs, 0, 0x00000C60u, 0x00000003u, 0},
    {kWs, 0, 0x00000C6Cu, 0x00000001u, 0},
    {kWs, 0, 0x000078ACu, 0x08000000u, 0},
    {kWs, 0, 0x00002C3Cu, 0x00000200u, 0},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_rfk_dpk_bb_afe_sf_defs_b = {
    "rtw8852a_rfk_dpk_bb_afe_sf_defs_b", kDefs_rtw8852a_rfk_dpk_bb_afe_sf_defs_b, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_rfk_dpk_bb_afe_sf_defs_b))};

// rtw8852a_rfk_table.c:1298-1308 rtw8852a_rfk_dpk_bb_afe_sr_defs_b (9 defs: WM=4 WS=5)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_rfk_dpk_bb_afe_sr_defs_b[] = {
    {kWs, 0, 0x00006490u, 0x80000000u, 0},
    {kWs, 0, 0x000032A0u, 0x00007000u, 0},
    {kWs, 0, 0x000032A0u, 0x00008000u, 0},
    {kWm, 0, 0x000032A0u, 0x00070000u, 0x00000003u},
    {kWs, 0, 0x000032A0u, 0x00080000u, 0},
    {kWs, 0, 0x00002700u, 0x01000000u, 0},
    {kWm, 0, 0x00002700u, 0x06000000u, 0x00000002u},
    {kWm, 0, 0x000020FCu, 0xFFFF0000u, 0x00002222u},
    {kWm, 0, 0x000078F0u, 0x00080000u, 0x00000000u},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_rfk_dpk_bb_afe_sr_defs_b = {
    "rtw8852a_rfk_dpk_bb_afe_sr_defs_b", kDefs_rtw8852a_rfk_dpk_bb_afe_sr_defs_b, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_rfk_dpk_bb_afe_sr_defs_b))};

// rtw8852a_rfk_table.c:1312-1345 rtw8852a_rfk_dpk_bb_afe_s_defs_ab (32 defs: WM=9 WS=23)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_rfk_dpk_bb_afe_s_defs_ab[] = {
    {kWm, 0, 0x000020FCu, 0xFFFF0000u, 0x00000303u},
    {kWs, 0, 0x000012B8u, 0x40000000u, 0},
    {kWs, 0, 0x000032B8u, 0x40000000u, 0},
    {kWm, 0, 0x0000030Cu, 0xFF000000u, 0x00000013u},
    {kWm, 0, 0x0000032Cu, 0xFFFF0000u, 0x00000041u},
    {kWs, 0, 0x000012B8u, 0x10000000u, 0},
    {kWs, 0, 0x000058C8u, 0x01000000u, 0},
    {kWs, 0, 0x000078C8u, 0x01000000u, 0},
    {kWs, 0, 0x00005864u, 0xC0000000u, 0},
    {kWs, 0, 0x00007864u, 0xC0000000u, 0},
    {kWs, 0, 0x00002008u, 0x01FFFFFFu, 0},
    {kWs, 0, 0x00000C1Cu, 0x00000004u, 0},
    {kWs, 0, 0x00000700u, 0x08000000u, 0},
    {kWs, 0, 0x00000C70u, 0x000003FFu, 0},
    {kWs, 0, 0x00000C60u, 0x00000003u, 0},
    {kWs, 0, 0x00000C6Cu, 0x00000001u, 0},
    {kWs, 0, 0x000058ACu, 0x08000000u, 0},
    {kWs, 0, 0x000078ACu, 0x08000000u, 0},
    {kWs, 0, 0x00000C3Cu, 0x00000200u, 0},
    {kWs, 0, 0x00002344u, 0x80000000u, 0},
    {kWs, 0, 0x00004490u, 0x80000000u, 0},
    {kWs, 0, 0x000012A0u, 0x00007000u, 0},
    {kWs, 0, 0x000012A0u, 0x00008000u, 0},
    {kWm, 0, 0x000012A0u, 0x00070000u, 0x00000003u},
    {kWs, 0, 0x000012A0u, 0x00080000u, 0},
    {kWm, 0, 0x000032A0u, 0x00070000u, 0x00000003u},
    {kWs, 0, 0x000032A0u, 0x00080000u, 0},
    {kWs, 0, 0x00000700u, 0x01000000u, 0},
    {kWm, 0, 0x00000700u, 0x06000000u, 0x00000002u},
    {kWm, 0, 0x000020FCu, 0xFFFF0000u, 0x00003333u},
    {kWm, 0, 0x000058F0u, 0x00080000u, 0x00000000u},
    {kWm, 0, 0x000078F0u, 0x00080000u, 0x00000000u},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_rfk_dpk_bb_afe_s_defs_ab = {
    "rtw8852a_rfk_dpk_bb_afe_s_defs_ab", kDefs_rtw8852a_rfk_dpk_bb_afe_s_defs_ab, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_rfk_dpk_bb_afe_s_defs_ab))};

// rtw8852a_rfk_table.c:1349-1364 rtw8852a_rfk_dpk_bb_afe_r_defs_a (14 defs: WM=3 WC=11)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_rfk_dpk_bb_afe_r_defs_a[] = {
    {kWm, 0, 0x000020FCu, 0xFFFF0000u, 0x00000101u},
    {kWc, 0, 0x000012B8u, 0x40000000u, 0},
    {kWc, 0, 0x00005864u, 0xC0000000u, 0},
    {kWc, 0, 0x00002008u, 0x01FFFFFFu, 0},
    {kWc, 0, 0x00000C1Cu, 0x00000004u, 0},
    {kWc, 0, 0x00000700u, 0x08000000u, 0},
    {kWm, 0, 0x00000C70u, 0x0000001Fu, 0x00000003u},
    {kWm, 0, 0x00000C70u, 0x000003E0u, 0x00000003u},
    {kWc, 0, 0x000012A0u, 0x000FF000u, 0},
    {kWc, 0, 0x00000700u, 0x07000000u, 0},
    {kWc, 0, 0x00005864u, 0x20000000u, 0},
    {kWc, 0, 0x00000C3Cu, 0x00000200u, 0},
    {kWc, 0, 0x000020FCu, 0xFFFF0000u, 0},
    {kWc, 0, 0x000058C8u, 0x01000000u, 0},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_rfk_dpk_bb_afe_r_defs_a = {
    "rtw8852a_rfk_dpk_bb_afe_r_defs_a", kDefs_rtw8852a_rfk_dpk_bb_afe_r_defs_a, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_rfk_dpk_bb_afe_r_defs_a))};

// rtw8852a_rfk_table.c:1368-1383 rtw8852a_rfk_dpk_bb_afe_r_defs_b (14 defs: WM=3 WC=11)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_rfk_dpk_bb_afe_r_defs_b[] = {
    {kWm, 0, 0x000020FCu, 0xFFFF0000u, 0x00000202u},
    {kWc, 0, 0x000032B8u, 0x40000000u, 0},
    {kWc, 0, 0x00007864u, 0xC0000000u, 0},
    {kWc, 0, 0x00002008u, 0x01FFFFFFu, 0},
    {kWc, 0, 0x00002C1Cu, 0x00000004u, 0},
    {kWc, 0, 0x00002700u, 0x08000000u, 0},
    {kWm, 0, 0x00000C70u, 0x0000001Fu, 0x00000003u},
    {kWm, 0, 0x00000C70u, 0x000003E0u, 0x00000003u},
    {kWc, 0, 0x000032A0u, 0x000FF000u, 0},
    {kWc, 0, 0x00002700u, 0x07000000u, 0},
    {kWc, 0, 0x00007864u, 0x20000000u, 0},
    {kWc, 0, 0x00002C3Cu, 0x00000200u, 0},
    {kWc, 0, 0x000020FCu, 0xFFFF0000u, 0},
    {kWc, 0, 0x000078C8u, 0x01000000u, 0},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_rfk_dpk_bb_afe_r_defs_b = {
    "rtw8852a_rfk_dpk_bb_afe_r_defs_b", kDefs_rtw8852a_rfk_dpk_bb_afe_r_defs_b, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_rfk_dpk_bb_afe_r_defs_b))};

// rtw8852a_rfk_table.c:1387-1407 rtw8852a_rfk_dpk_bb_afe_r_defs_ab (19 defs: WM=3 WC=16)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_rfk_dpk_bb_afe_r_defs_ab[] = {
    {kWm, 0, 0x000020FCu, 0xFFFF0000u, 0x00000303u},
    {kWc, 0, 0x000012B8u, 0x40000000u, 0},
    {kWc, 0, 0x000032B8u, 0x40000000u, 0},
    {kWc, 0, 0x00005864u, 0xC0000000u, 0},
    {kWc, 0, 0x00007864u, 0xC0000000u, 0},
    {kWc, 0, 0x00002008u, 0x01FFFFFFu, 0},
    {kWc, 0, 0x00000C1Cu, 0x00000004u, 0},
    {kWc, 0, 0x00000700u, 0x08000000u, 0},
    {kWm, 0, 0x00000C70u, 0x0000001Fu, 0x00000003u},
    {kWm, 0, 0x00000C70u, 0x000003E0u, 0x00000003u},
    {kWc, 0, 0x000012A0u, 0x000FF000u, 0},
    {kWc, 0, 0x000032A0u, 0x000FF000u, 0},
    {kWc, 0, 0x00000700u, 0x07000000u, 0},
    {kWc, 0, 0x00005864u, 0x20000000u, 0},
    {kWc, 0, 0x00007864u, 0x20000000u, 0},
    {kWc, 0, 0x00000C3Cu, 0x00000200u, 0},
    {kWc, 0, 0x000020FCu, 0xFFFF0000u, 0},
    {kWc, 0, 0x000058C8u, 0x01000000u, 0},
    {kWc, 0, 0x000078C8u, 0x01000000u, 0},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_rfk_dpk_bb_afe_r_defs_ab = {
    "rtw8852a_rfk_dpk_bb_afe_r_defs_ab", kDefs_rtw8852a_rfk_dpk_bb_afe_r_defs_ab, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_rfk_dpk_bb_afe_r_defs_ab))};

// rtw8852a_rfk_table.c:1411-1419 rtw8852a_rfk_dpk_lbk_rxiqk_defs_f (7 defs: WM=4 WS=1 DELAY=2)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_rfk_dpk_lbk_rxiqk_defs_f[] = {
    {kWm, 0, 0x0000030Cu, 0xFF000000u, 0x0000000Fu},
    {kDelay, 0, 0, 0, 1},
    {kWm, 0, 0x0000030Cu, 0xFF000000u, 0x00000003u},
    {kWm, 0, 0x0000032Cu, 0xFFFF0000u, 0x0000A001u},
    {kDelay, 0, 0, 0, 1},
    {kWm, 0, 0x0000032Cu, 0xFFFF0000u, 0x0000A041u},
    {kWs, 0, 0x00008074u, 0x80000000u, 0},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_rfk_dpk_lbk_rxiqk_defs_f = {
    "rtw8852a_rfk_dpk_lbk_rxiqk_defs_f", kDefs_rtw8852a_rfk_dpk_lbk_rxiqk_defs_f, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_rfk_dpk_lbk_rxiqk_defs_f))};

// rtw8852a_rfk_table.c:1423-1433 rtw8852a_rfk_dpk_lbk_rxiqk_defs_r (9 defs: WM=6 WC=1 DELAY=2)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_rfk_dpk_lbk_rxiqk_defs_r[] = {
    {kWc, 0, 0x00008074u, 0x80000000u, 0},
    {kWm, 0, 0x0000030Cu, 0xFF000000u, 0x0000001Fu},
    {kDelay, 0, 0, 0, 1},
    {kWm, 0, 0x0000030Cu, 0xFF000000u, 0x00000013u},
    {kWm, 0, 0x0000032Cu, 0xFFFF0000u, 0x00000001u},
    {kDelay, 0, 0, 0, 1},
    {kWm, 0, 0x0000032Cu, 0xFFFF0000u, 0x00000041u},
    {kWm, 0, 0x000020FCu, 0xFFFF0000u, 0x00000303u},
    {kWm, 0, 0x000020FCu, 0xFFFF0000u, 0x00003333u},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_rfk_dpk_lbk_rxiqk_defs_r = {
    "rtw8852a_rfk_dpk_lbk_rxiqk_defs_r", kDefs_rtw8852a_rfk_dpk_lbk_rxiqk_defs_r, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_rfk_dpk_lbk_rxiqk_defs_r))};

// rtw8852a_rfk_table.c:1437-1441 rtw8852a_rfk_dpk_pas_read_defs (3 defs: WM=2 WC=1)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_rfk_dpk_pas_read_defs[] = {
    {kWm, 0, 0x000080D4u, 0x00FF0000u, 0x00000006u},
    {kWc, 0, 0x000080BCu, 0x00004000u, 0},
    {kWm, 0, 0x000080C0u, 0x00FF0000u, 0x00000008u},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_rfk_dpk_pas_read_defs = {
    "rtw8852a_rfk_dpk_pas_read_defs", kDefs_rtw8852a_rfk_dpk_pas_read_defs, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_rfk_dpk_pas_read_defs))};

// rtw8852a_rfk_table.c:1445-1480 rtw8852a_rfk_iqk_set_defs_nondbcc_path01 (34 defs: WM=34)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_rfk_iqk_set_defs_nondbcc_path01[] = {
    {kWm, 0, 0x000020FCu, 0xFFFF0000u, 0x00000303u},
    {kWm, 0, 0x00005864u, 0x18000000u, 0x00000003u},
    {kWm, 0, 0x00007864u, 0x18000000u, 0x00000003u},
    {kWm, 0, 0x000012B8u, 0x40000000u, 0x00000001u},
    {kWm, 0, 0x000032B8u, 0x40000000u, 0x00000001u},
    {kWm, 0, 0x0000030Cu, 0xFF000000u, 0x00000013u},
    {kWm, 0, 0x0000032Cu, 0xFFFF0000u, 0x00000001u},
    {kWm, 0, 0x000012B8u, 0x10000000u, 0x00000001u},
    {kWm, 0, 0x000058C8u, 0x01000000u, 0x00000001u},
    {kWm, 0, 0x000078C8u, 0x01000000u, 0x00000001u},
    {kWm, 0, 0x00005864u, 0xC0000000u, 0x00000003u},
    {kWm, 0, 0x00007864u, 0xC0000000u, 0x00000003u},
    {kWm, 0, 0x00002008u, 0x01FFFFFFu, 0x01FFFFFFu},
    {kWm, 0, 0x00000C1Cu, 0x00000004u, 0x00000001u},
    {kWm, 0, 0x00000700u, 0x08000000u, 0x00000001u},
    {kWm, 0, 0x00000C70u, 0x000003FFu, 0x000003FFu},
    {kWm, 0, 0x00000C60u, 0x00000003u, 0x00000003u},
    {kWm, 0, 0x00000C6Cu, 0x00000001u, 0x00000001u},
    {kWm, 0, 0x000058ACu, 0x08000000u, 0x00000001u},
    {kWm, 0, 0x000078ACu, 0x08000000u, 0x00000001u},
    {kWm, 0, 0x00000C3Cu, 0x00000200u, 0x00000001u},
    {kWm, 0, 0x00002344u, 0x80000000u, 0x00000001u},
    {kWm, 0, 0x00004490u, 0x80000000u, 0x00000001u},
    {kWm, 0, 0x000012A0u, 0x00007000u, 0x00000007u},
    {kWm, 0, 0x000012A0u, 0x00008000u, 0x00000001u},
    {kWm, 0, 0x000012A0u, 0x00070000u, 0x00000003u},
    {kWm, 0, 0x000012A0u, 0x00080000u, 0x00000001u},
    {kWm, 0, 0x000032A0u, 0x00070000u, 0x00000003u},
    {kWm, 0, 0x000032A0u, 0x00080000u, 0x00000001u},
    {kWm, 0, 0x00000700u, 0x01000000u, 0x00000001u},
    {kWm, 0, 0x00000700u, 0x06000000u, 0x00000002u},
    {kWm, 0, 0x000020FCu, 0xFFFF0000u, 0x00003333u},
    {kWm, 0, 0x000058F0u, 0x00080000u, 0x00000000u},
    {kWm, 0, 0x000078F0u, 0x00080000u, 0x00000000u},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_rfk_iqk_set_defs_nondbcc_path01 = {
    "rtw8852a_rfk_iqk_set_defs_nondbcc_path01", kDefs_rtw8852a_rfk_iqk_set_defs_nondbcc_path01, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_rfk_iqk_set_defs_nondbcc_path01))};

// rtw8852a_rfk_table.c:1484-1512 rtw8852a_rfk_iqk_set_defs_dbcc_path0 (27 defs: WM=27)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_rfk_iqk_set_defs_dbcc_path0[] = {
    {kWm, 0, 0x000020FCu, 0xFFFF0000u, 0x00000101u},
    {kWm, 0, 0x00005864u, 0x18000000u, 0x00000003u},
    {kWm, 0, 0x00007864u, 0x18000000u, 0x00000003u},
    {kWm, 0, 0x000012B8u, 0x40000000u, 0x00000001u},
    {kWm, 0, 0x0000030Cu, 0xFF000000u, 0x00000013u},
    {kWm, 0, 0x0000032Cu, 0xFFFF0000u, 0x00000001u},
    {kWm, 0, 0x000012B8u, 0x10000000u, 0x00000001u},
    {kWm, 0, 0x000058C8u, 0x01000000u, 0x00000001u},
    {kWm, 0, 0x00005864u, 0xC0000000u, 0x00000003u},
    {kWm, 0, 0x00002008u, 0x01FFFFFFu, 0x01FFFFFFu},
    {kWm, 0, 0x00000C1Cu, 0x00000004u, 0x00000001u},
    {kWm, 0, 0x00000700u, 0x08000000u, 0x00000001u},
    {kWm, 0, 0x00000C70u, 0x000003FFu, 0x000003FFu},
    {kWm, 0, 0x00000C60u, 0x00000003u, 0x00000003u},
    {kWm, 0, 0x00000C6Cu, 0x00000001u, 0x00000001u},
    {kWm, 0, 0x000058ACu, 0x08000000u, 0x00000001u},
    {kWm, 0, 0x00000C3Cu, 0x00000200u, 0x00000001u},
    {kWm, 0, 0x00002320u, 0x00000001u, 0x00000001u},
    {kWm, 0, 0x00004490u, 0x80000000u, 0x00000001u},
    {kWm, 0, 0x000012A0u, 0x00007000u, 0x00000007u},
    {kWm, 0, 0x000012A0u, 0x00008000u, 0x00000001u},
    {kWm, 0, 0x000012A0u, 0x00070000u, 0x00000003u},
    {kWm, 0, 0x000012A0u, 0x00080000u, 0x00000001u},
    {kWm, 0, 0x00000700u, 0x01000000u, 0x00000001u},
    {kWm, 0, 0x00000700u, 0x06000000u, 0x00000002u},
    {kWm, 0, 0x000020FCu, 0xFFFF0000u, 0x00001111u},
    {kWm, 0, 0x000058F0u, 0x00080000u, 0x00000000u},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_rfk_iqk_set_defs_dbcc_path0 = {
    "rtw8852a_rfk_iqk_set_defs_dbcc_path0", kDefs_rtw8852a_rfk_iqk_set_defs_dbcc_path0, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_rfk_iqk_set_defs_dbcc_path0))};

// rtw8852a_rfk_table.c:1516-1542 rtw8852a_rfk_iqk_set_defs_dbcc_path1 (25 defs: WM=25)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_rfk_iqk_set_defs_dbcc_path1[] = {
    {kWm, 0, 0x000020FCu, 0xFFFF0000u, 0x00000202u},
    {kWm, 0, 0x00007864u, 0x18000000u, 0x00000003u},
    {kWm, 0, 0x000032B8u, 0x40000000u, 0x00000001u},
    {kWm, 0, 0x0000030Cu, 0xFF000000u, 0x00000013u},
    {kWm, 0, 0x0000032Cu, 0xFFFF0000u, 0x00000001u},
    {kWm, 0, 0x000032B8u, 0x10000000u, 0x00000001u},
    {kWm, 0, 0x000078C8u, 0x01000000u, 0x00000001u},
    {kWm, 0, 0x00007864u, 0xC0000000u, 0x00000003u},
    {kWm, 0, 0x00002008u, 0x01FFFFFFu, 0x01FFFFFFu},
    {kWm, 0, 0x00002C1Cu, 0x00000004u, 0x00000001u},
    {kWm, 0, 0x00002700u, 0x08000000u, 0x00000001u},
    {kWm, 0, 0x00000C70u, 0x000003FFu, 0x000003FFu},
    {kWm, 0, 0x00000C60u, 0x00000003u, 0x00000003u},
    {kWm, 0, 0x00000C6Cu, 0x00000001u, 0x00000001u},
    {kWm, 0, 0x000078ACu, 0x08000000u, 0x00000001u},
    {kWm, 0, 0x00002C3Cu, 0x00000200u, 0x00000001u},
    {kWm, 0, 0x00006490u, 0x80000000u, 0x00000001u},
    {kWm, 0, 0x000032A0u, 0x00007000u, 0x00000007u},
    {kWm, 0, 0x000032A0u, 0x00008000u, 0x00000001u},
    {kWm, 0, 0x000032A0u, 0x00070000u, 0x00000003u},
    {kWm, 0, 0x000032A0u, 0x00080000u, 0x00000001u},
    {kWm, 0, 0x00002700u, 0x01000000u, 0x00000001u},
    {kWm, 0, 0x00002700u, 0x06000000u, 0x00000002u},
    {kWm, 0, 0x000020FCu, 0xFFFF0000u, 0x00002222u},
    {kWm, 0, 0x000078F0u, 0x00080000u, 0x00000000u},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_rfk_iqk_set_defs_dbcc_path1 = {
    "rtw8852a_rfk_iqk_set_defs_dbcc_path1", kDefs_rtw8852a_rfk_iqk_set_defs_dbcc_path1, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_rfk_iqk_set_defs_dbcc_path1))};

// rtw8852a_rfk_table.c:1546-1567 rtw8852a_rfk_iqk_restore_defs_nondbcc_path01 (20 defs: WM=20)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_rfk_iqk_restore_defs_nondbcc_path01[] = {
    {kWm, 0, 0x000020FCu, 0xFFFF0000u, 0x00000303u},
    {kWm, 0, 0x000012B8u, 0x40000000u, 0x00000000u},
    {kWm, 0, 0x000032B8u, 0x40000000u, 0x00000000u},
    {kWm, 0, 0x00005864u, 0xC0000000u, 0x00000000u},
    {kWm, 0, 0x00007864u, 0xC0000000u, 0x00000000u},
    {kWm, 0, 0x00002008u, 0x01FFFFFFu, 0x00000000u},
    {kWm, 0, 0x00000C1Cu, 0x00000004u, 0x00000000u},
    {kWm, 0, 0x00000700u, 0x08000000u, 0x00000000u},
    {kWm, 0, 0x00000C70u, 0x0000001Fu, 0x00000003u},
    {kWm, 0, 0x00000C70u, 0x000003E0u, 0x00000003u},
    {kWm, 0, 0x000012A0u, 0x000FF000u, 0x00000000u},
    {kWm, 0, 0x000032A0u, 0x000FF000u, 0x00000000u},
    {kWm, 0, 0x00000700u, 0x07000000u, 0x00000000u},
    {kWm, 0, 0x00005864u, 0x20000000u, 0x00000000u},
    {kWm, 0, 0x00007864u, 0x20000000u, 0x00000000u},
    {kWm, 0, 0x00000C3Cu, 0x00000200u, 0x00000000u},
    {kWm, 0, 0x00002320u, 0x00000001u, 0x00000000u},
    {kWm, 0, 0x000020FCu, 0xFFFF0000u, 0x00000000u},
    {kWm, 0, 0x000058C8u, 0x01000000u, 0x00000000u},
    {kWm, 0, 0x000078C8u, 0x01000000u, 0x00000000u},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_rfk_iqk_restore_defs_nondbcc_path01 = {
    "rtw8852a_rfk_iqk_restore_defs_nondbcc_path01", kDefs_rtw8852a_rfk_iqk_restore_defs_nondbcc_path01, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_rfk_iqk_restore_defs_nondbcc_path01))};

// rtw8852a_rfk_table.c:1571-1586 rtw8852a_rfk_iqk_restore_defs_dbcc_path0 (14 defs: WM=14)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_rfk_iqk_restore_defs_dbcc_path0[] = {
    {kWm, 0, 0x000020FCu, 0xFFFF0000u, 0x00000101u},
    {kWm, 0, 0x000012B8u, 0x40000000u, 0x00000000u},
    {kWm, 0, 0x00005864u, 0xC0000000u, 0x00000000u},
    {kWm, 0, 0x00002008u, 0x01FFFFFFu, 0x00000000u},
    {kWm, 0, 0x00000C1Cu, 0x00000004u, 0x00000000u},
    {kWm, 0, 0x00000700u, 0x08000000u, 0x00000000u},
    {kWm, 0, 0x00000C70u, 0x0000001Fu, 0x00000003u},
    {kWm, 0, 0x00000C70u, 0x000003E0u, 0x00000003u},
    {kWm, 0, 0x000012A0u, 0x000FF000u, 0x00000000u},
    {kWm, 0, 0x00000700u, 0x07000000u, 0x00000000u},
    {kWm, 0, 0x00005864u, 0x20000000u, 0x00000000u},
    {kWm, 0, 0x00000C3Cu, 0x00000200u, 0x00000000u},
    {kWm, 0, 0x000020FCu, 0xFFFF0000u, 0x00000000u},
    {kWm, 0, 0x000058C8u, 0x01000000u, 0x00000000u},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_rfk_iqk_restore_defs_dbcc_path0 = {
    "rtw8852a_rfk_iqk_restore_defs_dbcc_path0", kDefs_rtw8852a_rfk_iqk_restore_defs_dbcc_path0, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_rfk_iqk_restore_defs_dbcc_path0))};

// rtw8852a_rfk_table.c:1590-1605 rtw8852a_rfk_iqk_restore_defs_dbcc_path1 (14 defs: WM=14)
inline constexpr Rtw8852aRfkDef kDefs_rtw8852a_rfk_iqk_restore_defs_dbcc_path1[] = {
    {kWm, 0, 0x000020FCu, 0xFFFF0000u, 0x00000202u},
    {kWm, 0, 0x000032B8u, 0x40000000u, 0x00000000u},
    {kWm, 0, 0x00007864u, 0xC0000000u, 0x00000000u},
    {kWm, 0, 0x00002008u, 0x01FFFFFFu, 0x00000000u},
    {kWm, 0, 0x00002C1Cu, 0x00000004u, 0x00000000u},
    {kWm, 0, 0x00002700u, 0x08000000u, 0x00000000u},
    {kWm, 0, 0x00000C70u, 0x0000001Fu, 0x00000003u},
    {kWm, 0, 0x00000C70u, 0x000003E0u, 0x00000003u},
    {kWm, 0, 0x000032A0u, 0x000FF000u, 0x00000000u},
    {kWm, 0, 0x00002700u, 0x07000000u, 0x00000000u},
    {kWm, 0, 0x00007864u, 0x20000000u, 0x00000000u},
    {kWm, 0, 0x00002C3Cu, 0x00000200u, 0x00000000u},
    {kWm, 0, 0x000020FCu, 0xFFFF0000u, 0x00000000u},
    {kWm, 0, 0x000078C8u, 0x01000000u, 0x00000000u},
};
inline constexpr Rtw8852aRfkTable kT_rtw8852a_rfk_iqk_restore_defs_dbcc_path1 = {
    "rtw8852a_rfk_iqk_restore_defs_dbcc_path1", kDefs_rtw8852a_rfk_iqk_restore_defs_dbcc_path1, static_cast<std::uint32_t>(std::size(kDefs_rtw8852a_rfk_iqk_restore_defs_dbcc_path1))};

// All tables in upstream definition order (rtw8852a_rfk_table.c order).
inline constexpr Rtw8852aRfkTable kAllRfkTables[] = {
    kT_rtw8852a_tssi_sys_defs,
    kT_rtw8852a_tssi_sys_defs_2g,
    kT_rtw8852a_tssi_sys_defs_5g,
    kT_rtw8852a_tssi_txpwr_ctrl_bb_defs_a,
    kT_rtw8852a_tssi_txpwr_ctrl_bb_defs_b,
    kT_rtw8852a_tssi_txpwr_ctrl_bb_defs_2g,
    kT_rtw8852a_tssi_txpwr_ctrl_bb_defs_5g,
    kT_rtw8852a_tssi_txpwr_ctrl_bb_he_tb_defs_a,
    kT_rtw8852a_tssi_txpwr_ctrl_bb_he_tb_defs_b,
    kT_rtw8852a_tssi_dck_defs_a,
    kT_rtw8852a_tssi_dck_defs_b,
    kT_rtw8852a_tssi_dac_gain_tbl_defs_a,
    kT_rtw8852a_tssi_dac_gain_tbl_defs_b,
    kT_rtw8852a_tssi_slope_cal_org_defs_a,
    kT_rtw8852a_tssi_slope_cal_org_defs_b,
    kT_rtw8852a_tssi_rf_gap_tbl_defs_a,
    kT_rtw8852a_tssi_rf_gap_tbl_defs_b,
    kT_rtw8852a_tssi_slope_defs_a,
    kT_rtw8852a_tssi_slope_defs_b,
    kT_rtw8852a_tssi_track_defs_a,
    kT_rtw8852a_tssi_track_defs_b,
    kT_rtw8852a_tssi_txagc_ofst_mv_avg_defs_a,
    kT_rtw8852a_tssi_txagc_ofst_mv_avg_defs_b,
    kT_rtw8852a_tssi_pak_defs_a_2g,
    kT_rtw8852a_tssi_pak_defs_a_5g_1,
    kT_rtw8852a_tssi_pak_defs_a_5g_3,
    kT_rtw8852a_tssi_pak_defs_a_5g_4,
    kT_rtw8852a_tssi_pak_defs_b_2g,
    kT_rtw8852a_tssi_pak_defs_b_5g_1,
    kT_rtw8852a_tssi_pak_defs_b_5g_3,
    kT_rtw8852a_tssi_pak_defs_b_5g_4,
    kT_rtw8852a_tssi_enable_defs_a,
    kT_rtw8852a_tssi_enable_defs_b,
    kT_rtw8852a_tssi_disable_defs,
    kT_rtw8852a_tssi_enable_defs_ab,
    kT_rtw8852a_tssi_tracking_defs,
    kT_rtw8852a_rfk_afe_init_defs,
    kT_rtw8852a_rfk_dack_reload_defs_a,
    kT_rtw8852a_rfk_dack_reload_defs_b,
    kT_rtw8852a_rfk_check_addc_defs_a,
    kT_rtw8852a_rfk_check_addc_defs_b,
    kT_rtw8852a_rfk_addck_reset_defs_a,
    kT_rtw8852a_rfk_addck_trigger_defs_a,
    kT_rtw8852a_rfk_addck_restore_defs_a,
    kT_rtw8852a_rfk_addck_reset_defs_b,
    kT_rtw8852a_rfk_addck_trigger_defs_b,
    kT_rtw8852a_rfk_addck_restore_defs_b,
    kT_rtw8852a_rfk_check_dadc_defs_f_a,
    kT_rtw8852a_rfk_check_dadc_defs_f_b,
    kT_rtw8852a_rfk_check_dadc_defs_r_a,
    kT_rtw8852a_rfk_check_dadc_defs_r_b,
    kT_rtw8852a_rfk_dack_defs_f_a,
    kT_rtw8852a_rfk_dack_defs_m_a,
    kT_rtw8852a_rfk_dack_defs_r_a,
    kT_rtw8852a_rfk_dack_defs_f_b,
    kT_rtw8852a_rfk_dack_defs_m_b,
    kT_rtw8852a_rfk_dack_defs_r_b,
    kT_rtw8852a_rfk_dpk_bb_afe_sf_defs_a,
    kT_rtw8852a_rfk_dpk_bb_afe_sr_defs_a,
    kT_rtw8852a_rfk_dpk_bb_afe_sf_defs_b,
    kT_rtw8852a_rfk_dpk_bb_afe_sr_defs_b,
    kT_rtw8852a_rfk_dpk_bb_afe_s_defs_ab,
    kT_rtw8852a_rfk_dpk_bb_afe_r_defs_a,
    kT_rtw8852a_rfk_dpk_bb_afe_r_defs_b,
    kT_rtw8852a_rfk_dpk_bb_afe_r_defs_ab,
    kT_rtw8852a_rfk_dpk_lbk_rxiqk_defs_f,
    kT_rtw8852a_rfk_dpk_lbk_rxiqk_defs_r,
    kT_rtw8852a_rfk_dpk_pas_read_defs,
    kT_rtw8852a_rfk_iqk_set_defs_nondbcc_path01,
    kT_rtw8852a_rfk_iqk_set_defs_dbcc_path0,
    kT_rtw8852a_rfk_iqk_set_defs_dbcc_path1,
    kT_rtw8852a_rfk_iqk_restore_defs_nondbcc_path01,
    kT_rtw8852a_rfk_iqk_restore_defs_dbcc_path0,
    kT_rtw8852a_rfk_iqk_restore_defs_dbcc_path1,
};
inline constexpr std::size_t kAllRfkTablesCount = std::size(kAllRfkTables);
inline constexpr std::size_t kAllRfkDefsCount = 1232u;
