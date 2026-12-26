// SPDX-License-Identifier: GPL-2.0-only
// RTL8852AE P4: AX MAC initialization after firmware download.
// Ported from the Linux rtw89 snapshot under research/linux-8852a/linux/.
// Scope is 8852A, MAC0, PCIe and the SCC queue allocation.  PHY/RFK/channel,
// interface setup and BA/A-MPDU tables remain for later milestones.
#include "rtw8852a_mac.h"

#include "rtw8852a_dma.h"
#include "rtw89_proxy.h"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iomanip>
#include <memory>
#include <span>
#include <sstream>
#include <thread>
#include <utility>
#include <vector>

namespace rtw89::ax {
namespace {

using namespace std::chrono_literals;

constexpr std::uint32_t field(std::uint32_t value, std::uint32_t mask) {
  return (value << std::countr_zero(mask)) & mask;
}

std::string hex32(std::uint32_t value) {
  char text[11]{};
  std::snprintf(text, sizeof(text), "0x%08x", static_cast<unsigned>(value));
  return text;
}

std::uint32_t read_le32(const std::uint8_t* bytes) {
  return static_cast<std::uint32_t>(bytes[0]) |
         (static_cast<std::uint32_t>(bytes[1]) << 8) |
         (static_cast<std::uint32_t>(bytes[2]) << 16) |
         (static_cast<std::uint32_t>(bytes[3]) << 24);
}

constexpr void store_le32(std::uint8_t* bytes, std::uint32_t value) {
  bytes[0] = static_cast<std::uint8_t>(value);
  bytes[1] = static_cast<std::uint8_t>(value >> 8);
  bytes[2] = static_cast<std::uint8_t>(value >> 16);
  bytes[3] = static_cast<std::uint8_t>(value >> 24);
}

namespace axreg {
// Numeric values expanded from the AX constants in Linux reg.h.  Keeping the
// upstream names makes the register sequences auditable against mac.c.
[[maybe_unused]] inline constexpr std::uint32_t AX_TX_TO_VAL = 0x00000002u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_ADDR_CAM_CLR = 0x00000100u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_ADDR_CAM_EN = 0x00000001u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_ADDR_CAM_RANGE_MASK = 0x00ff0000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_AMPDU_MAX_LEN_VHT_MASK = 0x000fffffu;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_APPEND_FCS = 0x00000001u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_APPEND_ICV = 0x00000002u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_APPEND_MIC = 0x00000001u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_AVAL_PG_MASK = 0x0fff0000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_AXIDMA_CLK_EN = 0x00000200u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_A_ICV_ERR = 0x00000002u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_B0_PRELD_FEN = 0x80000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_B0_PRELD_NXT_RSVMINSZ_MASK = 0x000000ffu;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_B0_PRELD_NXT_TXENDWIN_MASK = 0x00000f00u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_B0_PRELD_USEMAXSZ_MASK = 0x03ff0000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_BACAM_RST_MASK = 0x00000003u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_BBRPT_CHINFO_IMR_CLR = 0x000000ffu;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_BBRPT_CLK_EN = 0x00020000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_BBRPT_COM_NULL_PLPKTID_ERR_INT_EN = 0x00000001u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_BBRPT_DFS_TO_ERR_INT_EN = 0x00000001u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_BC_DEC = 0x00000004u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_BMC_MGNT_DEC = 0x00000020u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_BTCCA_EN = 0x00000020u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_CCK_CRC_CHK = 0x00000001u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_CCK_SIG_CHK = 0x00000002u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_CH_EN_MASK = 0x0000000fu;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_CLK_EN_CGCMP = 0x00000400u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_CLK_EN_WAPI = 0x00000200u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_CLK_EN_WEP_TKIP = 0x00000100u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_CMAC1_FEN = 0x40000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_CMAC_CKEN = 0x40000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_CMAC_CRPRT = 0x80000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_CMAC_DMA_CKEN = 0x00000010u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_CMAC_DMA_EN = 0x00000010u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_CMAC_EN = 0x40000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_CMAC_RXEN = 0x10000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_CMAC_TXEN = 0x20000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_CMAC_TX_MODE_0 = 0x00000001u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_CMAC_TX_MODE_1 = 0x00000002u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_CPUIO_IMR_CLR = 0x00001111u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_CPUIO_IMR_SET = 0x00001111u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_CPU_DISP_IMR_CLR = 0xff07ffffu;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_CPU_DISP_IMR_SET = 0x04000062u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_CTN_CHK_BASIC_NAV = 0x00000040u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_CTN_CHK_BTCCA = 0x00000020u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_CTN_CHK_CCA_P20 = 0x00000001u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_CTN_CHK_CCA_S20 = 0x00000002u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_CTN_CHK_CCA_S40 = 0x00000004u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_CTN_CHK_CCA_S80 = 0x00000008u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_CTN_CHK_EDCCA = 0x00000010u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_CTN_CHK_INTRA_NAV = 0x00000080u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_CTN_CHK_TXNAV = 0x00000100u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_DISPATCHER_CLK_EN = 0x00040000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_DISPATCHER_EN = 0x00040000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_DLE_CPUIO_CLK_EN = 0x00080000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_DLE_CPUIO_EN = 0x00080000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_DLE_IMR_CLR = 0x0080c000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_DLE_IMR_SET = 0x0000c000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_DLE_PLE_CLK_EN = 0x00800000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_DLE_PLE_EN = 0x00800000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_DLE_WDE_CLK_EN = 0x04000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_DLE_WDE_EN = 0x04000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_DMAC_CRPRT = 0x80000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_DMAC_FUNC_EN = 0x20000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_DMAC_TBL_EN = 0x00200000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_FEN_BBRSTB = 0x00000001u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_FEN_BB_GLB_RSTN = 0x00000002u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_FSM_TIMEOUT_ERR_INT_EN = 0x00000001u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_G0_AVAL_PG_MASK = 0x00001fffu;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_G0_USE_PG_MASK = 0x00001fffu;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_G1_AVAL_PG_MASK = 0x1fff0000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_G1_USE_PG_MASK = 0x1fff0000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_GETPKTID_ERR_INT_EN = 0x00000001u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_GPIO_IO_SEL_9 = 0x00020000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_GPIO_MOD_9 = 0x02000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_GRP = 0x80000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_HALT_H2C_TRIGGER = 0x00000001u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_HCI_FC_CH12_EN = 0x00000008u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_HCI_FC_CH12_FULL_COND_MASK = 0x00000c00u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_HCI_FC_EN = 0x00000001u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_HCI_FC_MODE_MASK = 0x00000006u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_HCI_FC_WD_FULL_COND_MASK = 0x00000030u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_HCI_FC_WP_CH07_FULL_COND_MASK = 0x000000c0u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_HCI_FC_WP_CH811_FULL_COND_MASK = 0x00000300u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_HE_SIGB_CRC_CHK = 0x00000040u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_HOST_DISP_IMR_CLR = 0xff0fffffu;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_HOST_DISP_IMR_SET = 0x0c000161u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_HW_CTS2SELF_EN = 0x00010000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_HW_CTS2SELF_PKT_LEN_TH_MASK = 0xff000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_HW_CTS2SELF_PKT_LEN_TH_TWW_MASK = 0x00fc0000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_H_AXIDMA_EN = 0x00004000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_IMR_ERROR = 0x00000008u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_LA_IMR_DATA_LOSS_ERR = 0x00000001u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_LSIG_PARITY_CHK_EN = 0x00000004u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_LTR_EN = 0x00000002u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_LTR_HW_EN = 0x00000001u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_LTR_IDLE_TIMER_IDX_MASK = 0x00000700u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_LTR_RX0_TH_MASK = 0x00000fffu;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_LTR_RX1_TH_MASK = 0x0fff0000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_LTR_SPACE_IDX_MASK = 0x00003000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_LTR_WD_NOEMP_CHK = 0x00000040u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_MACLBK_EN = 0x00000001u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_MAC_FUNC_EN = 0x40000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_MAC_SEC_CLK_EN = 0x00010000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_MAC_SEC_EN = 0x00010000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_MAX_PG_MASK = 0x1fff0000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_MC_DEC = 0x00000008u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_MHDRLEN_ERR_INT_EN = 0x00000002u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_MIN_PG_MASK = 0x00001fffu;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_MPDU_PROC_EN = 0x10000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_OCP_L1_MASK = 0x0000e000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_OTHER_DISP_IMR_CLR = 0x3f031f1fu;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_PHYINTF_CKEN = 0x00000020u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_PHYINTF_EN = 0x00000020u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_PINMUX_GPIO9_FUNC_SEL_MASK = 0x000000f0u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_PKTIN_GETPKTID_ERR_INT_EN = 0x00000001u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_PKT_BUF_EN = 0x00400000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_PKT_IN_CLK_EN = 0x00100000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_PKT_IN_EN = 0x00100000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_PLCP_SRC_EN = 0x00000001u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_PLE_B_PKTID_ERR_INT_EN = 0x00000004u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_PLE_EMPTY_QTA_DMAC_B0_TXPL = 0x00200000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_PLE_EMPTY_QTA_DMAC_B1_TXPL = 0x00400000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_PLE_EMPTY_QTA_DMAC_CPUIO = 0x04000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_PLE_EMPTY_QTA_DMAC_H2C = 0x00800000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_PLE_EMPTY_QTA_DMAC_MPDU_TX = 0x02000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_PLE_EMPTY_QTA_DMAC_WLAN_CPU = 0x01000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_PLE_EMPTY_QUE_DMAC_MPDU_TX = 0x00000100u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_PLE_EMPTY_QUE_DMAC_SEC_TX = 0x00000200u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_PLE_FREE_PAGE_NUM_MASK = 0x1fff0000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_PLE_IMR_CLR = 0x070ff0ffu;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_PLE_IMR_SET = 0x070ff0dfu;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_PLE_PAGE_SEL_MASK = 0x00000003u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_PLE_START_BOUND_MASK = 0x00003f00u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_PORT_RST_TSF_ADV = 0x00000002u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_PREBKF_TIME_MASK = 0x0000001fu;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_PREC_PAGE_CH011_MASK = 0x000001ffu;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_PREC_PAGE_CH12_MASK = 0x01ff0000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_PREC_PAGE_WP_CH07_MASK = 0x000001ffu;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_PREC_PAGE_WP_CH811_MASK = 0x01ff0000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_PTCLTOP_CKEN = 0x00000008u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_PTCLTOP_EN = 0x00000008u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_PTCL_IMR_CLR = 0xff80df01u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_PTCL_IMR_SET = 0x10800001u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_PTCL_TRIGGER_SS_EN_0 = 0x00000004u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_PTCL_TRIGGER_SS_EN_1 = 0x00000008u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_PTCL_TRIGGER_SS_EN_UL = 0x00000010u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_PTCL_TX_ARB_TO_MODE = 0x00000040u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_PTCL_TX_ARB_TO_THR_MASK = 0x0000003fu;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_PUBPG_ALL_MASK = 0x00001fffu;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_PUBPG_G0_MASK = 0x00001fffu;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_PUBPG_G1_MASK = 0x1fff0000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_PUB_AVAL_PG_MASK = 0x00001fffu;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_RLSRPT0_AGGNUM_MASK = 0x000000ffu;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_RLSRPT0_FLTR_MAP_MASK = 0x0f000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_RLSRPT0_TO_MASK = 0x00ff0000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_RMAC_CKEN = 0x00000001u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_RMAC_EN = 0x00000001u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_RMAC_IMR_CLR = 0x000ff000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_RMAC_IMR_SET = 0x000e4000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_RPT_ERR_INT_EN = 0x00000008u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_RPT_HANG_TIMEOUT_INT_EN = 0x00000002u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_RRSR_RATE_EN_MASK = 0x00000f00u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_RSP_CHK_BASIC_NAV = 0x00200000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_RSP_CHK_BTCCA = 0x02000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_RSP_CHK_CCA = 0x00800000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_RSP_CHK_EDCCA = 0x01000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_RSP_CHK_INTRA_NAV = 0x00100000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_RSP_CHK_SEC_CCA_20 = 0x04000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_RSP_CHK_SEC_CCA_40 = 0x08000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_RSP_CHK_SEC_CCA_80 = 0x10000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_RSP_CHK_TXNAV = 0x00080000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_RSP_STATIC_RTS_CHK_SERV_BW_EN = 0x40000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_RXTRIG_FCSCHK_EN = 0x00100000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_RX_DLK_CCA_TIME_MASK = 0x0000ff00u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_RX_DLK_DATA_TIME_MASK = 0x000000f0u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_RX_DLK_RST_EN = 0x00000002u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_RX_FLTR_CFG_MASK = 0xffc0ffffu;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_RX_MPDU_MAX_LEN_MASK = 0x003f0000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_R_SYM_ISO_CMAC12PP = 0x00000020u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_R_SYM_WLCMAC1_P1_PC_EN = 0x00000002u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_R_SYM_WLCMAC1_P2_PC_EN = 0x00000004u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_R_SYM_WLCMAC1_P3_PC_EN = 0x00000008u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_R_SYM_WLCMAC1_P4_PC_EN = 0x00000010u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_R_SYM_WLCMAC1_PC_EN = 0x00000001u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_SCHEDULER_CKEN = 0x00000004u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_SCHEDULER_EN = 0x00000004u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_SEARCH_HANG_TIMEOUT_INT_EN = 0x00000001u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_SEC_RX_DEC = 0x00000002u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_SEC_TX_ENC = 0x00000001u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_SIFS_CHK_BTCCA = 0x00200000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_SIFS_CHK_CCA_P20 = 0x00010000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_SIFS_CHK_CCA_S20 = 0x00020000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_SIFS_CHK_CCA_S40 = 0x00040000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_SIFS_CHK_CCA_S80 = 0x00080000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_SIFS_CHK_EDCCA = 0x00100000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_SIFS_MACTXEN_T1_MASK = 0x0000007fu;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_SIGA_CRC_CHK = 0x00000008u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_SORT_NON_IDLE_ERR_INT_EN = 0x00000002u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_SPE_RPT_PATH_MASK = 0x00000030u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_SR_EN = 0x00000001u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_SSN_SEL = 0x00000004u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_SS_DEST_QUEUE_MASK = 0x00003f00u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_SS_EN = 0x00000001u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_SS_INIT_DONE_1 = 0x80000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_SS_NONEMPTY_SS2FINFO_EN = 0x10000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_SS_WARM_INIT_FLG = 0x20000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_STA_SCHEDULER_IMR_SET = 0x00000007u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_STA_SCH_CLK_EN = 0x01000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_STA_SCH_EN = 0x01000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_TB_CHK_BASIC_NAV = 0x40000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_TB_CHK_BTCCA = 0x20000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_TB_CHK_CCA_P20 = 0x01000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_TB_CHK_CCA_S20 = 0x02000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_TB_CHK_CCA_S40 = 0x04000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_TB_CHK_CCA_S80 = 0x08000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_TB_CHK_EDCCA = 0x10000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_TB_CHK_TX_NAV = 0x80000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_TCR_UDF_THSD_MASK = 0x007f0000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_TMAC_CKEN = 0x00000002u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_TMAC_EN = 0x00000002u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_TMAC_IMR_CLR = 0x00000780u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_TMAC_IMR_SET = 0x00000780u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_TXDFIFO_HIGH_MCS_THRE_MASK = 0x0000f000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_TXDFIFO_LOW_MCS_THRE_MASK = 0x00000f00u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_TXPKTCTL_IMR_B0_CLR = 0x0000030fu;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_TXPKTCTL_IMR_B0_SET = 0x00000101u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_TXPKTCTL_IMR_B1_CLR = 0x0000030fu;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_TXPKTCTL_IMR_B1_SET = 0x00000303u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_TXPKT_CTRL_CLK_EN = 0x02000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_TXPKT_CTRL_EN = 0x02000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_TXSC_20M_MASK = 0x0000000fu;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_TXSC_40M_MASK = 0x000000f0u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_TXSC_80M_MASK = 0x00000f00u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_TX_ETH_TYPE_ERR_EN = 0x00000040u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_TX_GET_ERRPKTID_INT_EN = 0x00000002u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_TX_HDR3_SIZE_ERR_INT_EN = 0x00000020u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_TX_KSRCH_ERR_EN = 0x00000200u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_TX_LLC_PRE_ERR_EN = 0x00000080u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_TX_MPDU_SIZE_ZERO_INT_EN = 0x00000008u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_TX_NW_TYPE_ERR_EN = 0x00000100u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_TX_NXT_ERRPKTID_INT_EN = 0x00000004u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_TX_OFFSET_ERR_INT_EN = 0x00000010u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_TX_PARTIAL_MODE = 0x00000800u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_TX_TIMEOUT_SEL_MASK = 0xc0000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_UC_MGNT_DEC = 0x00000010u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_USE_PG_MASK = 0x00001fffu;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_VHT_MU_SIGB_CRC_CHK = 0x00000020u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_VHT_SU_SIGB_CRC_CHK = 0x00000010u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_WDE_EMPTY_QTA_DMAC_CPUIO = 0x00100000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_WDE_EMPTY_QTA_DMAC_DATA_CPU = 0x00040000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_WDE_EMPTY_QTA_DMAC_HIF = 0x00010000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_WDE_EMPTY_QTA_DMAC_PKTIN = 0x00080000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_WDE_EMPTY_QTA_DMAC_WLAN_CPU = 0x00020000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_WDE_EMPTY_QUE_CMAC0_ALL_AC = 0x00000001u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_WDE_EMPTY_QUE_CMAC0_MBH = 0x00000002u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_WDE_EMPTY_QUE_CMAC0_WMM0 = 0x00000008u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_WDE_EMPTY_QUE_CMAC0_WMM1 = 0x00000010u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_WDE_EMPTY_QUE_CMAC1_MBH = 0x00000004u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_WDE_EMPTY_QUE_DMAC_PKTIN = 0x00000400u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_WDE_EMPTY_QUE_OTHERS = 0x00000080u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_WDE_FREE_PAGE_NUM_MASK = 0x1fff0000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_WDE_IMR_CLR = 0x070ff0ffu;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_WDE_IMR_SET = 0x070ff0ffu;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_WDE_PAGE_SEL_MASK = 0x00000003u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_WDE_START_BOUND_MASK = 0x00003f00u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_WDRLS_IMR_EN_CLR = 0x00003337u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_WDRLS_IMR_SET = 0x00003327u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_WDRLS_MODE_MASK = 0x00000003u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_WD_RLS_CLK_EN = 0x08000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_WD_RLS_EN = 0x08000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_WLRF1_CTRL_1 = 0x00000200u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_WLRF1_CTRL_7 = 0x00008000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_WLRF_CTRL_1 = 0x00000002u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_WLRF_CTRL_7 = 0x00000080u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_WMAC_NAV_UPPER_EN = 0x04000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_WMAC_NAV_UPPER_MASK = 0x0000ff00u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_WMAC_PLCP_UP_NAV_EN = 0x00020000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_WMAC_RESP_REF_RATE_SEL = 0x00000200u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_WMAC_RESP_RSC_MASK = 0x00000c00u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_WMAC_SPEC_SIFS_CCK_MASK = 0x000000ffu;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_WMAC_SPEC_SIFS_OFDM_MASK = 0x0000ff00u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_WMAC_TF_UP_NAV_EN = 0x00010000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_WP_AVAL_PG_MASK = 0x1fff0000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_WP_THRD_MASK = 0x00001fffu;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_XTAL_SC_XI_MASK = 0x0001fc00u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_XTAL_SC_XO_MASK = 0x00fe0000u;
[[maybe_unused]] inline constexpr std::uint32_t B_BMODE_PDTH_LIMIT_EN_MSK_V1 = 0x40000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_BMODE_PDTH_LOWER_BOUND_MSK_V1 = 0xff000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_DCFO_COMP_S0_MSK = 0x00000fffu;
[[maybe_unused]] inline constexpr std::uint32_t B_NHM_CNT0_MSK = 0x0000ffffu;
[[maybe_unused]] inline constexpr std::uint32_t B_NHM_CNT10_MSK = 0x0000ffffu;
[[maybe_unused]] inline constexpr std::uint32_t B_NHM_CNT11_MSK = 0xffff0000u;
[[maybe_unused]] inline constexpr std::uint32_t B_NHM_CNT1_MSK = 0xffff0000u;
[[maybe_unused]] inline constexpr std::uint32_t B_NHM_CNT2_MSK = 0x0000ffffu;
[[maybe_unused]] inline constexpr std::uint32_t B_NHM_CNT3_MSK = 0xffff0000u;
[[maybe_unused]] inline constexpr std::uint32_t B_NHM_CNT4_MSK = 0x0000ffffu;
[[maybe_unused]] inline constexpr std::uint32_t B_NHM_CNT5_MSK = 0xffff0000u;
[[maybe_unused]] inline constexpr std::uint32_t B_NHM_CNT6_MSK = 0x0000ffffu;
[[maybe_unused]] inline constexpr std::uint32_t B_NHM_CNT7_MSK = 0xffff0000u;
[[maybe_unused]] inline constexpr std::uint32_t B_NHM_CNT8_MSK = 0x0000ffffu;
[[maybe_unused]] inline constexpr std::uint32_t B_NHM_CNT9_MSK = 0xffff0000u;
[[maybe_unused]] inline constexpr std::uint32_t B_NHM_TH0_MSK = 0xff000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_NHM_TH10_MSK = 0x0000ff00u;
[[maybe_unused]] inline constexpr std::uint32_t B_NHM_TH1_MSK = 0x000000ffu;
[[maybe_unused]] inline constexpr std::uint32_t B_NHM_TH2_MSK = 0x0000ff00u;
[[maybe_unused]] inline constexpr std::uint32_t B_NHM_TH3_MSK = 0x00ff0000u;
[[maybe_unused]] inline constexpr std::uint32_t B_NHM_TH4_MSK = 0xff000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_NHM_TH5_MSK = 0x000000ffu;
[[maybe_unused]] inline constexpr std::uint32_t B_NHM_TH6_MSK = 0x0000ff00u;
[[maybe_unused]] inline constexpr std::uint32_t B_NHM_TH7_MSK = 0x00ff0000u;
[[maybe_unused]] inline constexpr std::uint32_t B_NHM_TH8_MSK = 0xff000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_NHM_TH9_MSK = 0x000000ffu;
[[maybe_unused]] inline constexpr std::uint32_t B_PATH0_LNA_INIT_IDX_MSK = 0x07000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_PATH0_TIA_INIT_IDX_MSK = 0x00020000u;
[[maybe_unused]] inline constexpr std::uint32_t B_PATH1_LNA_INIT_IDX_MSK = 0x07000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_PATH1_TIA_INIT_IDX_MSK = 0x00020000u;
[[maybe_unused]] inline constexpr std::uint32_t B_SEG0R_PD_LOWER_BOUND_MSK = 0x000007c0u;
[[maybe_unused]] inline constexpr std::uint32_t B_SEG0R_PD_SPATIAL_REUSE_EN_MSK = 0x20000000u;
[[maybe_unused]] inline constexpr std::uint32_t CMAC0_ERR_IMR_DIS = 0x00000000u;
[[maybe_unused]] inline constexpr std::uint32_t CMAC0_ERR_IMR_EN = 0xffffffffu;
[[maybe_unused]] inline constexpr std::uint32_t CMAC1_ERR_IMR_DIS = 0x00000000u;
[[maybe_unused]] inline constexpr std::uint32_t CMAC1_ERR_IMR_EN = 0xffffffffu;
[[maybe_unused]] inline constexpr std::uint32_t DMAC_ERR_IMR_DIS = 0x00000000u;
[[maybe_unused]] inline constexpr std::uint32_t DMAC_ERR_IMR_EN = 0xffffffffu;
[[maybe_unused]] inline constexpr std::uint32_t FWD_TO_WLCPU = 0x00000001u;
[[maybe_unused]] inline constexpr std::uint32_t NAV_25MS = 0x000000c4u;
[[maybe_unused]] inline constexpr std::uint32_t PCI_LTR_IDLE_TIMER_3_2MS = 0x00000007u;
[[maybe_unused]] inline constexpr std::uint32_t PCI_LTR_SPC_500US = 0x00000002u;
[[maybe_unused]] inline constexpr std::uint32_t PHYREG_SET_ALL_CYCLE = 0x00000008u;
[[maybe_unused]] inline constexpr std::uint32_t PLE_MGN_INI_RDY = 0x00000003u;
[[maybe_unused]] inline constexpr std::uint32_t PRELD_AMSDU_SIZE = 0x00000034u;
[[maybe_unused]] inline constexpr std::uint32_t PRELD_B0_ENT_NUM = 0x0000000au;
[[maybe_unused]] inline constexpr std::uint32_t PRELD_B1_ENT_NUM = 0x00000004u;
[[maybe_unused]] inline constexpr std::uint32_t PRELD_NEXT_WND = 0x00000001u;
[[maybe_unused]] inline constexpr std::uint32_t RRSR_OFDM_CCK_EN = 0x00000003u;
[[maybe_unused]] inline constexpr std::uint32_t RX_FLTR_FRAME_DROP = 0x00000000u;
[[maybe_unused]] inline constexpr std::uint32_t RX_FLTR_FRAME_TO_HOST = 0x55555555u;
[[maybe_unused]] inline constexpr std::uint32_t RX_FLTR_FRAME_TO_WLCPU = 0xaaaaaaaau;
[[maybe_unused]] inline constexpr std::uint32_t RX_FULL_MODE = 0x0000003fu;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_ACH0_PAGE_CTRL = 0x00008a10u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_ACH0_PAGE_INFO = 0x00008a50u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_ACTION_FWD0 = 0x00009c04u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_ADDR_CAM_CTRL = 0x0000ce34u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_AFE_CTRL1 = 0x00000024u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_AGG_LEN_VHT_0 = 0x0000c618u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_BBRPT_CHINFO_ERR_IMR_ISR = 0x0000962cu;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_BBRPT_COM_ERR_IMR_ISR = 0x0000960cu;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_BBRPT_DFS_ERR_IMR_ISR = 0x0000963cu;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_BSSID_SRC_CTRL = 0x0000ce4bu;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_CCA_CFG_0 = 0x0000c340u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_CCA_CONTROL = 0x0000c390u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_CH_PAGE_CTRL = 0x00008a04u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_CK_EN = 0x0000c004u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_CK_EN_C1 = 0x0000e004u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_CMAC_ERR_IMR = 0x0000c160u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_CMAC_ERR_IMR_C1 = 0x0000e160u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_CMAC_FUNC_EN = 0x0000c000u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_CMAC_FUNC_EN_C1 = 0x0000e000u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_CPUIO_ERR_IMR = 0x00009840u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_CPU_DISPATCHER_ERR_IMR = 0x00008854u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_CTRL_FLTR = 0x0000ce24u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_CUT_AMSDU_CTRL = 0x00009c40u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_DATA_FLTR = 0x0000ce2cu;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_DLE_CTRL = 0x0000c800u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_DLE_EMPTY0 = 0x00008430u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_DLK_PROTECT_CTL = 0x0000ce02u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_DMAC_CLK_EN = 0x00008404u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_DMAC_ERR_IMR = 0x00008520u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_DMAC_FUNC_EN = 0x00008400u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_GPIO8_15_FUNC_SEL = 0x000002d4u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_GPIO_EXT_CTRL = 0x00000060u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_HALT_C2H_CTRL = 0x00000164u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_HALT_H2C = 0x00000168u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_HALT_H2C_CTRL = 0x00000160u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_HCI_FC_CTRL = 0x00008a00u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_HOST_DISPATCHER_ERR_IMR = 0x00008850u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_LA_ERRFLAG = 0x0000966cu;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_LTR_ACTIVE_LATENCY = 0x0000841cu;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_LTR_CTRL_0 = 0x00008410u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_LTR_CTRL_1 = 0x00008414u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_LTR_IDLE_LATENCY = 0x00008418u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_MAC_LOOPBACK = 0x0000cc20u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_MGNT_FLTR = 0x0000ce28u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_MPDU_PROC = 0x00009c00u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_MPDU_RX_ERR_IMR = 0x00009cf4u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_MPDU_TX_ERR_IMR = 0x00009bf4u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_OTHER_DISPATCHER_ERR_IMR = 0x00008858u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_PHYINFO_ERR_IMR = 0x0000ccfcu;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_PHYREG_SET = 0x00008040u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_PKTIN_ERR_IMR = 0x00009a20u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_PLCP_HDR_FLTR = 0x0000ce04u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_PLE_ERR_IMR = 0x00009038u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_PLE_INI_STATUS = 0x00009100u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_PLE_PKTBUF_CFG = 0x00009008u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_PREBKF_CFG_0 = 0x0000c338u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_PREBKF_CFG_1 = 0x0000c33cu;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_PTCLRPT_FULL_HDL = 0x0000c660u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_PTCLRPT_FULL_HDL_C1 = 0x0000e660u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_PTCL_COMMON_SETTING_0 = 0x0000c600u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_PTCL_FSM_MON = 0x0000c6e8u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_PTCL_IMR0 = 0x0000c6c0u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_PTCL_RRSR1 = 0x0000c090u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_PUB_PAGE_CTRL1 = 0x00008a90u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_PUB_PAGE_CTRL2 = 0x00008a94u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_PUB_PAGE_INFO1 = 0x00008a98u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_PUB_PAGE_INFO2 = 0x00008a9cu;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_PUB_PAGE_INFO3 = 0x00008a8cu;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_RCR = 0x0000ce00u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_RESPBA_CAM_CTRL = 0x0000ce3cu;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_RLSRPT0_CFG0 = 0x00009410u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_RLSRPT0_CFG1 = 0x00009414u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_RMAC_ERR_ISR = 0x0000cef4u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_RSP_CHK_SIG = 0x0000cc00u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_RXDMA_CTRL_0 = 0x0000c804u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_RXTRIG_TEST_USER_2 = 0x0000ccb0u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_RX_FLTR_OPT = 0x0000ce20u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_RX_SR_CTRL = 0x0000ce4au;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_SCHEDULE_ERR_IMR = 0x0000c3e8u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_SCH_EXT_CTRL = 0x0000c3fcu;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_SEC_DEBUG = 0x00009d1cu;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_SEC_DEBUG1 = 0x00009d1cu;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_SEC_ENG_CTRL = 0x00009d00u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_SEC_MPDU_PROC = 0x00009d04u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_SIFS_SETTING = 0x0000c624u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_SPS_DIG_ON_CTRL0 = 0x00000200u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_SS2FINFO_PATH = 0x00009e50u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_SS_CTRL = 0x00009e10u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_STA_SCHEDULER_ERR_IMR = 0x00009ef0u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_SYS_FUNC_EN = 0x00000002u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_SYS_ISO_CTRL_EXTEND = 0x00000080u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_TCR0 = 0x0000ca00u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_TF_FWD = 0x00009c14u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_TMAC_ERR_IMR_ISR = 0x0000ccecu;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_TRXPTCL_RESP_0 = 0x0000cc04u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_TRXPTCL_RRSR_CTL_0 = 0x0000cc08u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_TXD_FIFO_CTRL = 0x0000ca1cu;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_TXPKTCTL_B0_PRELD_CFG0 = 0x00009f48u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_TXPKTCTL_B0_PRELD_CFG1 = 0x00009f4cu;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_TXPKTCTL_B1_PRELD_CFG0 = 0x00009f88u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_TXPKTCTL_B1_PRELD_CFG1 = 0x00009f8cu;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_TXPKTCTL_ERR_IMR_ISR = 0x00009f1cu;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_TXPKTCTL_ERR_IMR_ISR_B1 = 0x00009f2cu;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_TX_SUB_CARRIER_VALUE = 0x0000c088u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_WDE_ERR_IMR = 0x00008c38u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_WDE_INI_STATUS = 0x00008d00u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_WDE_PKTBUF_CFG = 0x00008c08u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_WDRLS_CFG = 0x00009408u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_WDRLS_ERR_IMR = 0x00009430u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_WLRF_CTRL = 0x000002f0u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_WMAC_NAV_CTL = 0x0000cc80u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_WP_PAGE_CTRL1 = 0x00008aa0u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_WP_PAGE_CTRL2 = 0x00008aa4u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_WP_PAGE_INFO1 = 0x00008aa8u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_XTAL_ON_CTRL0 = 0x00000280u;
[[maybe_unused]] inline constexpr std::uint32_t R_BMODE_PDTH_EN_V1 = 0x00004b74u;
[[maybe_unused]] inline constexpr std::uint32_t R_BMODE_PDTH_V1 = 0x00004b64u;
[[maybe_unused]] inline constexpr std::uint32_t R_DCFO_COMP_S0 = 0x0000448cu;
[[maybe_unused]] inline constexpr std::uint32_t R_NHM_CFG = 0x00000c08u;
[[maybe_unused]] inline constexpr std::uint32_t R_NHM_CNT0 = 0x00001a88u;
[[maybe_unused]] inline constexpr std::uint32_t R_NHM_CNT10 = 0x00001a9cu;
[[maybe_unused]] inline constexpr std::uint32_t R_NHM_CNT2 = 0x00001a8cu;
[[maybe_unused]] inline constexpr std::uint32_t R_NHM_CNT4 = 0x00001a90u;
[[maybe_unused]] inline constexpr std::uint32_t R_NHM_CNT6 = 0x00001a94u;
[[maybe_unused]] inline constexpr std::uint32_t R_NHM_CNT8 = 0x00001a98u;
[[maybe_unused]] inline constexpr std::uint32_t R_NHM_TH1 = 0x00000c0cu;
[[maybe_unused]] inline constexpr std::uint32_t R_NHM_TH5 = 0x00000c10u;
[[maybe_unused]] inline constexpr std::uint32_t R_NHM_TH9 = 0x00000c14u;
[[maybe_unused]] inline constexpr std::uint32_t R_PATH0_LNA_INIT = 0x00004668u;
[[maybe_unused]] inline constexpr std::uint32_t R_PATH0_TIA_INIT = 0x00004674u;
[[maybe_unused]] inline constexpr std::uint32_t R_PATH1_LNA_INIT = 0x0000473cu;
[[maybe_unused]] inline constexpr std::uint32_t R_PATH1_TIA_INIT = 0x00004748u;
[[maybe_unused]] inline constexpr std::uint32_t R_SEG0R_PD = 0x0000481cu;
[[maybe_unused]] inline constexpr std::uint32_t SCH_PREBKF_24US = 0x00000018u;
[[maybe_unused]] inline constexpr std::uint32_t SIFS_MACTXEN_T1 = 0x00000047u;
[[maybe_unused]] inline constexpr std::uint32_t SIFS_MACTXEN_T1_V1 = 0x00000041u;
[[maybe_unused]] inline constexpr std::uint32_t SS2F_PATH_WLCPU = 0x0000000au;
[[maybe_unused]] inline constexpr std::uint32_t S_AX_BACAM_RST_ALL = 0x00000002u;
[[maybe_unused]] inline constexpr std::uint32_t S_AX_CTS2S_TH_1K = 0x00000004u;
[[maybe_unused]] inline constexpr std::uint32_t S_AX_CTS2S_TH_SEC_256B = 0x00000001u;
[[maybe_unused]] inline constexpr std::uint32_t S_AX_PTCL_TO_2MS = 0x0000003fu;
[[maybe_unused]] inline constexpr std::uint32_t TCR_UDF_THSD = 0x00000006u;
[[maybe_unused]] inline constexpr std::uint32_t TRXCFG_MPDU_PROC_ACT_FRWD = 0x02a95a95u;
[[maybe_unused]] inline constexpr std::uint32_t TRXCFG_MPDU_PROC_CUT_CTRL = 0x010e05f0u;
[[maybe_unused]] inline constexpr std::uint32_t TRXCFG_MPDU_PROC_TF_FRWD = 0x0000aa55u;
[[maybe_unused]] inline constexpr std::uint32_t TRXCFG_RMAC_CCA_TO = 0x00000020u;
[[maybe_unused]] inline constexpr std::uint32_t TRXCFG_RMAC_DATA_TO = 0x0000000fu;
[[maybe_unused]] inline constexpr std::uint32_t TXDFIFO_HIGH_MCS_THRE = 0x00000007u;
[[maybe_unused]] inline constexpr std::uint32_t TXDFIFO_LOW_MCS_THRE = 0x00000007u;
[[maybe_unused]] inline constexpr std::uint32_t WDE_MGN_INI_RDY = 0x00000003u;
[[maybe_unused]] inline constexpr std::uint32_t WMAC_SPEC_SIFS_CCK = 0x0000000au;
[[maybe_unused]] inline constexpr std::uint32_t WMAC_SPEC_SIFS_OFDM_52A = 0x00000015u;
[[maybe_unused]] inline constexpr std::uint32_t WMAC_SPEC_SIFS_OFDM_52B = 0x00000011u;
[[maybe_unused]] inline constexpr std::uint32_t WMAC_SPEC_SIFS_OFDM_52C = 0x00000011u;
} // namespace axreg

namespace axreg {
// Extra values used by the 8852A MAC path (reg.h/core.h).
[[maybe_unused]] inline constexpr std::uint32_t DEFAULT_AX_RX_FLTR = 0x030044beu;
[[maybe_unused]] inline constexpr std::uint32_t RTW89_RPR_MODE_POH = 0x00000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_APP_LTR_ACT = 0x00000020u;
} // namespace axreg

// Register addresses composed by token pasting in Linux SET_QUOTA macros.
constexpr std::uint32_t kRaxWdeQta0Cfg = 0x8C40;
constexpr std::uint32_t kRaxWdeQta1Cfg = 0x8C44;
constexpr std::uint32_t kRaxWdeQta3Cfg = 0x8C4C;
constexpr std::uint32_t kRaxWdeQta4Cfg = 0x8C50;
constexpr std::uint32_t kRaxPleQta0Cfg = 0x9040;
constexpr std::uint32_t kQuotaMinMask = 0x00000ffFu;
constexpr std::uint32_t kQuotaMaxMask = 0x0fff0000u;

// AX PCIe post-init fields, also used by rtw8852a_dma.cpp.
constexpr std::uint32_t kRaxTxAddrInfoMode = 0x8810;
constexpr std::uint32_t kRaxPktinSetting = 0x9A00;
constexpr std::uint32_t kRaxDmaStop1 = 0x1010;
constexpr std::uint32_t kRaxDmaStop2 = 0x1310;
constexpr std::uint32_t kTxStop1Mask = 0x0007ff00u;
constexpr std::uint32_t kTxStop2All = 0x3u;
constexpr std::uint32_t kStopWpdma = 1u << 19;
constexpr std::uint32_t kStopPcieIo = 1u << 20;
constexpr std::uint32_t kHostAddrInfo8bSel = 1u;
constexpr std::uint32_t kWdAddrInfoLength = 1u << 1;

// from a direct read instead of a variable, and the extraction above does not.
constexpr std::uint32_t kSccRxQta = 356;       // ple_qt4.cma0_dma
constexpr std::uint32_t kSccPlePgSize = 128;  // ple_size0.pge_size
constexpr std::uint32_t kRxMaxLenUnit = 512;
constexpr std::uint32_t kRxSpecMaxLen = 11454 + kRxMaxLenUnit;
constexpr std::uint32_t kRxMpduMaxLen =
    std::min({kSccRxQta, 127u}) * kSccPlePgSize < kRxSpecMaxLen
        ? std::min({kSccRxQta, 127u}) * kSccPlePgSize / kRxMaxLenUnit
        : kRxSpecMaxLen / kRxMaxLenUnit;
static_assert(kRxMpduMaxLen == 23, "8852A SCC RX_MPDU_MAX_LEN field is 23");

// rtw89_mac_size for RTL8852A PCIe SCC (mac.c:1716-1839).
constexpr std::uint32_t kDmacFuncAll = 0xfb7d0000u;
constexpr std::uint32_t kDmacClkAll = 0x0b1f0000u;
constexpr std::uint32_t kCmacFuncAll = 0xf000003fu;
constexpr std::uint32_t kCmacClkAll = 0x4000003fu;

// ---------------------------------------------------------------------------
// Pure default-table vectors for offline self-checks (fw.c:4049-4097).
// ---------------------------------------------------------------------------
using TableDwords = std::array<std::uint32_t, 17>; // H2C_CMC_TBL_LEN 68 bytes
constexpr TableDwords default_cmac_dwords(std::uint8_t mac_id,
                                         bool tx_rpt_enabled) {
  TableDwords words{};
  words[0] = (static_cast<std::uint32_t>(mac_id) & 0x7fu) | (1u << 7);
  words[1] = tx_rpt_enabled ? (1u << 21) : 0u; // SET_CMC_TBL_MGQ_RPT_EN
  words[5] = 0; // TXPWR_MODE=0, DATA_DCM only for an AP-mode vif
  // rtwdev->hal.antenna_tx is zero at core start, so RF_AB=BIT0|BIT1=3 is
  // selected and map_b=1.  NTX_PATH_EN bits19:16, PATH_MAP_B bits23:22.
  words[6] = (3u << 16) | (1u << 22);
  words[7] = 0; // DOPPLER_CTRL=0, TXPWR_TOLERENCE=0
  // Shadow masks written by the SET_CMC_TBL_* helpers.
  words[9] = (1u << 21);                                // MGQ_RPT_EN
  words[13] = 7u << 9;                                  // TXPWR_MODE[11:9]
  words[14] = 0xffff0000u; // paths maps A..D + ANTSEL A..D + NTX_PATH_EN
  words[15] = (0xfu << 24) | (0x3u << 18); // TOLERENCE + DOPPLER_CTRL
  return words;
}

std::array<std::uint8_t, 68> default_cmac_bytes(std::uint8_t mac_id,
                                                 bool tx_rpt_enabled) {
  const auto words = default_cmac_dwords(mac_id, tx_rpt_enabled);
  std::array<std::uint8_t, 68> bytes{};
  for (std::size_t i = 0; i < words.size(); ++i) {
    store_le32(bytes.data() + i * 4, words[i]);
  }
  return bytes;
}

constexpr auto kDefaultCmacZero = default_cmac_dwords(0, false);
static_assert(kDefaultCmacZero[0] == 0x00000080u);
static_assert(kDefaultCmacZero[1] == 0 && kDefaultCmacZero[9] == 0x00200000u);
static_assert(kDefaultCmacZero[6] == 0x00430000u);
static_assert(kDefaultCmacZero[13] == 0x00000e00u);
static_assert(kDefaultCmacZero[14] == 0xffff0000u);
static_assert(kDefaultCmacZero[15] == 0x0f0c0000u);
static_assert(default_cmac_dwords(0, true)[1] == 0x00200000u);

// Generic AX H2C header: fw.h:4778-4786, fw.c:1798-1839.  h2c_seq is per-fw
// and Linux forces REC_ACK when seq%4==0.  type=FWCMD_TYPE_H2C(0).
constexpr std::array<std::uint8_t, 8> build_h2c_header(std::uint8_t seq, bool rec_ack,
                                             bool done_ack, std::uint8_t cat,
                                             std::uint8_t hclass,
                                             std::uint8_t func,
                                             std::size_t payload_len) {
  const std::uint32_t w0 = static_cast<std::uint32_t>(cat & 3u) |
                           (static_cast<std::uint32_t>(hclass & 0x3fu) << 2) |
                           (static_cast<std::uint32_t>(func) << 8) |
                           (static_cast<std::uint32_t>(seq) << 24);
  const std::uint32_t w1 =
      (static_cast<std::uint32_t>(payload_len + 8) & 0x3fffu) |
      (rec_ack ? (1u << 14) : 0u) | (done_ack ? (1u << 15) : 0u);
  std::array<std::uint8_t, 8> bytes{};
  store_le32(bytes.data(), w0);
  store_le32(bytes.data() + 4, w1);
  return bytes;
}

constexpr auto kOfldHeader = build_h2c_header(0, true, true, 1, 9, 0x14, 8);
static_assert(kOfldHeader[0] == 0x25 && kOfldHeader[1] == 0x14 &&
                  kOfldHeader[2] == 0 && kOfldHeader[3] == 0,
              "set_ofld_cfg seq0: cat=1 class=9 func=0x14");
static_assert(kOfldHeader[4] == 0x10 && kOfldHeader[5] == 0xc0,
              "set_ofld_cfg: total_len=16, forced REC_ACK|DONE_ACK");
constexpr auto kCmacHeader = build_h2c_header(1, false, true, 1, 5, 2, 68);
static_assert(kCmacHeader[0] == 0x15 && kCmacHeader[1] == 0x02 &&
                  kCmacHeader[2] == 0x00 && kCmacHeader[3] == 0x01 &&
                  kCmacHeader[4] == 0x4c && kCmacHeader[5] == 0x80,
              "default cmac seq1: class=5 func=2, total_len=76, DONE_ACK");

struct MacState {
  std::uint32_t bb_sys_func = 0;
  std::uint32_t bb_wlrf = 0;
  std::uint32_t dmac_func = 0;
  std::uint32_t dmac_clk = 0;
  std::uint32_t cmac_func = 0;
  std::uint32_t cmac_clk = 0;
  std::uint32_t hci_fc = 0;
  std::uint32_t ch_page = 0;
  std::uint32_t ss_ctrl = 0;
  std::uint32_t dma_stop1 = 0;
  std::uint32_t dma_stop2 = 0;
};

} // namespace

struct Rtw8852aMac::Impl {
  Impl(Rtw89Proxy& device, Rtw8852aDma& downloader, std::uint8_t chip_cv)
      : proxy(device), dma(downloader), cv(chip_cv) {}

  Rtw89Proxy& proxy;
  Rtw8852aDma& dma;
  std::uint8_t cv = 0;
  std::function<void(const std::string&)> log;
  bool bb_rf_enabled = false;
  bool sys_inited = false;
  bool trx_inited = false;
  bool post_inited = false;
  bool core_started = false;
  bool tables_sent = false;
  std::uint8_t h2c_seq = 0;
  std::uint64_t h2c_sent = 0;
  std::uint64_t done_acks = 0;
  std::uint64_t rec_acks = 0;
  std::uint64_t c2h_other = 0;
  MacState state;

  bool rd32(std::uint32_t address, std::uint32_t& value, std::string& error,
            const char* what);
  bool wr32(std::uint32_t address, std::uint32_t value, std::string& error,
            const char* what);
  bool set32(std::uint32_t address, std::uint32_t bits, std::string& error,
             const char* what);
  bool clr32(std::uint32_t address, std::uint32_t bits, std::string& error,
             const char* what);
  bool wr16(std::uint32_t address, std::uint16_t value, std::string& error,
            const char* what);
  bool rd16(std::uint32_t address, std::uint16_t& value, std::string& error,
            const char* what);
  bool wr8(std::uint32_t address, std::uint8_t value, std::string& error,
           const char* what);
  bool rd8(std::uint32_t address, std::uint8_t& value, std::string& error,
           const char* what);
  bool set8(std::uint32_t address, std::uint8_t bits, std::string& error,
            const char* what);
  bool clr8(std::uint32_t address, std::uint8_t bits, std::string& error,
            const char* what);
  bool set16(std::uint32_t address, std::uint16_t bits, std::string& error,
             const char* what);
  bool rmw32(std::uint32_t address, std::uint32_t mask, std::uint32_t raw_bits,
             std::string& error, const char* what);
  bool mask32(std::uint32_t address, std::uint32_t mask, std::uint32_t value,
              std::string& error, const char* what);
  bool rmw16(std::uint32_t address, std::uint16_t mask, std::uint16_t raw_bits,
             std::string& error, const char* what);
  bool mask16(std::uint32_t address, std::uint16_t mask, std::uint16_t value,
              std::string& error, const char* what);
  bool mask8(std::uint32_t address, std::uint8_t mask, std::uint8_t value,
             std::string& error, const char* what);
  bool poll_field32(std::uint32_t address, std::uint32_t mask,
                    std::uint32_t expected, std::chrono::milliseconds timeout,
                    const char* what, std::string& error);
  bool require_dmac(std::string& error, const char* what);
  bool require_cmac(std::string& error, const char* what);

  bool enable_bb_rf(std::string& error);
  bool sys_init(std::string& error);
  bool dle_init_scc(std::string& error);
  bool hfc_init_scc(std::string& error);
  bool sta_sch_init(std::string& error);
  bool mpdu_proc_init(std::string& error);
  bool sec_eng_init(std::string& error);
  bool dmac_init(std::string& error);
  bool cmac_init(std::string& error);
  bool enable_imr(std::string& error);
  bool err_imr_ctrl(std::string& error);
  bool set_host_rpr(std::string& error);
  bool trx_init(std::string& error);
  bool pci_post_init(std::string& error);
  bool fw_send_all_early_h2c(std::string& error);
  bool send_generic_h2c(std::uint8_t hclass, std::uint8_t func,
                        std::span<const std::uint8_t> payload, bool done_ack,
                        const char* what, std::string& error);
  bool wait_done_ack(std::uint8_t seq, std::uint8_t cat, std::uint8_t hclass,
                     std::uint8_t func, std::string& error);
  bool send_set_ofld_cfg(std::string& error);
};

bool Rtw8852aMac::Impl::rd32(std::uint32_t address, std::uint32_t& value,
                             std::string& error, const char* what) {
  value = proxy.read32(address);
  if (proxy.failed()) {
    error = std::string(what) + ": read " + hex32(address) + " failed";
    return false;
  }
  return true;
}

bool Rtw8852aMac::Impl::wr32(std::uint32_t address, std::uint32_t value,
                             std::string& error, const char* what) {
  if (!proxy.write32(address, value)) {
    error = std::string(what) + ": write " + hex32(address) + "=" + hex32(value) +
            " failed";
    return false;
  }
  return true;
}

bool Rtw8852aMac::Impl::set32(std::uint32_t address, std::uint32_t bits,
                              std::string& error, const char* what) {
  if (!proxy.set32(address, bits)) {
    error = std::string(what) + ": set bits " + hex32(bits) + " at " +
            hex32(address) + " failed";
    return false;
  }
  return true;
}

bool Rtw8852aMac::Impl::clr32(std::uint32_t address, std::uint32_t bits,
                              std::string& error, const char* what) {
  if (!proxy.clear32(address, bits)) {
    error = std::string(what) + ": clear bits " + hex32(bits) + " at " +
            hex32(address) + " failed";
    return false;
  }
  return true;
}

bool Rtw8852aMac::Impl::rd16(std::uint32_t address, std::uint16_t& value,
                             std::string& error, const char* what) {
  value = proxy.read16(address);
  if (proxy.failed()) {
    error = std::string(what) + ": 16-bit read " + hex32(address) + " failed";
    return false;
  }
  return true;
}

bool Rtw8852aMac::Impl::wr16(std::uint32_t address, std::uint16_t value,
                             std::string& error, const char* what) {
  if (!proxy.write16(address, value)) {
    error = std::string(what) + ": 16-bit write " + hex32(address) + " failed";
    return false;
  }
  return true;
}

bool Rtw8852aMac::Impl::rd8(std::uint32_t address, std::uint8_t& value,
                            std::string& error, const char* what) {
  value = proxy.read8(address);
  if (proxy.failed()) {
    error = std::string(what) + ": 8-bit read " + hex32(address) + " failed";
    return false;
  }
  return true;
}

bool Rtw8852aMac::Impl::wr8(std::uint32_t address, std::uint8_t value,
                            std::string& error, const char* what) {
  if (!proxy.write8(address, value)) {
    error = std::string(what) + ": 8-bit write " + hex32(address) + " failed";
    return false;
  }
  return true;
}

bool Rtw8852aMac::Impl::set8(std::uint32_t address, std::uint8_t bits,
                             std::string& error, const char* what) {
  std::uint8_t value = 0;
  if (!rd8(address, value, error, what)) return false;
  return wr8(address, static_cast<std::uint8_t>(value | bits), error, what);
}

bool Rtw8852aMac::Impl::clr8(std::uint32_t address, std::uint8_t bits,
                             std::string& error, const char* what) {
  std::uint8_t value = 0;
  if (!rd8(address, value, error, what)) return false;
  return wr8(address, static_cast<std::uint8_t>(value & ~bits), error, what);
}

bool Rtw8852aMac::Impl::set16(std::uint32_t address, std::uint16_t bits,
                              std::string& error, const char* what) {
  if (!proxy.set16(address, bits)) {
    error = std::string(what) + ": 16-bit set " + hex32(address) + " failed";
    return false;
  }
  return true;
}

bool Rtw8852aMac::Impl::rmw32(std::uint32_t address, std::uint32_t mask,
                              std::uint32_t raw_bits, std::string& error,
                              const char* what) {
  std::uint32_t old = 0;
  if (!rd32(address, old, error, what)) return false;
  return wr32(address, (old & ~mask) | (raw_bits & mask), error, what);
}

bool Rtw8852aMac::Impl::mask32(std::uint32_t address, std::uint32_t mask,
                               std::uint32_t value, std::string& error,
                               const char* what) {
  return rmw32(address, mask, field(value, mask), error, what);
}

bool Rtw8852aMac::Impl::rmw16(std::uint32_t address, std::uint16_t mask,
                              std::uint16_t raw_bits, std::string& error,
                              const char* what) {
  std::uint16_t old = 0;
  if (!rd16(address, old, error, what)) return false;
  return wr16(address, static_cast<std::uint16_t>((old & ~mask) | (raw_bits & mask)),
              error, what);
}

bool Rtw8852aMac::Impl::mask16(std::uint32_t address, std::uint16_t mask,
                               std::uint16_t value, std::string& error,
                               const char* what) {
  return rmw16(address, mask, static_cast<std::uint16_t>(field(value, mask)), error,
               what);
}

bool Rtw8852aMac::Impl::mask8(std::uint32_t address, std::uint8_t mask,
                              std::uint8_t value, std::string& error,
                              const char* what) {
  std::uint8_t old = 0;
  if (!rd8(address, old, error, what)) return false;
  return wr8(address,
             static_cast<std::uint8_t>((old & ~mask) | field(value, mask)), error,
             what);
}

bool Rtw8852aMac::Impl::poll_field32(std::uint32_t address, std::uint32_t mask,
                                     std::uint32_t expected,
                                     std::chrono::milliseconds timeout,
                                     const char* what, std::string& error) {
  const auto deadline = std::chrono::steady_clock::now() + timeout;
  std::uint32_t value = 0;
  do {
    if (!rd32(address, value, error, what)) return false;
    if ((value & mask) == (expected & mask)) return true;
    std::this_thread::sleep_for(1ms);
  } while (std::chrono::steady_clock::now() < deadline);
  error = std::string(what) + " timeout: " + hex32(address) + "=" + hex32(value) +
          " mask=" + hex32(mask) + " expected=" + hex32(expected);
  return false;
}

bool Rtw8852aMac::Impl::require_dmac(std::string& error, const char* what) {
  std::uint32_t value = 0;
  if (!rd32(axreg::R_AX_DMAC_FUNC_EN, value, error, what)) return false;
  if (!(value & axreg::B_AX_DMAC_FUNC_EN)) {
    error = std::string(what) + ": DMAC function is not enabled (" +
            hex32(value) + ")";
    return false;
  }
  return true;
}

bool Rtw8852aMac::Impl::require_cmac(std::string& error, const char* what) {
  std::uint32_t value = 0;
  if (!rd32(axreg::R_AX_CMAC_FUNC_EN, value, error, what)) return false;
  if (!(value & axreg::B_AX_CMAC_EN)) {
    error = std::string(what) + ": CMAC0 function is not enabled (" +
            hex32(value) + ")";
    return false;
  }
  return true;
}

bool Rtw8852aMac::Impl::enable_bb_rf(std::string& error) {
  // mac.c:4287-4298 rtw89_mac_enable_bb_rf (rtw8852a.c:2278 chip op).
  // MB/BB blocks were not enabled by the firmware-only M2 path.
  if (!set8(axreg::R_AX_SYS_FUNC_EN,
            static_cast<std::uint8_t>(axreg::B_AX_FEN_BBRSTB |
                                      axreg::B_AX_FEN_BB_GLB_RSTN),
            error, "BB reset release")
      || !set32(axreg::R_AX_WLRF_CTRL,
                axreg::B_AX_WLRF1_CTRL_7 | axreg::B_AX_WLRF1_CTRL_1 |
                    axreg::B_AX_WLRF_CTRL_7 | axreg::B_AX_WLRF_CTRL_1,
                error, "WL/RF block enable")
      || !set8(axreg::R_AX_PHYREG_SET,
               static_cast<std::uint8_t>(axreg::PHYREG_SET_ALL_CYCLE), error,
               "PHY register cycle enable"))
    return false;
  bb_rf_enabled = true;
  return true;
}

bool Rtw8852aMac::Impl::sys_init(std::string& error) {
  // mac.c:1609-1712: rtw89_mac_sys_init_ax -> dmac_func_en_ax,
  // cmac_func_en_ax(MAC0,true), chip_func_en_ax.  RTL8852C / 8852BT branches
  // (extra DMAC bits, SEC clock, CMAC1) do not apply to RTL8852A.
  if (!wr32(axreg::R_AX_DMAC_FUNC_EN, kDmacFuncAll, error, "DMAC func enable") ||
      !wr32(axreg::R_AX_DMAC_CLK_EN, kDmacClkAll, error, "DMAC clock enable"))
    return false;
  if (!set32(axreg::R_AX_CK_EN, kCmacClkAll, error, "CMAC0 clock enable") ||
      !set32(axreg::R_AX_CMAC_FUNC_EN, kCmacFuncAll, error, "CMAC0 func enable"))
    return false;
  if (!set32(axreg::R_AX_SPS_DIG_ON_CTRL0, axreg::B_AX_OCP_L1_MASK, error,
             "chip func: OCP L1"))
    return false;
  if (!require_dmac(error, "sys_init") || !require_cmac(error, "sys_init"))
    return false;
  sys_inited = true;
  return true;
}

bool Rtw8852aMac::Impl::dle_init_scc(std::string& error) {
  // rtw89_mac_dle_init(SCC,INVALID) after firmware: mac.c:2274-2347 uses
  // rtw8852a_dle_mem_pcie[SCC] = {wde_size0,ple_size0,wde_qt0,wde_qt0,
  // ple_qt4,ple_qt5}.  This deliberately replaces the DLFW layout installed
  // by M2; both WDE and PLE are disabled while their memory map is changed.
  if (!clr32(axreg::R_AX_DMAC_FUNC_EN,
             axreg::B_AX_DLE_WDE_EN | axreg::B_AX_DLE_PLE_EN, error,
             "DLE disable")
      || !set32(axreg::R_AX_DMAC_CLK_EN,
                axreg::B_AX_DLE_WDE_CLK_EN | axreg::B_AX_DLE_PLE_CLK_EN, error,
                "DLE clocks"))
    return false;

  // dle_mix_cfg_ax (mac.c:2092-2148).
  constexpr std::uint32_t kPktBufMask =
      axreg::B_AX_WDE_PAGE_SEL_MASK | axreg::B_AX_WDE_START_BOUND_MASK |
      axreg::B_AX_WDE_FREE_PAGE_NUM_MASK;
  // wde_size0 = {PG_64, lnk 4095, unlnk 1}; WDE START_BOUND starts at 0 and
  // its free-page field is lnk_pge_num=4095 (PAGE_SEL_64=0).
  if (!rmw32(axreg::R_AX_WDE_PKTBUF_CFG, kPktBufMask,
             field(4095, axreg::B_AX_WDE_FREE_PAGE_NUM_MASK), error,
             "SCC WDE packet buffer"))
    return false;
  // PLE bound = (WDE lnk+unlnk)*WDE page size / DLE_BOUND_UNIT(8192)
  //           = (4095+1)*64/8192 = 32.  ple_size0={PG_128,lnk1520,unlnk16}.
  constexpr std::uint32_t kPleBound = (4095u + 1u) * 64u / 8192u;
  static_assert(kPleBound == 32);
  if (!rmw32(axreg::R_AX_PLE_PKTBUF_CFG, kPktBufMask,
             field(1, axreg::B_AX_PLE_PAGE_SEL_MASK) |
                 field(kPleBound, axreg::B_AX_PLE_START_BOUND_MASK) |
                 field(1520, axreg::B_AX_PLE_FREE_PAGE_NUM_MASK),
             error, "SCC PLE packet buffer"))
    return false;

  // wde_quota_cfg_ax: min=max=wde_qt0={hif3792,wcpu196,pkt_in0,cpu_io107}.
  // No ext_wde_min_qt_wcpu because ext_mode is INVALID for trx_init_ax.
  constexpr std::array<std::pair<std::uint32_t, std::uint16_t>, 4> wde{{
      {kRaxWdeQta0Cfg, 3792}, {kRaxWdeQta1Cfg, 196}, {kRaxWdeQta3Cfg, 0},
      {kRaxWdeQta4Cfg, 107}}};
  for (const auto& [address, quota] : wde) {
    const std::uint32_t value = field(quota, kQuotaMinMask) |
                                field(quota, kQuotaMaxMask);
    if (!wr32(address, value, error, "SCC WDE quota")) return false;
  }
  // ple_quota_cfg_ax: min=ple_qt4, max=ple_qt5 (11 entries written).
  constexpr std::array<std::uint16_t, 11> pleMin{
      264, 0, 16, 20, 26, 13, 356, 0, 32, 40, 8};
  constexpr std::array<std::uint16_t, 11> pleMax{
      264, 0, 32, 20, 64, 13, 1101, 0, 64, 128, 120};
  for (std::uint32_t i = 0; i < pleMin.size(); ++i) {
    const std::uint32_t value = field(pleMin[i], kQuotaMinMask) |
                                field(pleMax[i], kQuotaMaxMask);
    if (!wr32(kRaxPleQta0Cfg + i * 4, value, error, "SCC PLE quota")) return false;
  }
  if (!set32(axreg::R_AX_DMAC_FUNC_EN,
             axreg::B_AX_DLE_WDE_EN | axreg::B_AX_DLE_PLE_EN, error,
             "DLE enable"))
    return false;
  if (!poll_field32(axreg::R_AX_WDE_INI_STATUS, 0x3u, 0x3u, 500ms,
                    "SCC WDE ready", error)
      || !poll_field32(axreg::R_AX_PLE_INI_STATUS, 0x3u, 0x3u, 500ms,
                       "SCC PLE ready", error))
    return false;
  return true;
}

bool Rtw8852aMac::Impl::hfc_init_scc(std::string& error) {
  // rtw8852a_hfc_param_ini_pcie[QTA_SCC] + rtw89_mac_hfc_init(reset=true,
  // en=true,h2c_en=true), mac.c:1194-1241, with page regs rtw8852a_page_regs.
  if (!require_dmac(error, "HFC init")) return false;
  if (!clr32(axreg::R_AX_HCI_FC_CTRL,
             axreg::B_AX_HCI_FC_EN | axreg::B_AX_HCI_FC_CH12_EN, error,
             "HFC function disable"))
    return false;

  struct Channel {
    std::uint16_t min;
    std::uint16_t max;
    std::uint8_t group;
  };
  // rtw8852a_hfc_chcfg_pcie (rtw8852a.c:20-34), ACH0..B1HI.
  constexpr std::array<Channel, 12> channels{{
      {128, 1896, 0}, {128, 1896, 0}, {128, 1896, 0}, {128, 1896, 0},
      {128, 1896, 1}, {128, 1896, 1}, {128, 1896, 1}, {128, 1896, 1},
      {32, 1896, 0},  {128, 1896, 0}, {32, 1896, 1},  {128, 1896, 1}}};
  for (std::uint32_t ch = 0; ch < channels.size(); ++ch) {
    const auto& channel = channels[ch];
    // hfc_ch_ctrl: MIN_PG[12:0], MAX_PG[28:16], GRP bit31.
    const std::uint32_t value =
        field(channel.min, axreg::B_AX_MIN_PG_MASK) |
        field(channel.max, axreg::B_AX_MAX_PG_MASK) |
        (channel.group ? axreg::B_AX_GRP : 0u);
    if (!wr32(axreg::R_AX_ACH0_PAGE_CTRL + ch * 4, value, error,
              "HFC channel page control"))
      return false;
  }
  // rtw8852a_hfc_pubcfg_pcie = {g0 1896,g1 1896,pub_max3792,wp_thrd0}.
  if (!wr32(axreg::R_AX_PUB_PAGE_CTRL1,
            field(1896, axreg::B_AX_PUBPG_G0_MASK) |
                field(1896, axreg::B_AX_PUBPG_G1_MASK),
            error, "HFC public page control")
      || !wr32(axreg::R_AX_WP_PAGE_CTRL2, field(0, axreg::B_AX_WP_THRD_MASK),
               error, "HFC WP threshold"))
    return false;

  // hfc_mix_cfg_ax with rtw89_mac_size.hfc_preccfg_pcie
  // = {ch011_prec2,h2c_prec40,wp_prec0,0,ch011_full1,h2c_full0,wp_full0,0}
  // and mode RTW89_HCIFC_POH=0.
  if (!wr32(axreg::R_AX_CH_PAGE_CTRL,
            field(2, axreg::B_AX_PREC_PAGE_CH011_MASK) |
                field(40, axreg::B_AX_PREC_PAGE_CH12_MASK),
            error, "HFC page precedence")
      || !wr32(axreg::R_AX_PUB_PAGE_CTRL2, field(3792, axreg::B_AX_PUBPG_ALL_MASK),
               error, "HFC public page max")
      || !wr32(axreg::R_AX_WP_PAGE_CTRL1, 0, error, "HFC WP page precedence"))
    return false;
  constexpr std::uint32_t kFcMasks =
      axreg::B_AX_HCI_FC_MODE_MASK | axreg::B_AX_HCI_FC_WD_FULL_COND_MASK |
      axreg::B_AX_HCI_FC_CH12_FULL_COND_MASK |
      axreg::B_AX_HCI_FC_WP_CH07_FULL_COND_MASK |
      axreg::B_AX_HCI_FC_WP_CH811_FULL_COND_MASK;
  constexpr std::uint32_t kFcBits =
      field(0, axreg::B_AX_HCI_FC_MODE_MASK) |
      field(1, axreg::B_AX_HCI_FC_WD_FULL_COND_MASK);
  if (!rmw32(axreg::R_AX_HCI_FC_CTRL, kFcMasks, kFcBits, error,
             "HFC mix config")
      || !set32(axreg::R_AX_HCI_FC_CTRL,
                axreg::B_AX_HCI_FC_EN | axreg::B_AX_HCI_FC_CH12_EN, error,
                "HFC function enable"))
    return false;
  std::this_thread::sleep_for(1ms); // Linux udelay(10)

  // rtw89_hfc_upd_ch_info / upd_mix_info.  Values are readback/diagnostic on
  // 8852A (hfc_pub_info_chk deliberately accepts this chip's accounting).
  for (std::uint32_t ch = 0; ch < channels.size(); ++ch) {
    std::uint32_t info = 0;
    if (!rd32(axreg::R_AX_ACH0_PAGE_INFO + ch * 4, info, error,
              "HFC channel page info"))
      return false;
  }
  for (const std::uint32_t address :
       {axreg::R_AX_PUB_PAGE_INFO1, axreg::R_AX_PUB_PAGE_INFO2,
        axreg::R_AX_PUB_PAGE_INFO3, axreg::R_AX_WP_PAGE_INFO1}) {
    std::uint32_t info = 0;
    if (!rd32(address, info, error, "HFC public page info")) return false;
  }
  if (!rd32(axreg::R_AX_HCI_FC_CTRL, state.hci_fc, error, "HFC final FC") ||
      !rd32(axreg::R_AX_CH_PAGE_CTRL, state.ch_page, error, "HFC final CH page"))
    return false;
  return true;
}

bool Rtw8852aMac::Impl::sta_sch_init(std::string& error) {
  // mac.c:2425-2456 sta_sch_init_ax.  _patch_ss2f_path is a no-op on 8852A.
  if (!require_dmac(error, "STA scheduler") ||
      !set8(axreg::R_AX_SS_CTRL, static_cast<std::uint8_t>(axreg::B_AX_SS_EN),
            error, "STA scheduler enable"))
    return false;
  if (!poll_field32(axreg::R_AX_SS_CTRL, axreg::B_AX_SS_INIT_DONE_1,
                    axreg::B_AX_SS_INIT_DONE_1, 500ms,
                    "STA scheduler init done", error))
    return false;
  if (!set32(axreg::R_AX_SS_CTRL, axreg::B_AX_SS_WARM_INIT_FLG, error,
             "STA scheduler warm init flag")
      || !clr32(axreg::R_AX_SS_CTRL, axreg::B_AX_SS_NONEMPTY_SS2FINFO_EN, error,
                "STA scheduler SS2F info"))
    return false;
  return rd32(axreg::R_AX_SS_CTRL, state.ss_ctrl, error, "STA scheduler readback");
}

bool Rtw8852aMac::Impl::mpdu_proc_init(std::string& error) {
  // mac.c:2458-2477 mpdu_proc_init_ax.
  if (!require_dmac(error, "MPDU proc")) return false;
  if (!wr32(axreg::R_AX_ACTION_FWD0, axreg::TRXCFG_MPDU_PROC_ACT_FRWD, error,
            "MPDU action forward")
      || !wr32(axreg::R_AX_TF_FWD, axreg::TRXCFG_MPDU_PROC_TF_FRWD, error,
               "MPDU trigger forward")
      || !set32(axreg::R_AX_MPDU_PROC,
                axreg::B_AX_APPEND_FCS | axreg::B_AX_A_ICV_ERR, error,
                "MPDU append FCS/ICV error")
      || !wr32(axreg::R_AX_CUT_AMSDU_CTRL, axreg::TRXCFG_MPDU_PROC_CUT_CTRL,
               error, "MPDU AMSDU cut"))
    return false;
  return true;
}

bool Rtw8852aMac::Impl::sec_eng_init(std::string& error) {
  // mac.c:2479-2519 sec_eng_init_ax, RTL8852A branch.
  if (!require_dmac(error, "security engine")) return false;
  std::uint32_t value = 0;
  if (!rd32(axreg::R_AX_SEC_ENG_CTRL, value, error, "security engine ctrl"))
    return false;
  value |= axreg::B_AX_CLK_EN_CGCMP | axreg::B_AX_CLK_EN_WAPI |
           axreg::B_AX_CLK_EN_WEP_TKIP | axreg::B_AX_SEC_TX_ENC |
           axreg::B_AX_SEC_RX_DEC | axreg::B_AX_MC_DEC | axreg::B_AX_BC_DEC;
  value &= ~axreg::B_AX_TX_PARTIAL_MODE; // RTL8852A
  if (!wr32(axreg::R_AX_SEC_ENG_CTRL, value, error, "security engine ctrl"))
    return false;
  std::uint32_t sec = 0;
  if (!rd32(axreg::R_AX_SEC_MPDU_PROC, sec, error, "security MPDU option"))
    return false;
  sec |= axreg::B_AX_APPEND_ICV | axreg::B_AX_APPEND_MIC;
  return wr32(axreg::R_AX_SEC_MPDU_PROC, sec, error, "security MPDU option");
}

bool Rtw8852aMac::Impl::dmac_init(std::string& error) {
  // mac.c:2521-2562 dmac_init_ax.  rtw89_mac_preload_init is explicitly a
  // no-op for RTL8852A (mac.c:2399-2405); the SCC DLE/HFC below are the real
  // post-firmware replacement for M2's QTA_DLFW minimal setup.
  if (!dle_init_scc(error)) {
    error = "DMAC init: DLE(SCC): " + error;
    return false;
  }
  if (!hfc_init_scc(error)) {
    error = "DMAC init: HFC(SCC): " + error;
    return false;
  }
  if (!sta_sch_init(error)) {
    error = "DMAC init: " + error;
    return false;
  }
  if (!mpdu_proc_init(error)) {
    error = "DMAC init: " + error;
    return false;
  }
  if (!sec_eng_init(error)) {
    error = "DMAC init: " + error;
    return false;
  }
  return true;
}

bool Rtw8852aMac::Impl::cmac_init(std::string& error) {
  // mac.c:3093-3180 cmac_init_ax(MAC0).  All reg_by_idx(...MAC0) are direct
  // register addresses; only MAC0/SCC is initialized in this milestone.
  if (!require_cmac(error, "CMAC0 init")) return false;

  // scheduler_init_ax (mac.c:2591-2627), RTL8852A branch (not 885xb/C).
  if (!mask32(axreg::R_AX_PREBKF_CFG_1, axreg::B_AX_SIFS_MACTXEN_T1_MASK,
              axreg::SIFS_MACTXEN_T1, error, "CMAC0 scheduler SIFS")
      || !clr32(axreg::R_AX_CCA_CFG_0, axreg::B_AX_BTCCA_EN, error,
                "CMAC0 scheduler BTCCA")
      || !mask32(axreg::R_AX_PREBKF_CFG_0, axreg::B_AX_PREBKF_TIME_MASK,
                 axreg::SCH_PREBKF_24US, error, "CMAC0 scheduler pre-buckoff"))
    return false;

  // addr_cam_init_ax (mac.c:2564-2589): 127-entry range, clear, enable, poll.
  std::uint32_t value = 0;
  if (!rd32(axreg::R_AX_ADDR_CAM_CTRL, value, error, "CMAC0 address CAM"))
    return false;
  value |= field(0x7f, axreg::B_AX_ADDR_CAM_RANGE_MASK) |
           axreg::B_AX_ADDR_CAM_CLR | axreg::B_AX_ADDR_CAM_EN;
  if (!wr32(axreg::R_AX_ADDR_CAM_CTRL, value, error, "CMAC0 address CAM")) return false;
  {
    const auto deadline = std::chrono::steady_clock::now() + 500ms;
    std::uint16_t cam = 0;
    do {
      if (!rd16(axreg::R_AX_ADDR_CAM_CTRL, cam, error, "CMAC0 address CAM clear"))
        return false;
      if (!(cam & axreg::B_AX_ADDR_CAM_CLR)) break;
      std::this_thread::sleep_for(1ms);
    } while (std::chrono::steady_clock::now() < deadline);
    if (cam & axreg::B_AX_ADDR_CAM_CLR) {
      error = "CMAC0 address CAM clear timeout: " + hex32(cam);
      return false;
    }
  }

  // rx_fltr_init_ax (mac.c:2692-2718): management/control/data to host;
  // DEFAULT_AX_RX_FLTR (reg.h:3348) and PLCP CRC/parity checks.
  if (!wr32(axreg::R_AX_MGNT_FLTR, axreg::RX_FLTR_FRAME_TO_HOST, error,
            "CMAC0 management filter")
      || !wr32(axreg::R_AX_CTRL_FLTR, axreg::RX_FLTR_FRAME_TO_HOST, error,
               "CMAC0 control filter")
      || !wr32(axreg::R_AX_DATA_FLTR, axreg::RX_FLTR_FRAME_TO_HOST, error,
               "CMAC0 data filter")
      || !wr32(axreg::R_AX_RX_FLTR_OPT, axreg::DEFAULT_AX_RX_FLTR, error,
               "CMAC0 RX filter options"))
    return false;
  constexpr std::uint32_t kPlcpFilter =
      axreg::B_AX_CCK_CRC_CHK | axreg::B_AX_CCK_SIG_CHK |
      axreg::B_AX_LSIG_PARITY_CHK_EN | axreg::B_AX_SIGA_CRC_CHK |
      axreg::B_AX_VHT_SU_SIGB_CRC_CHK | axreg::B_AX_VHT_MU_SIGB_CRC_CHK |
      axreg::B_AX_HE_SIGB_CRC_CHK;
  static_assert(kPlcpFilter == 0x7f);
  if (!wr16(axreg::R_AX_PLCP_HDR_FLTR, static_cast<std::uint16_t>(kPlcpFilter),
            error, "CMAC0 PLCP header filter"))
    return false;

  // cca_ctrl_init_ax (mac.c:2758-2792) + _patch_dis_resp_chk 8852A path.
  if (!rd32(axreg::R_AX_CCA_CONTROL, value, error, "CMAC0 CCA control")) return false;
  value |= axreg::B_AX_TB_CHK_BASIC_NAV | axreg::B_AX_TB_CHK_BTCCA |
           axreg::B_AX_TB_CHK_EDCCA | axreg::B_AX_TB_CHK_CCA_P20 |
           axreg::B_AX_SIFS_CHK_BTCCA | axreg::B_AX_SIFS_CHK_CCA_P20 |
           axreg::B_AX_CTN_CHK_INTRA_NAV | axreg::B_AX_CTN_CHK_BASIC_NAV |
           axreg::B_AX_CTN_CHK_BTCCA | axreg::B_AX_CTN_CHK_EDCCA |
           axreg::B_AX_CTN_CHK_CCA_S80 | axreg::B_AX_CTN_CHK_CCA_S40 |
           axreg::B_AX_CTN_CHK_CCA_S20 | axreg::B_AX_CTN_CHK_CCA_P20;
  value &= ~(axreg::B_AX_TB_CHK_TX_NAV | axreg::B_AX_TB_CHK_CCA_S80 |
             axreg::B_AX_TB_CHK_CCA_S40 | axreg::B_AX_TB_CHK_CCA_S20 |
             axreg::B_AX_SIFS_CHK_CCA_S80 | axreg::B_AX_SIFS_CHK_CCA_S40 |
             axreg::B_AX_SIFS_CHK_CCA_S20 | axreg::B_AX_CTN_CHK_TXNAV |
             axreg::B_AX_SIFS_CHK_EDCCA);
  if (!wr32(axreg::R_AX_CCA_CONTROL, value, error, "CMAC0 CCA control")) return false;
  constexpr std::uint32_t kRspChkNav = axreg::B_AX_RSP_CHK_TXNAV |
                                       axreg::B_AX_RSP_CHK_INTRA_NAV |
                                       axreg::B_AX_RSP_CHK_BASIC_NAV;
  constexpr std::uint32_t kRspChkCca =
      axreg::B_AX_RSP_CHK_SEC_CCA_80 | axreg::B_AX_RSP_CHK_SEC_CCA_40 |
      axreg::B_AX_RSP_CHK_SEC_CCA_20 | axreg::B_AX_RSP_CHK_BTCCA |
      axreg::B_AX_RSP_CHK_EDCCA | axreg::B_AX_RSP_CHK_CCA;
  if (!clr32(axreg::R_AX_RSP_CHK_SIG, kRspChkNav, error,
             "CMAC0 response NAV checks")
      || !clr32(axreg::R_AX_TRXPTCL_RESP_0, kRspChkCca, error,
                "CMAC0 response CCA checks"))
    return false;

  // nav_ctrl_init_ax / spatial_reuse_init_ax / tmac_init_ax.
  if (!set32(axreg::R_AX_WMAC_NAV_CTL,
             axreg::B_AX_WMAC_PLCP_UP_NAV_EN | axreg::B_AX_WMAC_TF_UP_NAV_EN |
                 axreg::B_AX_WMAC_NAV_UPPER_EN,
             error, "CMAC0 NAV enable")
      || !mask32(axreg::R_AX_WMAC_NAV_CTL, axreg::B_AX_WMAC_NAV_UPPER_MASK,
                 axreg::NAV_25MS, error, "CMAC0 NAV upper")
      || !clr8(axreg::R_AX_RX_SR_CTRL,
               static_cast<std::uint8_t>(axreg::B_AX_SR_EN), error,
               "CMAC0 spatial reuse")
      || !set8(axreg::R_AX_BSSID_SRC_CTRL,
               static_cast<std::uint8_t>(axreg::B_AX_PLCP_SRC_EN), error,
               "CMAC0 BSSID source")
      || !clr32(axreg::R_AX_MAC_LOOPBACK, axreg::B_AX_MACLBK_EN, error,
                "CMAC0 MAC loopback")
      || !mask32(axreg::R_AX_TCR0, axreg::B_AX_TCR_UDF_THSD_MASK,
                 axreg::TCR_UDF_THSD, error, "CMAC0 TCR underflow threshold")
      || !mask32(axreg::R_AX_TXD_FIFO_CTRL,
                 axreg::B_AX_TXDFIFO_HIGH_MCS_THRE_MASK,
                 axreg::TXDFIFO_HIGH_MCS_THRE, error, "CMAC0 TXDFIFO high")
      || !mask32(axreg::R_AX_TXD_FIFO_CTRL,
                 axreg::B_AX_TXDFIFO_LOW_MCS_THRE_MASK,
                 axreg::TXDFIFO_LOW_MCS_THRE, error, "CMAC0 TXDFIFO low"))
    return false;

  // trxptcl_init_ax (mac.c:2856-2917), RTL8852A SIFS values and RRSR config
  // rtw8852a_rrsr_cfgs (rtw8852a.c:565): ref_rate=0 in mask0x200, rsc=2 in
  // mask0xc00 on R_AX_TRXPTCL_RRSR_CTL_0.
  if (!rd32(axreg::R_AX_TRXPTCL_RESP_0, value, error, "CMAC0 TRXPTCL response"))
    return false;
  value &= ~(axreg::B_AX_WMAC_SPEC_SIFS_CCK_MASK |
             axreg::B_AX_WMAC_SPEC_SIFS_OFDM_MASK);
  value |= field(axreg::WMAC_SPEC_SIFS_CCK, axreg::B_AX_WMAC_SPEC_SIFS_CCK_MASK) |
           field(axreg::WMAC_SPEC_SIFS_OFDM_52A,
                 axreg::B_AX_WMAC_SPEC_SIFS_OFDM_MASK);
  if (!wr32(axreg::R_AX_TRXPTCL_RESP_0, value, error, "CMAC0 TRXPTCL response")
      || !set32(axreg::R_AX_RXTRIG_TEST_USER_2, axreg::B_AX_RXTRIG_FCSCHK_EN,
                error, "CMAC0 RXTRIG FCS check")
      || !mask32(axreg::R_AX_TRXPTCL_RRSR_CTL_0,
                 axreg::B_AX_WMAC_RESP_REF_RATE_SEL, 0, error,
                 "CMAC0 RRSR reference rate")
      || !mask32(axreg::R_AX_TRXPTCL_RRSR_CTL_0,
                 axreg::B_AX_WMAC_RESP_RSC_MASK, 2, error, "CMAC0 RRSR RSC"))
    return false;

  // rmac_init_ax (mac.c:2919-2981), RTL8852A CBV adjustments included.
  if (!mask32(axreg::R_AX_RESPBA_CAM_CTRL, axreg::B_AX_BACAM_RST_MASK,
              axreg::S_AX_BACAM_RST_ALL, error, "CMAC0 BA CAM reset request")
      || !poll_field32(axreg::R_AX_RESPBA_CAM_CTRL, axreg::B_AX_BACAM_RST_MASK,
                       0, 500ms, "CMAC0 BA CAM reset completion", error)
      || !set8(axreg::R_AX_RESPBA_CAM_CTRL,
               static_cast<std::uint8_t>(axreg::B_AX_SSN_SEL), error,
               "CMAC0 BA CAM SSN selection"))
    return false;
  std::uint16_t v16 = 0;
  if (!rd16(axreg::R_AX_DLK_PROTECT_CTL, v16, error, "CMAC0 DLK protect")) return false;
  v16 = static_cast<std::uint16_t>(
      (v16 & ~(axreg::B_AX_RX_DLK_DATA_TIME_MASK |
               axreg::B_AX_RX_DLK_CCA_TIME_MASK)) |
      field(axreg::TRXCFG_RMAC_DATA_TO, axreg::B_AX_RX_DLK_DATA_TIME_MASK) |
      field(axreg::TRXCFG_RMAC_CCA_TO, axreg::B_AX_RX_DLK_CCA_TIME_MASK));
  if (!wr16(axreg::R_AX_DLK_PROTECT_CTL, v16, error, "CMAC0 DLK protect")
      || !mask8(axreg::R_AX_RCR, static_cast<std::uint8_t>(axreg::B_AX_CH_EN_MASK),
                1, error, "CMAC0 RCR channel enable")
      || !mask32(axreg::R_AX_RX_FLTR_OPT, axreg::B_AX_RX_MPDU_MAX_LEN_MASK,
                 kRxMpduMaxLen, error, "CMAC0 RX MPDU max length"))
    return false;
  if (cv == 1) { // RTL8852A CHIP_CBV quirk
    if (!mask16(axreg::R_AX_DLK_PROTECT_CTL,
                static_cast<std::uint16_t>(axreg::B_AX_RX_DLK_CCA_TIME_MASK), 0,
                error, "CMAC0 CBV DLK CCA timeout")
        || !set16(axreg::R_AX_RCR, static_cast<std::uint16_t>(1u << 12), error,
                  "CMAC0 CBV RCR bit12"))
      return false;
  }
  if (!clr8(axreg::R_AX_PLCP_HDR_FLTR,
            static_cast<std::uint8_t>(axreg::B_AX_VHT_SU_SIGB_CRC_CHK), error,
            "CMAC0 PLCP VHT SU filter"))
    return false;

  // cmac_com_init_ax (mac.c:2983-3019).
  constexpr std::uint32_t kTxscMask =
      axreg::B_AX_TXSC_20M_MASK | axreg::B_AX_TXSC_40M_MASK |
      axreg::B_AX_TXSC_80M_MASK;
  if (!rmw32(axreg::R_AX_TX_SUB_CARRIER_VALUE, kTxscMask, 0, error,
             "CMAC0 TX subcarrier values")
      || !mask32(axreg::R_AX_PTCL_RRSR1, axreg::B_AX_RRSR_RATE_EN_MASK,
                 axreg::RRSR_OFDM_CCK_EN, error, "CMAC0 PTCL RRSR1"))
    return false;

  // ptcl_init_ax (mac.c:3021-3073), PCIe and RTL8852A paths.
  if (!rd32(axreg::R_AX_SIFS_SETTING, value, error, "CMAC0 SIFS setting"))
    return false;
  value = (value & ~(axreg::B_AX_HW_CTS2SELF_PKT_LEN_TH_MASK |
                     axreg::B_AX_HW_CTS2SELF_PKT_LEN_TH_TWW_MASK)) |
          field(axreg::S_AX_CTS2S_TH_1K,
                axreg::B_AX_HW_CTS2SELF_PKT_LEN_TH_MASK) |
          field(axreg::S_AX_CTS2S_TH_SEC_256B,
                axreg::B_AX_HW_CTS2SELF_PKT_LEN_TH_TWW_MASK) |
          axreg::B_AX_HW_CTS2SELF_EN;
  if (!wr32(axreg::R_AX_SIFS_SETTING, value, error, "CMAC0 SIFS setting")
      || !rd32(axreg::R_AX_PTCL_FSM_MON, value, error, "CMAC0 PTCL FSM monitor"))
    return false;
  value = (value & ~axreg::B_AX_PTCL_TX_ARB_TO_THR_MASK) |
          field(axreg::S_AX_PTCL_TO_2MS, axreg::B_AX_PTCL_TX_ARB_TO_THR_MASK);
  value &= ~axreg::B_AX_PTCL_TX_ARB_TO_MODE;
  if (!wr32(axreg::R_AX_PTCL_FSM_MON, value, error, "CMAC0 PTCL FSM monitor")
      || !set8(axreg::R_AX_PTCL_COMMON_SETTING_0,
               static_cast<std::uint8_t>(axreg::B_AX_CMAC_TX_MODE_0 |
                                          axreg::B_AX_CMAC_TX_MODE_1),
               error, "CMAC0 PTCL common TX mode")
      || !clr8(axreg::R_AX_PTCL_COMMON_SETTING_0,
               static_cast<std::uint8_t>(axreg::B_AX_PTCL_TRIGGER_SS_EN_0 |
                                          axreg::B_AX_PTCL_TRIGGER_SS_EN_1 |
                                          axreg::B_AX_PTCL_TRIGGER_SS_EN_UL),
               error, "CMAC0 PTCL trigger SS")
      || !mask8(axreg::R_AX_PTCLRPT_FULL_HDL,
                static_cast<std::uint8_t>(axreg::B_AX_SPE_RPT_PATH_MASK),
                static_cast<std::uint8_t>(axreg::FWD_TO_WLCPU), error,
                "CMAC0 PTCL report path")
      || !mask32(axreg::R_AX_AGG_LEN_VHT_0, axreg::B_AX_AMPDU_MAX_LEN_VHT_MASK,
                 0x3ff80, error, "CMAC0 VHT AMPDU max length"))
    return false;
  // cmac_dma_init_ax is a no-op for RTL8852A (not rtl885xb).
  return true;
}

bool Rtw8852aMac::Impl::enable_imr(std::string& error) {
  // mac.c:3744-3992 + rtw8852a_imr_info (rtw8852a.c:513-563).
  // enable_imr_ax(MAC0,DMAC_SEL) first.
  if (!require_dmac(error, "DMAC IMR")) return false;
  if (!clr32(axreg::R_AX_WDRLS_ERR_IMR, axreg::B_AX_WDRLS_IMR_EN_CLR, error,
             "WDRLS IMR")
      || !set32(axreg::R_AX_WDRLS_ERR_IMR, axreg::B_AX_WDRLS_IMR_SET, error,
                "WDRLS IMR")
      || !set32(axreg::R_AX_SEC_DEBUG, axreg::B_AX_IMR_ERROR, error, "WSEC IMR"))
    return false;
  constexpr std::uint32_t kMpduTxClr =
      axreg::B_AX_TX_GET_ERRPKTID_INT_EN | axreg::B_AX_TX_NXT_ERRPKTID_INT_EN |
      axreg::B_AX_TX_MPDU_SIZE_ZERO_INT_EN | axreg::B_AX_TX_OFFSET_ERR_INT_EN |
      axreg::B_AX_TX_HDR3_SIZE_ERR_INT_EN;
  constexpr std::uint32_t kMpduRxClr = axreg::B_AX_GETPKTID_ERR_INT_EN |
                                       axreg::B_AX_MHDRLEN_ERR_INT_EN |
                                       axreg::B_AX_RPT_ERR_INT_EN;
  if (!clr32(axreg::R_AX_MPDU_TX_ERR_IMR, kMpduTxClr, error, "MPDU TX IMR")
      || !clr32(axreg::R_AX_MPDU_RX_ERR_IMR, kMpduRxClr, error, "MPDU RX IMR"))
    return false;
  constexpr std::uint32_t kStaClr =
      axreg::B_AX_SEARCH_HANG_TIMEOUT_INT_EN |
      axreg::B_AX_RPT_HANG_TIMEOUT_INT_EN | axreg::B_AX_PLE_B_PKTID_ERR_INT_EN;
  if (!clr32(axreg::R_AX_STA_SCHEDULER_ERR_IMR, kStaClr, error, "STA IMR")
      || !set32(axreg::R_AX_STA_SCHEDULER_ERR_IMR,
                axreg::B_AX_STA_SCHEDULER_IMR_SET, error, "STA IMR"))
    return false;
  if (!clr32(axreg::R_AX_TXPKTCTL_ERR_IMR_ISR, axreg::B_AX_TXPKTCTL_IMR_B0_CLR,
             error, "TXPKTCTL B0 IMR")
      || !set32(axreg::R_AX_TXPKTCTL_ERR_IMR_ISR, axreg::B_AX_TXPKTCTL_IMR_B0_SET,
                error, "TXPKTCTL B0 IMR")
      || !clr32(axreg::R_AX_TXPKTCTL_ERR_IMR_ISR_B1,
                axreg::B_AX_TXPKTCTL_IMR_B1_CLR, error, "TXPKTCTL B1 IMR")
      || !set32(axreg::R_AX_TXPKTCTL_ERR_IMR_ISR_B1,
                axreg::B_AX_TXPKTCTL_IMR_B1_SET, error, "TXPKTCTL B1 IMR"))
    return false;
  if (!clr32(axreg::R_AX_WDE_ERR_IMR, axreg::B_AX_WDE_IMR_CLR, error, "WDE IMR")
      || !set32(axreg::R_AX_WDE_ERR_IMR, axreg::B_AX_WDE_IMR_SET, error, "WDE IMR")
      || !clr32(axreg::R_AX_PLE_ERR_IMR, axreg::B_AX_PLE_IMR_CLR, error, "PLE IMR")
      || !set32(axreg::R_AX_PLE_ERR_IMR, axreg::B_AX_PLE_IMR_SET, error, "PLE IMR")
      || !set32(axreg::R_AX_PKTIN_ERR_IMR,
                axreg::B_AX_PKTIN_GETPKTID_ERR_INT_EN, error, "PKTIN IMR")
      || !clr32(axreg::R_AX_HOST_DISPATCHER_ERR_IMR,
                axreg::B_AX_HOST_DISP_IMR_CLR, error, "host dispatcher IMR")
      || !set32(axreg::R_AX_HOST_DISPATCHER_ERR_IMR,
                axreg::B_AX_HOST_DISP_IMR_SET, error, "host dispatcher IMR")
      || !clr32(axreg::R_AX_CPU_DISPATCHER_ERR_IMR,
                axreg::B_AX_CPU_DISP_IMR_CLR, error, "CPU dispatcher IMR")
      || !set32(axreg::R_AX_CPU_DISPATCHER_ERR_IMR,
                axreg::B_AX_CPU_DISP_IMR_SET, error, "CPU dispatcher IMR")
      || !clr32(axreg::R_AX_OTHER_DISPATCHER_ERR_IMR,
                axreg::B_AX_OTHER_DISP_IMR_CLR, error, "other dispatcher IMR"))
    return false;
  // Other dispatcher set mask is zero in rtw8852a_imr_info.
  if (!clr32(axreg::R_AX_CPUIO_ERR_IMR, axreg::B_AX_CPUIO_IMR_CLR, error,
             "CPUIO IMR")
      || !set32(axreg::R_AX_CPUIO_ERR_IMR, axreg::B_AX_CPUIO_IMR_SET, error,
                "CPUIO IMR")
      || !set32(axreg::R_AX_BBRPT_COM_ERR_IMR_ISR,
                axreg::B_AX_BBRPT_COM_NULL_PLPKTID_ERR_INT_EN, error, "BB report COM IMR")
      || !clr32(axreg::R_AX_BBRPT_CHINFO_ERR_IMR_ISR,
                axreg::B_AX_BBRPT_CHINFO_IMR_CLR, error, "BB report chinfo IMR")
      || !set32(axreg::R_AX_BBRPT_DFS_ERR_IMR_ISR,
                axreg::B_AX_BBRPT_DFS_TO_ERR_INT_EN, error, "BB report DFS IMR")
      || !set32(axreg::R_AX_LA_ERRFLAG, axreg::B_AX_LA_IMR_DATA_LOSS_ERR, error,
                "LA IMR"))
    return false;

  // enable_imr_ax(MAC0,CMAC_SEL).
  if (!require_cmac(error, "CMAC IMR")) return false;
  if (!clr32(axreg::R_AX_SCHEDULE_ERR_IMR,
             axreg::B_AX_SORT_NON_IDLE_ERR_INT_EN |
                 axreg::B_AX_FSM_TIMEOUT_ERR_INT_EN,
             error, "CMAC0 scheduler IMR")
      || !set32(axreg::R_AX_SCHEDULE_ERR_IMR, axreg::B_AX_FSM_TIMEOUT_ERR_INT_EN,
                error, "CMAC0 scheduler IMR")
      || !clr32(axreg::R_AX_PTCL_IMR0, axreg::B_AX_PTCL_IMR_CLR, error,
                "CMAC0 PTCL IMR")
      || !set32(axreg::R_AX_PTCL_IMR0, axreg::B_AX_PTCL_IMR_SET, error,
                "CMAC0 PTCL IMR")
      || !clr32(axreg::R_AX_DLE_CTRL, axreg::B_AX_DLE_IMR_CLR, error,
                "CMAC0 CDMA IMR")
      || !set32(axreg::R_AX_DLE_CTRL, axreg::B_AX_DLE_IMR_SET, error,
                "CMAC0 CDMA IMR")
      || !clr32(axreg::R_AX_RMAC_ERR_ISR, axreg::B_AX_RMAC_IMR_CLR, error,
                "CMAC0 RMAC IMR")
      || !set32(axreg::R_AX_RMAC_ERR_ISR, axreg::B_AX_RMAC_IMR_SET, error,
                "CMAC0 RMAC IMR")
      || !clr32(axreg::R_AX_TMAC_ERR_IMR_ISR, axreg::B_AX_TMAC_IMR_CLR, error,
                "CMAC0 TMAC IMR")
      || !set32(axreg::R_AX_TMAC_ERR_IMR_ISR, axreg::B_AX_TMAC_IMR_SET, error,
                "CMAC0 TMAC IMR"))
    return false;
  // rtw8852a_imr_info phy_intf clear/set are both zero; its helper writes the
  // unchanged PHYINFO_ERR_IMR value, so there is no state change to perform.
  return true;
}

bool Rtw8852aMac::Impl::err_imr_ctrl(std::string& error) {
  // mac.c:3994-4006 err_imr_ctrl_ax(en=true).  c1_rx_qta=ple_qt4.cma1_dma=0
  // for SCC and RTL8852A is not rtl885xb, so CMAC1_ERR_IMR_C1 is untouched.
  if (!wr32(axreg::R_AX_DMAC_ERR_IMR, axreg::DMAC_ERR_IMR_EN, error,
            "DMAC error IMR enable")
      || !wr32(axreg::R_AX_CMAC_ERR_IMR, axreg::CMAC0_ERR_IMR_EN, error,
               "CMAC0 error IMR enable"))
    return false;
  return true;
}

bool Rtw8852aMac::Impl::set_host_rpr(std::string& error) {
  // mac.c:4014-4032 set_host_rpr_ax for PCIe: POH mode, filter-map set,
  // aggregation number 30 and timeout 255.
  if (!mask32(axreg::R_AX_WDRLS_CFG, axreg::B_AX_WDRLS_MODE_MASK,
              axreg::RTW89_RPR_MODE_POH, error, "host RPR mode")
      || !set32(axreg::R_AX_RLSRPT0_CFG0, axreg::B_AX_RLSRPT0_FLTR_MAP_MASK,
                error, "host RPR filter map")
      || !mask32(axreg::R_AX_RLSRPT0_CFG1, axreg::B_AX_RLSRPT0_AGGNUM_MASK, 30,
                 error, "host RPR aggregation count")
      || !mask32(axreg::R_AX_RLSRPT0_CFG1, axreg::B_AX_RLSRPT0_TO_MASK, 255,
                 error, "host RPR timeout"))
    return false;
  return true;
}

bool Rtw8852aMac::Impl::trx_init(std::string& error) {
  // mac.c:4034-4085 trx_init_ax(MAC0,SCC).  dbcc_enable is not called because
  // rtw89_mac_is_qta_dbcc(SCC) is false (ple_min_qt.cma1_dma=0).
  if (!dmac_init(error)) return false;
  if (log) log("rtw8852a: MAC DMAC init complete: DLE(SCC), full HFC, STA scheduler, MPDU, SEC");
  if (!cmac_init(error)) {
    error = "CMAC0 init: " + error;
    return false;
  }
  if (log) log("rtw8852a: CMAC0 init complete: scheduler/addr_cam/rx_fltr/CCA/NAV/SR/TMAC/TRXPTCL/RMAC/COM/PTCL");
  if (!enable_imr(error)) return false;
  if (!err_imr_ctrl(error)) return false;
  if (!set_host_rpr(error)) return false;
  if (log) log("rtw8852a: DMAC+CMAC0 IMR enabled, error IMRs unmasked, host RPR=POH");
  trx_inited = true;
  return true;
}

bool Rtw8852aMac::Impl::pci_post_init(std::string& error) {
  // pci.c:3258-3293 rtw89_pci_ops_mac_post_init_ax.  Linux first calls
  // info->ltr_set(true), gated on PCI_EXP_DEVCTL2_LTR_EN, which the BAR proxy
  // cannot inspect.  Program LTR only when all four register reads are valid;
  // this is best-effort, then always perform the 8852A software trigger.
  const std::array<std::uint32_t, 4> ltr_reads{
      axreg::R_AX_LTR_CTRL_0, axreg::R_AX_LTR_CTRL_1,
      axreg::R_AX_LTR_IDLE_LATENCY, axreg::R_AX_LTR_ACTIVE_LATENCY};
  bool ltr_valid = true;
  for (const auto address : ltr_reads) {
    std::uint32_t value = 0;
    if (!rd32(address, value, error, "LTR capability read")) return false;
    if (value == 0xffffffffu || value == 0xeaeaeaeau) {
      ltr_valid = false;
      if (log) log("rtw8852a: LTR registers unavailable at " + hex32(address) +
                   "; skipping host-LTR programming, keeping SW trigger");
      break;
    }
  }
  if (ltr_valid) {
    // pci.c:3173-3205 rtw89_pci_ltr_set(en=true).  Host LTR enable itself is
    // a PCI config-space policy outside this BAR-only diagnostic proxy.
    if (!set32(axreg::R_AX_LTR_CTRL_0,
               axreg::B_AX_LTR_HW_EN | axreg::B_AX_LTR_EN |
                   axreg::B_AX_LTR_WD_NOEMP_CHK,
               error, "LTR enable")
        || !mask32(axreg::R_AX_LTR_CTRL_0, axreg::B_AX_LTR_SPACE_IDX_MASK,
                   axreg::PCI_LTR_SPC_500US, error, "LTR space index")
        || !mask32(axreg::R_AX_LTR_CTRL_0, axreg::B_AX_LTR_IDLE_TIMER_IDX_MASK,
                   axreg::PCI_LTR_IDLE_TIMER_3_2MS, error, "LTR idle timer")
        || !mask32(axreg::R_AX_LTR_CTRL_1, axreg::B_AX_LTR_RX0_TH_MASK, 0x28,
                   error, "LTR RX0 threshold")
        || !mask32(axreg::R_AX_LTR_CTRL_1, axreg::B_AX_LTR_RX1_TH_MASK, 0x28,
                   error, "LTR RX1 threshold")
        || !wr32(axreg::R_AX_LTR_IDLE_LATENCY, 0x90039003u, error,
                 "LTR idle latency")
        || !wr32(axreg::R_AX_LTR_ACTIVE_LATENCY, 0x880b880bu, error,
                 "LTR active latency"))
      return false;
    if (log) log("rtw8852a: LTR registers programmed (host PCI LTR gating assumed enabled)");
  }
  if (!set32(axreg::R_AX_LTR_CTRL_0, axreg::B_AX_APP_LTR_ACT, error,
             "8852A LTR software trigger"))
    return false;

  // Re-assert 8-byte host address info, enable every TX DMA channel, then
  // release WPDMA and PCIe I/O.
  if (!set32(kRaxTxAddrInfoMode, kHostAddrInfo8bSel, error, "TX address info mode")
      || !clr32(kRaxPktinSetting, kWdAddrInfoLength, error, "WD address info length")
      || !clr32(kRaxDmaStop1, kTxStop1Mask, error, "enable all TX DMA channels")
      || !clr32(kRaxDmaStop2, kTxStop2All, error, "enable TX DMA CH10/11")
      || !clr32(kRaxDmaStop1, kStopWpdma | kStopPcieIo, error,
                "release WPDMA and PCIe I/O"))
    return false;
  std::uint32_t stop1 = 0, stop2 = 0;
  if (!rd32(kRaxDmaStop1, stop1, error, "DMA stop1 readback") ||
      !rd32(kRaxDmaStop2, stop2, error, "DMA stop2 readback"))
    return false;
  state.dma_stop1 = stop1;
  state.dma_stop2 = stop2;
  post_inited = true;
  if (log) log("rtw8852a: PCIe MAC post-init complete: all TX DMA channels enabled, WPDMA/PCIeIO released");
  return true;
}

bool Rtw8852aMac::Impl::fw_send_all_early_h2c(std::string&) {
  // fw.c:9607-9615 sends rtwdev->early_h2c_list.  Linux initializes that list
  // empty in core.c:7093; only debugfs injection populates it.  No mandatory
  // 8852A early frame exists, so this path is intentionally an empty queue.
  if (log) log("rtw8852a: send_all_early_h2c: queue empty (no early H2C queued)");
  return true;
}

bool Rtw8852aMac::Impl::wait_done_ack(std::uint8_t seq, std::uint8_t cat,
                                      std::uint8_t hclass, std::uint8_t func,
                                      std::string& error) {
  // mac.c:5455-5525 and fw.c:9650-9660.  C2H report payload begins with its
  // own 8-byte header; DONE_ACK has a third dword carrying the original H2C
  // cat/class/func, return code and sequence.  Linux waits at most 100 ms;
  // Windows scheduling gets a bounded 3 s timeout.
  const auto deadline = std::chrono::steady_clock::now() + 3s;
  do {
    std::string pump_error;
    if (!dma.pump_c2h(pump_error)) {
      error = "C2H pump while waiting for H2C DONE_ACK: " + pump_error;
      return false;
    }
    for (const auto& report : dma.take_c2h_reports()) {
      if (report.size() < 12) {
        ++c2h_other;
        if (log) log("rtw8852a: short C2H report ignored (" +
                     std::to_string(report.size()) + " bytes)");
        continue;
      }
      const std::uint32_t w0 = read_le32(report.data());
      const std::uint32_t w1 = read_le32(report.data() + 4);
      const std::uint32_t w2 = read_le32(report.data() + 8);
      const std::uint8_t c2hCat = static_cast<std::uint8_t>(w0 & 3u);
      const std::uint8_t c2hClass = static_cast<std::uint8_t>((w0 >> 2) & 0x3fu);
      const std::uint8_t c2hFunc = static_cast<std::uint8_t>((w0 >> 8) & 0xffu);
      if (c2hCat == 1 && c2hClass == 0 && c2hFunc == 0) { // REC_ACK
        ++rec_acks;
        const std::uint8_t ackCat = static_cast<std::uint8_t>(w2 & 3u);
        const std::uint8_t ackClass = static_cast<std::uint8_t>((w2 >> 2) & 0x3fu);
        const std::uint8_t ackFunc = static_cast<std::uint8_t>((w2 >> 8) & 0xffu);
        const std::uint8_t ackSeq = static_cast<std::uint8_t>((w2 >> 16) & 0xffu);
        if (log) {
          std::ostringstream out;
          out << "rtw8852a: H2C REC_ACK cat=" << unsigned(ackCat)
              << " class=" << unsigned(ackClass) << " func=" << unsigned(ackFunc)
              << " seq=" << unsigned(ackSeq) << " (w0=" << hex32(w0)
              << " w1=" << hex32(w1) << " w2=" << hex32(w2) << ')';
          log(out.str());
        }
        continue;
      }
      if (c2hCat == 1 && c2hClass == 0 && c2hFunc == 1) { // DONE_ACK
        const std::uint8_t ackCat = static_cast<std::uint8_t>(w2 & 3u);
        const std::uint8_t ackClass = static_cast<std::uint8_t>((w2 >> 2) & 0x3fu);
        const std::uint8_t ackFunc = static_cast<std::uint8_t>((w2 >> 8) & 0xffu);
        const std::uint8_t ackRet = static_cast<std::uint8_t>((w2 >> 16) & 0xffu);
        const std::uint8_t ackSeq = static_cast<std::uint8_t>((w2 >> 24) & 0xffu);
        if (ackCat != cat || ackClass != hclass || ackFunc != func || ackSeq != seq) {
          if (log) {
            std::ostringstream out;
            out << "rtw8852a: unrelated C2H DONE_ACK cat=" << unsigned(ackCat)
                << " class=" << unsigned(ackClass) << " func=" << unsigned(ackFunc)
                << " seq=" << unsigned(ackSeq);
            log(out.str());
          }
          continue;
        }
        if (ackRet != 0) {
          std::ostringstream out;
          out << "rtw8852a: H2C DONE_ACK error ret=" << unsigned(ackRet)
              << " for cat=" << unsigned(cat) << " class=" << unsigned(hclass)
              << " func=" << unsigned(func) << " seq=" << unsigned(seq)
              << " (w2=" << hex32(w2) << ')';
          error = out.str();
          return false;
        }
        ++done_acks;
        if (log) {
          std::ostringstream out;
          out << "rtw8852a: H2C DONE_ACK ok cat=" << unsigned(cat)
              << " class=" << unsigned(hclass) << " func=" << unsigned(func)
              << " seq=" << unsigned(seq) << " ret=0 w2=" << hex32(w2);
          log(out.str());
        }
        return true;
      }
      ++c2h_other;
      if (log) {
        std::ostringstream out;
        out << "rtw8852a: non-ACK C2H report cat=" << unsigned(c2hCat)
            << " class=" << unsigned(c2hClass) << " func=" << unsigned(c2hFunc)
            << " len=" << (w1 & 0x3fffu) << " ignored by H2C ACK waiter";
        log(out.str());
      }
    }
    std::this_thread::sleep_for(1ms);
  } while (std::chrono::steady_clock::now() < deadline);
  std::ostringstream out;
  out << "H2C DONE_ACK timeout for cat=" << unsigned(cat)
      << " class=" << unsigned(hclass) << " func=" << unsigned(func)
      << " seq=" << unsigned(seq) << " (3s; Linux poll window 100ms)";
  error = out.str();
  return false;
}

bool Rtw8852aMac::Impl::send_generic_h2c(
    std::uint8_t hclass, std::uint8_t func, std::span<const std::uint8_t> payload,
    bool done_ack, const char* what, std::string& error) {
  // fw.c:1798-1839 rtw89_h2c_pkt_set_hdr: ordinary AX H2C, type=0, cat=MAC.
  // The sequence belongs to the firmware session; M2's FWDL header used the
  // separate set_hdr_fwdl helper and does not consume this counter.
  if (payload.size() > 0x3f00) {
    error = std::string(what) + ": H2C payload too large";
    return false;
  }
  const std::uint8_t seq = h2c_seq;
  const bool rec_ack = (seq % 4 == 0); // chip_gen==AX forced receive ACK
  const auto header = build_h2c_header(seq, rec_ack, done_ack, 1, hclass, func,
                                       payload.size());
  std::vector<std::uint8_t> frame(8 + payload.size());
  std::memcpy(frame.data(), header.data(), header.size());
  if (!payload.empty()) std::memcpy(frame.data() + header.size(), payload.data(), payload.size());
  if (log) {
    std::ostringstream out;
    out << "rtw8852a: H2C " << what << " send cat=1 class=" << unsigned(hclass)
        << " func=" << unsigned(func) << " seq=" << unsigned(seq) << " payload="
        << payload.size() << " rec_ack=" << rec_ack << " done_ack=" << done_ack
        << " hdr=" << hex32(read_le32(header.data())) << '/'
        << hex32(read_le32(header.data() + 4));
    log(out.str());
  }
  if (!dma.send_h2c(frame, error)) {
    error = std::string(what) + ": DMA/H2C transmit failed: " + error;
    return false;
  }
  ++h2c_seq;
  ++h2c_sent;
  if (!done_ack) return true;
  return wait_done_ack(seq, 1, hclass, func, error);
}

bool Rtw8852aMac::Impl::send_set_ofld_cfg(std::string& error) {
  // fw.c:5756-5785 rtw89_fw_h2c_set_ofld_cfg: cat MAC, class FW_OFLD(9),
  // func OFLD_CFG(0x14), payload {09 00 00 00 5e 00 00 00}, DONE_ACK=1.
  constexpr std::array<std::uint8_t, 8> cfg{0x09, 0x00, 0x00, 0x00,
                                              0x5e, 0x00, 0x00, 0x00};
  return send_generic_h2c(9, 0x14, cfg, true, "set_ofld_cfg", error);
}

Rtw8852aMac::Rtw8852aMac(Rtw89Proxy& proxy, Rtw8852aDma& dma,
                         std::uint8_t cv)
    : impl_(std::make_unique<Impl>(proxy, dma, cv)) {}

Rtw8852aMac::~Rtw8852aMac() = default;

bool Rtw8852aMac::init(std::string& error,
                       const std::function<void(const std::string&)>& log) {
  if (!impl_ || initialized_) {
    error = "RTL8852AE MAC init is already complete or object is invalid";
    return false;
  }
  if (!impl_->dma.initialized()) {
    error = "RTL8852AE MAC init requires the firmware-started DMA session";
    return false;
  }
  error.clear();
  impl_->log = log;
  // rtw89_mac_init (mac.c:4364-4406), include_bb=false for 8852A.
  if (!impl_->enable_bb_rf(error)) {
    error = "rtw89_mac_enable_bb_rf: " + error;
    return false;
  }
  impl_->bb_rf_enabled = true;
  if (log) log("rtw8852a: BB/RF block enable complete (SYS_FUNC_EN reset released, WLRF, PHYREG cycle)");
  if (!impl_->sys_init(error)) {
    error = "rtw89_mac_sys_init_ax: " + error;
    return false;
  }
  if (log) log("rtw8852a: sys_init_ax complete: DMAC/CMAC0 function+clock enables and OCP L1");
  if (!impl_->trx_init(error)) {
    error = "rtw89_mac_trx_init_ax: " + error;
    return false;
  }
  // rtw89_mac_feat_init (mac.c:4087-4112) only handles BACAM_V1/G7.  RTL8852A
  // is RTW89_BACAM_V0, so the function returns without an H2C.
  if (log) log("rtw8852a: mac_feat_init: no-op for RTL8852A (BACAM_V0)");
  if (!impl_->pci_post_init(error)) {
    error = "rtw89_pci_ops_mac_post_init_ax: " + error;
    return false;
  }
  if (!impl_->fw_send_all_early_h2c(error)) {
    error = "rtw89_fw_send_all_early_h2c: " + error;
    return false;
  }
  if (!impl_->send_set_ofld_cfg(error)) {
    error = "rtw89_fw_h2c_set_ofld_cfg: " + error;
    return false;
  }
  impl_->core_started = true;
  initialized_ = true;

  auto read = [&](std::uint32_t address, std::uint32_t& value) {
    value = impl_->proxy.read32(address);
  };
  std::uint32_t dmac = 0, cmac = 0, fc = 0, wde = 0, ple = 0, stop1 = 0, stop2 = 0;
  read(axreg::R_AX_DMAC_FUNC_EN, dmac);
  read(axreg::R_AX_CMAC_FUNC_EN, cmac);
  read(axreg::R_AX_HCI_FC_CTRL, fc);
  read(axreg::R_AX_WDE_INI_STATUS, wde);
  read(axreg::R_AX_PLE_INI_STATUS, ple);
  read(kRaxDmaStop1, stop1);
  read(kRaxDmaStop2, stop2);
  if (log) {
    std::ostringstream out;
    out << "rtw8852a: MAC init complete: DMAC_FUNC_EN=" << hex32(dmac)
        << " CMAC_FUNC_EN=" << hex32(cmac) << " HCI_FC_CTRL=" << hex32(fc)
        << " WDE_STATUS=" << hex32(wde) << " PLE_STATUS=" << hex32(ple)
        << " DMA_STOP1=" << hex32(stop1) << " DMA_STOP2=" << hex32(stop2)
        << " H2C_sent=" << impl_->h2c_sent << " DONE_ACK=" << impl_->done_acks
        << " REC_ACK=" << impl_->rec_acks;
    log(out.str());
  }
  return true;
}

bool Rtw8852aMac::send_default_tables(
    std::string& error, const std::function<void(const std::string&)>& log) {
  if (!initialized_ || !impl_) {
    error = "RTL8852AE default table H2C requires completed MAC init";
    return false;
  }
  if (impl_->tables_sent) {
    error = "RTL8852AE default table H2C was already sent";
    return false;
  }
  impl_->log = log;
  error.clear();
  // Linux 8852A ops->h2c_default_dmac_tbl is NULL (rtw8852a.c:2336), so the
  // chip helper is a no-op.  Only the old generic AX 68-byte CMAC table exists.
  const auto cmac = default_cmac_bytes(0, false);
  if (log) log("rtw8852a: default DMAC table: none for RTL8852A (Linux chip op is NULL)");
  if (!impl_->send_generic_h2c(5, 2, cmac, true, "default_cmac_tbl(macid=0)", error))
    return false;
  impl_->tables_sent = true;
  if (log) log("rtw8852a: default CMAC table for MACID 0 acknowledged by firmware");
  return true;
}

std::string Rtw8852aMac::describe_status() const {
  if (!impl_) return "rtw8852a: MAC status unavailable\n";
  struct Entry {
    const char* name;
    std::uint32_t address;
  };
  constexpr std::array<Entry, 27> entries{{
      {"SYS_FUNC_EN", axreg::R_AX_SYS_FUNC_EN},
      {"WLRF_CTRL", axreg::R_AX_WLRF_CTRL},
      {"PHYREG_SET", axreg::R_AX_PHYREG_SET},
      {"DMAC_FUNC_EN", axreg::R_AX_DMAC_FUNC_EN},
      {"DMAC_CLK_EN", axreg::R_AX_DMAC_CLK_EN},
      {"CMAC_FUNC_EN", axreg::R_AX_CMAC_FUNC_EN},
      {"CK_EN", axreg::R_AX_CK_EN},
      {"WDE_PKTBUF_CFG", axreg::R_AX_WDE_PKTBUF_CFG},
      {"PLE_PKTBUF_CFG", axreg::R_AX_PLE_PKTBUF_CFG},
      {"WDE_INI_STATUS", axreg::R_AX_WDE_INI_STATUS},
      {"PLE_INI_STATUS", axreg::R_AX_PLE_INI_STATUS},
      {"HCI_FC_CTRL", axreg::R_AX_HCI_FC_CTRL},
      {"CH_PAGE_CTRL", axreg::R_AX_CH_PAGE_CTRL},
      {"PUB_PAGE_CTRL1", axreg::R_AX_PUB_PAGE_CTRL1},
      {"PUB_PAGE_CTRL2", axreg::R_AX_PUB_PAGE_CTRL2},
      {"SS_CTRL", axreg::R_AX_SS_CTRL},
      {"ADDR_CAM_CTRL", axreg::R_AX_ADDR_CAM_CTRL},
      {"RX_FLTR_OPT", axreg::R_AX_RX_FLTR_OPT},
      {"PLCP_HDR_FLTR", axreg::R_AX_PLCP_HDR_FLTR},
      {"CCA_CONTROL", axreg::R_AX_CCA_CONTROL},
      {"RCR", axreg::R_AX_RCR},
      {"DMAC_ERR_IMR", axreg::R_AX_DMAC_ERR_IMR},
      {"CMAC_ERR_IMR", axreg::R_AX_CMAC_ERR_IMR},
      {"WDRLS_CFG", axreg::R_AX_WDRLS_CFG},
      {"RLSRPT0_CFG0", axreg::R_AX_RLSRPT0_CFG0},
      {"RLSRPT0_CFG1", axreg::R_AX_RLSRPT0_CFG1},
      {"DMA_STOP1", kRaxDmaStop1},
  }};
  std::ostringstream out;
  out << "rtw8852a: MAC register snapshot";
  for (const auto& entry : entries) {
    // R_AX_SYS_FUNC_EN lives at offset 0x0002.  The register proxy rejects
    // 32-bit accesses whose offset is not 4-byte aligned (and the sticky
    // failure flag would then poison every later snapshot/stop/power-off
    // read).  Read this 8-bit register with the matching width.
    const std::uint32_t value = entry.address == axreg::R_AX_SYS_FUNC_EN
                                    ? static_cast<std::uint32_t>(impl_->proxy.read8(entry.address))
                                    : impl_->proxy.read32(entry.address);
    out << "\n  " << entry.name << '=' << hex32(value);
  }
  out << "\n  DMA_STOP2=" << hex32(impl_->proxy.read32(kRaxDmaStop2));
  out << "\n  LTR_CTRL_0=" << hex32(impl_->proxy.read32(axreg::R_AX_LTR_CTRL_0));
  out << "\n  h2c_seq=" << static_cast<unsigned>(impl_->h2c_seq)
      << " h2c_sent=" << impl_->h2c_sent << " done_acks=" << impl_->done_acks
      << " rec_acks=" << impl_->rec_acks << " other_c2h=" << impl_->c2h_other;
  if (impl_->proxy.failed()) out << " [one or more MMIO reads failed]";
  return out.str();
}

} // namespace rtw89::ax
