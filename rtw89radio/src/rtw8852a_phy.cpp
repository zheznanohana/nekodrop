// SPDX-License-Identifier: GPL-2.0-only
// RTL8852AE PHY initialization for the AX generation.  ELM content comes from
// rtw8852a_fw-1.bin; register semantics are ported from the Linux snapshot in
// research/linux-8852a/linux/ (phy.c, rtw8852a.c, fw.c).
#include "rtw8852a_phy.h"

#include "rtw8852a_dma.h"
#include "rtw8852a_early.h"
#include "rtw8852a_txpwr.h"
#include "rtw89_elm.h"
#include "rtw89_fw.h"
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
#include <optional>
#include <sstream>
#include <span>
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

namespace phyreg {
// Numeric AX PHY/channel constants expanded from Linux reg.h (same names retained).
[[maybe_unused]] inline constexpr std::uint32_t B_2P4G_BAND_SEL = 0x00000002u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_APP_MAC_INFO_RPT = 0x00000002u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_APP_PLCP_HDR_RPT = 0x00000008u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_A_BC = 0x00000004u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_A_BCN_CHK_EN = 0x00000080u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_A_CRC32_ERR = 0x00000800u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_A_FTM_REQ = 0x00004000u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_A_MC = 0x00000008u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_A_PWR_MGNT = 0x00000400u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_CHECK_CCK_EN = 0x00000001u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_FWD_PPDU_STAT_MASK = 0x00000003u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_HDR_RX_STOP = 0x00000001u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_PPDU_STAT_RPT_CRC32 = 0x00000020u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_PPDU_STAT_RPT_EN = 0x00000001u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_RTS_LIMIT_IN_OFDM6 = 0x00000002u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_SNIFFER_MODE = 0x00000001u;
[[maybe_unused]] inline constexpr std::uint32_t B_AX_WMAC_RFMOD_MASK = 0x00000003u;
[[maybe_unused]] inline constexpr std::uint32_t B_BANDEDGE_EN = 0x40000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_CFO_TRK_MSK = 0x00007c00u;
[[maybe_unused]] inline constexpr std::uint32_t B_CHBW_MOD_PRICH = 0x00000f00u;
[[maybe_unused]] inline constexpr std::uint32_t B_CHBW_MOD_SBW = 0x00003000u;
[[maybe_unused]] inline constexpr std::uint32_t B_CH_IDX_SEG0 = 0x00ff0000u;
[[maybe_unused]] inline constexpr std::uint32_t B_FC0_BW_INV = 0x0000007fu;
[[maybe_unused]] inline constexpr std::uint32_t B_FC0_BW_SET = 0xc0000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_MAC_SEL_MOD = 0x0000001cu;
[[maybe_unused]] inline constexpr std::uint32_t B_NDP_RU_BRK = 0x00000001u;
[[maybe_unused]] inline constexpr std::uint32_t B_P0_EN_SOUND_WO_NDP = 0x00000002u;
[[maybe_unused]] inline constexpr std::uint32_t B_P0_NBIIDX_NOTCH_EN = 0x00001000u;
[[maybe_unused]] inline constexpr std::uint32_t B_P0_NBIIDX_VAL = 0x00000fffu;
[[maybe_unused]] inline constexpr std::uint32_t B_P0_RSTB_WATCH_DOG = 0x00000001u;
[[maybe_unused]] inline constexpr std::uint32_t B_P0_TSSI_TRK_EN = 0x40000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_P0_TXPW_RSTB_MANON = 0x40000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_P1_EN_SOUND_WO_NDP = 0x00000002u;
[[maybe_unused]] inline constexpr std::uint32_t B_P1_MODE_SEL = 0xc0000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_P1_NBIIDX_NOTCH_EN = 0x00001000u;
[[maybe_unused]] inline constexpr std::uint32_t B_P1_NBIIDX_VAL = 0x00000fffu;
[[maybe_unused]] inline constexpr std::uint32_t B_P1_TSSI_TRK_EN = 0x40000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_P1_TXPW_RSTB_MANON = 0x40000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_PATH0_TIA_ERR_G1_SEL = 0xc0000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_RSTB_ASYNC_ALL = 0x00000002u;
[[maybe_unused]] inline constexpr std::uint32_t B_RXCCA_DIS = 0x80000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_RXSCOBC_TH = 0x0007ffffu;
[[maybe_unused]] inline constexpr std::uint32_t B_RXSCOCCK_TH = 0x0007ffffu;
[[maybe_unused]] inline constexpr std::uint32_t B_RXSC_EN = 0x00000001u;
[[maybe_unused]] inline constexpr std::uint32_t B_SEG0CSI_EN = 0x00800000u;
[[maybe_unused]] inline constexpr std::uint32_t B_SEG0CSI_IDX = 0x000007ffu;
[[maybe_unused]] inline constexpr std::uint32_t B_SPOOF_ASYNC_RST = 0x00008000u;
[[maybe_unused]] inline constexpr std::uint32_t B_STS_PARSING_TIME = 0x000f0000u;
[[maybe_unused]] inline constexpr std::uint32_t B_TXFIR_C01 = 0x00ffffffu;
[[maybe_unused]] inline constexpr std::uint32_t B_TXFIR_C23 = 0x00ffffffu;
[[maybe_unused]] inline constexpr std::uint32_t B_TXFIR_C45 = 0x00ffffffu;
[[maybe_unused]] inline constexpr std::uint32_t B_TXFIR_C67 = 0x00ffffffu;
[[maybe_unused]] inline constexpr std::uint32_t B_TXFIR_C89 = 0x00ffffffu;
[[maybe_unused]] inline constexpr std::uint32_t B_TXFIR_CAB = 0x00ffffffu;
[[maybe_unused]] inline constexpr std::uint32_t B_TXFIR_CCD = 0x00ffffffu;
[[maybe_unused]] inline constexpr std::uint32_t B_TXFIR_CEF = 0x00ffffffu;
[[maybe_unused]] inline constexpr std::uint32_t RR_BIASA = 0x00000060u;
[[maybe_unused]] inline constexpr std::uint32_t RR_BIASA_TXA = 0x000f0000u;
[[maybe_unused]] inline constexpr std::uint32_t RR_BIASA_TXG = 0x0000f000u;
[[maybe_unused]] inline constexpr std::uint32_t RR_CFGCH = 0x00000018u;
[[maybe_unused]] inline constexpr std::uint32_t RR_TM2 = 0x00000043u;
[[maybe_unused]] inline constexpr std::uint32_t RR_TM2_OFF = 0x000f0000u;
[[maybe_unused]] inline constexpr std::uint32_t RTW89_PRPT_DEST_HOST = 0x00000001u;
[[maybe_unused]] inline constexpr std::uint32_t R_2P4G_BAND = 0x00004970u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_HW_RPT_FWD = 0x00009c18u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_PPDU_STAT = 0x0000ce40u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_PWR_COEXT_CTRL = 0x0000d220u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_PWR_MACID_LMT_TABLE0 = 0x0000d36cu;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_PWR_MACID_LMT_TABLE127 = 0x0000d568u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_PWR_RATE_CTRL = 0x0000d200u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_PWR_UL_CTRL0 = 0x0000d240u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_PWR_UL_CTRL2 = 0x0000d248u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_RX_FLTR_OPT = 0x0000ce20u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_RX_FUNCTION_STOP = 0x00008920u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_TXRATE_CHK = 0x0000c628u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_TX_SUB_CARRIER_VALUE = 0x0000c088u;
[[maybe_unused]] inline constexpr std::uint32_t R_AX_WMAC_RFMOD = 0x0000c010u;
[[maybe_unused]] inline constexpr std::uint32_t R_BANDEDGE = 0x00004498u;
[[maybe_unused]] inline constexpr std::uint32_t R_BRK_ASYNC_RST_EN_1 = 0x00000dc0u;
[[maybe_unused]] inline constexpr std::uint32_t R_BRK_ASYNC_RST_EN_2 = 0x00000dc4u;
[[maybe_unused]] inline constexpr std::uint32_t R_BRK_ASYNC_RST_EN_3 = 0x00000dc8u;
[[maybe_unused]] inline constexpr std::uint32_t R_CFO_TRK0 = 0x00004404u;
[[maybe_unused]] inline constexpr std::uint32_t R_CFO_TRK1 = 0x0000440cu;
[[maybe_unused]] inline constexpr std::uint32_t R_CHBW_MOD = 0x00004978u;
[[maybe_unused]] inline constexpr std::uint32_t R_FC0_BW = 0x00004974u;
[[maybe_unused]] inline constexpr std::uint32_t R_GNT_BT_WGT_EN = 0x00000c6cu;
[[maybe_unused]] inline constexpr std::uint32_t R_IOQ_IQK_DPK = 0x00000c60u;
[[maybe_unused]] inline constexpr std::uint32_t R_MAC_PIN_SEL = 0x00000734u;
[[maybe_unused]] inline constexpr std::uint32_t R_MAC_SEL = 0x000009a4u;
[[maybe_unused]] inline constexpr std::uint32_t R_NCTL_CFG = 0x00008000u;
[[maybe_unused]] inline constexpr std::uint32_t R_NCTL_RW = 0x00008080u;
[[maybe_unused]] inline constexpr std::uint32_t R_NDP_BRK0 = 0x00000da0u;
[[maybe_unused]] inline constexpr std::uint32_t R_NDP_BRK1 = 0x00000da4u;
[[maybe_unused]] inline constexpr std::uint32_t R_P0_EN_SOUND_WO_NDP = 0x00000d7cu;
[[maybe_unused]] inline constexpr std::uint32_t R_P0_NBIIDX = 0x0000469cu;
[[maybe_unused]] inline constexpr std::uint32_t R_P0_PATH_RST = 0x000058acu;
[[maybe_unused]] inline constexpr std::uint32_t R_P0_TSSI_TRK = 0x00005818u;
[[maybe_unused]] inline constexpr std::uint32_t R_P0_TXPW_RSTB = 0x000058dcu;
[[maybe_unused]] inline constexpr std::uint32_t R_P1_EN_SOUND_WO_NDP = 0x00002d7cu;
[[maybe_unused]] inline constexpr std::uint32_t R_P1_MODE = 0x00004718u;
[[maybe_unused]] inline constexpr std::uint32_t R_P1_NBIIDX = 0x00004770u;
[[maybe_unused]] inline constexpr std::uint32_t R_P1_PATH_RST = 0x000078acu;
[[maybe_unused]] inline constexpr std::uint32_t R_P1_TSSI_TRK = 0x00007818u;
[[maybe_unused]] inline constexpr std::uint32_t R_P1_TXPW_RSTB = 0x000078dcu;
[[maybe_unused]] inline constexpr std::uint32_t R_PATH0_TIA_ERR_G1 = 0x00004644u;
[[maybe_unused]] inline constexpr std::uint32_t R_PLCP_HISTOGRAM = 0x00000738u;
[[maybe_unused]] inline constexpr std::uint32_t R_RSTB_ASYNC = 0x00000704u;
[[maybe_unused]] inline constexpr std::uint32_t R_RSTB_WATCH_DOG = 0x0000000cu;
[[maybe_unused]] inline constexpr std::uint32_t R_RXCCA = 0x00002344u;
[[maybe_unused]] inline constexpr std::uint32_t R_RXSC = 0x0000237cu;
[[maybe_unused]] inline constexpr std::uint32_t R_RXSCOBC = 0x000023b0u;
[[maybe_unused]] inline constexpr std::uint32_t R_RXSCOCCK = 0x000023b4u;
[[maybe_unused]] inline constexpr std::uint32_t R_SEG0CSI = 0x000042acu;
[[maybe_unused]] inline constexpr std::uint32_t R_SEG0CSI_EN = 0x000042c4u;
[[maybe_unused]] inline constexpr std::uint32_t R_SPOOF_ASYNC_RST = 0x00000d84u;
[[maybe_unused]] inline constexpr std::uint32_t R_TXFIR0 = 0x00002300u;
[[maybe_unused]] inline constexpr std::uint32_t R_TXFIR2 = 0x00002304u;
[[maybe_unused]] inline constexpr std::uint32_t R_TXFIR4 = 0x00002308u;
[[maybe_unused]] inline constexpr std::uint32_t R_TXFIR6 = 0x0000230cu;
[[maybe_unused]] inline constexpr std::uint32_t R_TXFIR8 = 0x00002310u;
[[maybe_unused]] inline constexpr std::uint32_t R_TXFIRA = 0x00002314u;
[[maybe_unused]] inline constexpr std::uint32_t R_TXFIRC = 0x00002318u;
[[maybe_unused]] inline constexpr std::uint32_t R_TXFIRE = 0x0000231cu;
[[maybe_unused]] inline constexpr std::uint32_t R_UPD_P0 = 0x00000000u;
[[maybe_unused]] inline constexpr std::uint32_t B_UPD_P0_EN = 0x80000000u;
[[maybe_unused]] inline constexpr std::uint32_t R_ADC_FIFO = 0x000020fcu;
[[maybe_unused]] inline constexpr std::uint32_t B_ADC_FIFO_RST = 0xff000000u;
} // namespace phyreg

// MAC-level BB/RF enable registers (same block used by rtw89_mac_*_bb_rf).
constexpr std::uint32_t kRaxSysFuncEn = 0x0002;
constexpr std::uint32_t kBBResetBits = 0x0003; // FEN_BBRSTB|FEN_BB_GLB_RSTN
constexpr std::uint32_t kRaxWlrfCtrl = 0x02F0;
constexpr std::uint32_t kWlrfEnableBits = 0x8282; // WLRF1 7/1, WLRF 7/1
constexpr std::uint32_t kRaxPhyregSet = 0x8040;
constexpr std::uint32_t kPhyregAllCycle = 0x0008;

constexpr std::uint8_t kRfPathA = 0;
constexpr std::uint8_t kRfPathB = 1;
// rtw89_phy_gen_ax.cr_base (phy.c:9438-9439).  Every rtw89_phy_write32 /
// read32 / set / clr / mask goes through io wrappers that add this base.  It
// applies to BB ELM, NCTL (0x8000 -> physical 0x18000), and the direct RF
// windows (logical 0xc000/0xd000 -> physical 0x1c000/0x1d000).  Direct MAC
// registers (SYS_FUNC_EN, WLRF_CTRL, PHYREG_SET, txpwr CRs, PWR_MACID tables)
// use rtw89_write32 and must NOT add it.
constexpr std::uint32_t kPhyCrBase = 0x10000;
constexpr std::uint32_t kRfBaseA = 0xC000;
constexpr std::uint32_t kRfBaseB = 0xD000;
constexpr std::uint32_t kRfMask = 0x000FFFFF; // RFREG_MASK
constexpr std::size_t kRfPageWords = 500;      // RTW89_H2C_RF_PAGE_SIZE
constexpr std::size_t kRfPageCount = 3;        // RTW89_H2C_RF_PAGE_NUM
constexpr std::uint32_t kBypassCrData = 0xBABECAFE;

// The exact selected-entry counts for the pinned rtw8852a_fw-1.bin at
// RFE=1/CV=1 (a future firmware may differ, so these are diagnostics only).
constexpr std::size_t kExpectedBb = 933;
constexpr std::size_t kExpectedRadioA = 1412;
constexpr std::size_t kExpectedRadioB = 1417;
constexpr std::size_t kExpectedNctl = 1036;

// Generic AX H2C header, fw.c:1798-1839.  OUTSRC RF_REG uses category 2,
// class 8/9 for path A/B, function=page, no DONE_ACK.  seq%4==0 forces REC_ACK.
constexpr std::array<std::uint8_t, 8> build_h2c_header(
    std::uint8_t seq, bool rec_ack, bool done_ack, std::uint8_t cat,
    std::uint8_t hclass, std::uint8_t func, std::size_t payload_len) {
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
constexpr auto kRfA0 = build_h2c_header(2, false, false, 2, 8, 0, 500 * 4);
static_assert(kRfA0 == std::array<std::uint8_t, 8>{0x22, 0x00, 0x00, 0x02,
                                                    0xd8, 0x07, 0x00, 0x00});
constexpr auto kRfA2 = build_h2c_header(4, true, false, 2, 8, 2, 412 * 4);
static_assert(kRfA2 == std::array<std::uint8_t, 8>{0x22, 0x02, 0x00, 0x04,
                                                    0x78, 0x46, 0x00, 0x00});
constexpr auto kRfB0 = build_h2c_header(5, false, false, 2, 9, 0, 500 * 4);
static_assert(kRfB0 == std::array<std::uint8_t, 8>{0x26, 0x00, 0x00, 0x05,
                                                    0xd8, 0x07, 0x00, 0x00});

// rtw8852a_bb_cal_txpwr_ref(ref=0): pwr_s10_3=0x138, rf=39, bb=0,
// tssi_ofst=0xac, packed value = (0xac<<18)|(0x138<<9)|0 = 0x02b27000.
constexpr std::uint32_t packed_txpwr_ref_zero() {
  constexpr int base_cw_0db = 0x27;
  const int pwr_s10_3 = base_cw_0db << 3;
  const std::uint32_t bb_pwr_cw = static_cast<std::uint32_t>(pwr_s10_3) & 0x7u;
  int rf_pwr_cw = (static_cast<std::uint32_t>(pwr_s10_3) >> 3) & 0x3fu;
  rf_pwr_cw = std::clamp(rf_pwr_cw, 15, 63);
  const std::uint32_t pwr_cw = (static_cast<std::uint32_t>(rf_pwr_cw) << 3) | bb_pwr_cw;
  const std::uint32_t tssi_ofst_cw = static_cast<std::uint32_t>(0x12c - (16 << 3));
  return (tssi_ofst_cw << 18) | (pwr_cw << 9);
}
constexpr std::uint32_t kTxpwrRefZero = packed_txpwr_ref_zero();
static_assert(kTxpwrRefZero == 0x02b27000u);

} // namespace

struct Rtw8852aPhy::Impl {
  Impl(Rtw89Proxy& proxy_, Rtw8852aDma& dma_, std::uint8_t cv_,
       const PhycapFields& trims_, std::uint8_t first_h2c_seq,
       std::uint8_t xtal_cap_)
      : proxy(proxy_), dma(dma_), cv(cv_), trims(trims_),
        xtal_cap(xtal_cap_), h2c_seq(first_h2c_seq) {}

  Rtw89Proxy& proxy;
  Rtw8852aDma& dma;
  std::uint8_t cv = 0;
  PhycapFields trims;
  std::uint8_t xtal_cap = 0x4a;
  std::function<void(const std::string&)> log;
  std::uint8_t h2c_seq = 0;
  std::uint64_t h2c_sent = 0;
  std::uint64_t rec_acks = 0;
  std::uint64_t done_acks = 0;
  std::uint64_t other_c2h = 0;
  std::size_t bb_selected = 0, bb_written = 0, bb_skipped = 0, bb_delays = 0;
  std::size_t a_selected = 0, a_written = 0, a_h2c_pages = 0, a_h2c_words = 0;
  std::size_t b_selected = 0, b_written = 0, b_h2c_pages = 0, b_h2c_words = 0;
  std::size_t nctl_selected = 0, nctl_written = 0, nctl_skipped = 0, nctl_delays = 0;
  std::size_t txpwr_ref_writes = 0;
  bool bb_rf_reset_done = false;
  bool bb_table_done = false;
  bool rf_tables_done = false;
  bool sethw_done = false;
  bool nctl_done = false;
  bool txpwr_ref_done = false;
  bool power_trim_done = false;

  bool rd32(std::uint32_t address, std::uint32_t& value, std::string& error,
            const char* what) const;
  bool wr32(std::uint32_t address, std::uint32_t value, std::string& error,
            const char* what);
  bool set32(std::uint32_t address, std::uint32_t bits, std::string& error,
             const char* what);
  bool clr32(std::uint32_t address, std::uint32_t bits, std::string& error,
             const char* what);
  bool mask32(std::uint32_t address, std::uint32_t mask, std::uint32_t value,
              std::string& error, const char* what);
  bool rmw_raw(std::uint32_t address, std::uint32_t mask,
               std::uint32_t raw_bits, std::string& error, const char* what);
  bool rd8(std::uint32_t address, std::uint8_t& value, std::string& error,
           const char* what) const;
  bool wr8(std::uint32_t address, std::uint8_t value, std::string& error,
           const char* what);
  bool set8(std::uint32_t address, std::uint8_t bits, std::string& error,
            const char* what);
  bool clr8(std::uint32_t address, std::uint8_t bits, std::string& error,
            const char* what);
  bool mac_rd32(std::uint32_t address, std::uint32_t& value, std::string& error,
                const char* what) const;
  bool mac_wr32(std::uint32_t address, std::uint32_t value, std::string& error,
                const char* what);
  bool mac_set32(std::uint32_t address, std::uint32_t bits, std::string& error,
                 const char* what);
  bool mac_clr32(std::uint32_t address, std::uint32_t bits, std::string& error,
                 const char* what);
  bool mac_mask32(std::uint32_t address, std::uint32_t mask,
                  std::uint32_t value, std::string& error, const char* what);
  bool link_canary(const char* checkpoint, std::string& error);
  void delay_us(std::uint32_t us) const;
  static void table_delay(std::uint32_t address);

  bool rf_read(std::uint8_t path, std::uint32_t address, std::uint32_t& value,
               std::string& error) const;
  bool rf_write(std::uint8_t path, std::uint32_t address, std::uint32_t mask,
                std::uint32_t data, std::string& error);

  bool apply_bb_table(std::span<const ElmRegister> table, const char* name,
                      std::size_t& written, std::size_t& skipped,
                      std::size_t& delays, std::string& error);
  bool apply_rf_table(const ElmElement& table, std::size_t& selected,
                      std::size_t& written, std::size_t& pages,
                      std::size_t& words_sent, std::string& error);
  bool inspect_reports(std::optional<std::uint8_t> wait_seq,
                       std::uint8_t wait_class, std::uint8_t wait_func,
                       bool& matched, std::string& error);
  bool wait_rec_ack(std::uint8_t seq, std::uint8_t hclass, std::uint8_t func,
                    std::string& error);

  bool disable_bb_rf(std::string& error);
  bool enable_bb_rf(std::string& error);
  bool txpwr_unit_init(std::string& error);
  bool bb_reset(std::string& error);
  bool bb_sethw(std::string& error);
  bool preinit_rf_nctl(std::string& error);
  bool txpwr_ref(std::string& error);
  bool power_trim(std::string& error);
  bool ppdu_status(bool enable, std::string& error);
  bool set_channel_20(rtw89::Band band, std::uint8_t channel, std::string& error);
  bool configure_monitor_rx(bool enable, std::string& error);
  bool txpwr_apply_20(rtw89::Band band, std::uint8_t channel, std::string& error);
  bool dm_init_minimal(std::string& error);
  bool dm_cfo_init(std::string& error);
  bool dm_edcca_init(std::string& error);
};

bool Rtw8852aPhy::Impl::rd32(std::uint32_t address, std::uint32_t& value,
                             std::string& error, const char* what) const {
  const std::uint32_t physical = address + kPhyCrBase;
  value = proxy.read32(physical);
  if (proxy.failed() || value == 0xffffffffu || value == 0xeaeaeaeau) {
    error = std::string(what) + ": PHY read logical=" + hex32(address) +
            " physical=" + hex32(physical) + " returned dead-bus value " +
            hex32(value) + (proxy.failed() ? " [proxy failed]" : "");
    return false;
  }
  return true;
}

bool Rtw8852aPhy::Impl::wr32(std::uint32_t address, std::uint32_t value,
                             std::string& error, const char* what) {
  const std::uint32_t physical = address + kPhyCrBase;
  if (!proxy.write32(physical, value)) {
    error = std::string(what) + ": PHY write logical=" + hex32(address) +
            " physical=" + hex32(physical) + " value=" + hex32(value) + " failed";
    return false;
  }
  return true;
}

bool Rtw8852aPhy::Impl::set32(std::uint32_t address, std::uint32_t bits,
                              std::string& error, const char* what) {
  const std::uint32_t physical = address + kPhyCrBase;
  if (!proxy.set32(physical, bits)) {
    error = std::string(what) + ": PHY set " + hex32(bits) + " at logical=" +
            hex32(address) + " physical=" + hex32(physical) + " failed";
    return false;
  }
  return true;
}

bool Rtw8852aPhy::Impl::clr32(std::uint32_t address, std::uint32_t bits,
                              std::string& error, const char* what) {
  const std::uint32_t physical = address + kPhyCrBase;
  if (!proxy.clear32(physical, bits)) {
    error = std::string(what) + ": PHY clear " + hex32(bits) + " at logical=" +
            hex32(address) + " physical=" + hex32(physical) + " failed";
    return false;
  }
  return true;
}

bool Rtw8852aPhy::Impl::mask32(std::uint32_t address, std::uint32_t mask,
                               std::uint32_t value, std::string& error,
                               const char* what) {
  std::uint32_t old = 0;
  if (!rd32(address, old, error, what)) return false;
  if (old == 0xffffffffu) {
    error = std::string(what) + ": PHY RMW old " + hex32(old) + " at logical=" +
            hex32(address) + " physical=" + hex32(address + kPhyCrBase);
    return false;
  }
  return wr32(address, (old & ~mask) | field(value, mask), error, what);
}

bool Rtw8852aPhy::Impl::rmw_raw(std::uint32_t address, std::uint32_t mask,
                                std::uint32_t raw_bits, std::string& error,
                                const char* what) {
  std::uint32_t old = 0;
  if (!rd32(address, old, error, what)) return false;
  return wr32(address, (old & ~mask) | (raw_bits & mask), error, what);
}

bool Rtw8852aPhy::Impl::mac_rd32(std::uint32_t address, std::uint32_t& value,
                                 std::string& error, const char* what) const {
  value = proxy.read32(address);
  if (proxy.failed() || value == 0xffffffffu || value == 0xeaeaeaeau) {
    error = std::string(what) + ": MAC read " + hex32(address) +
            " returned dead-bus value " + hex32(value) +
            (proxy.failed() ? " [proxy failed]" : "");
    return false;
  }
  return true;
}

bool Rtw8852aPhy::Impl::mac_wr32(std::uint32_t address, std::uint32_t value,
                                 std::string& error, const char* what) {
  if (!proxy.write32(address, value)) {
    error = std::string(what) + ": MAC write " + hex32(address) + '=' +
            hex32(value) + " failed";
    return false;
  }
  return true;
}

bool Rtw8852aPhy::Impl::mac_set32(std::uint32_t address, std::uint32_t bits,
                                  std::string& error, const char* what) {
  if (!proxy.set32(address, bits)) {
    error = std::string(what) + ": MAC set " + hex32(bits) + " at " +
            hex32(address) + " failed";
    return false;
  }
  return true;
}

bool Rtw8852aPhy::Impl::mac_clr32(std::uint32_t address, std::uint32_t bits,
                                  std::string& error, const char* what) {
  if (!proxy.clear32(address, bits)) {
    error = std::string(what) + ": MAC clear " + hex32(bits) + " at " +
            hex32(address) + " failed";
    return false;
  }
  return true;
}

bool Rtw8852aPhy::Impl::mac_mask32(std::uint32_t address, std::uint32_t mask,
                                   std::uint32_t value, std::string& error,
                                   const char* what) {
  std::uint32_t old = 0;
  if (!mac_rd32(address, old, error, what)) return false;
  return mac_wr32(address, (old & ~mask) | field(value, mask), error, what);
}

bool Rtw8852aPhy::Impl::link_canary(const char* checkpoint, std::string& error) {
  // These are direct MAC/HAXI-readable registers (rtw89_read32/read8, no
  // cr_base).  0x0000 is R_AX_SYS_ISO_CTRL; WLRF_CTRL must retain the bits
  // set by rtw89_mac_enable_bb_rf and SYS_FUNC_EN keeps the BB reset release.
  std::uint32_t iso = 0, wlrf = 0;
  std::uint8_t sys = 0;
  iso = proxy.read32(0x0000);
  wlrf = proxy.read32(kRaxWlrfCtrl);
  sys = proxy.read8(kRaxSysFuncEn);
  const bool proxy_dead = proxy.failed();
  if (log) {
    std::ostringstream out;
    out << "rtw8852a: link canary [" << checkpoint << "]: SYS_ISO_CTRL(0x0000)="
        << hex32(iso) << " WLRF_CTRL(0x02f0)=" << hex32(wlrf)
        << " SYS_FUNC_EN(0x0002)=" << hex32(sys);
    log(out.str());
  }
  if (proxy_dead || iso == 0xffffffffu || iso == 0xeaeaeaeau ||
      wlrf == 0xffffffffu || wlrf == 0xeaeaeaeau || sys == 0xffu ||
      (wlrf & kWlrfEnableBits) != kWlrfEnableBits || (sys & kBBResetBits) != kBBResetBits) {
    std::ostringstream out;
    out << "link canary failed at [" << checkpoint << ']'
        << ": SYS_ISO_CTRL=" << hex32(iso) << " WLRF_CTRL=" << hex32(wlrf)
        << " SYS_FUNC_EN=" << hex32(sys) << (proxy_dead ? " [proxy failed]" : "");
    error = out.str();
    return false;
  }
  return true;
}

bool Rtw8852aPhy::Impl::rd8(std::uint32_t address, std::uint8_t& value,
                            std::string& error, const char* what) const {
  value = proxy.read8(address);
  if (proxy.failed()) {
    error = std::string(what) + ": 8-bit read " + hex32(address) + " failed";
    return false;
  }
  return true;
}

bool Rtw8852aPhy::Impl::wr8(std::uint32_t address, std::uint8_t value,
                            std::string& error, const char* what) {
  if (!proxy.write8(address, value)) {
    error = std::string(what) + ": 8-bit write " + hex32(address) + " failed";
    return false;
  }
  return true;
}

bool Rtw8852aPhy::Impl::set8(std::uint32_t address, std::uint8_t bits,
                             std::string& error, const char* what) {
  std::uint8_t value = 0;
  if (!rd8(address, value, error, what)) return false;
  return wr8(address, static_cast<std::uint8_t>(value | bits), error, what);
}

bool Rtw8852aPhy::Impl::clr8(std::uint32_t address, std::uint8_t bits,
                             std::string& error, const char* what) {
  std::uint8_t value = 0;
  if (!rd8(address, value, error, what)) return false;
  return wr8(address, static_cast<std::uint8_t>(value & ~bits), error, what);
}

void Rtw8852aPhy::Impl::delay_us(std::uint32_t us) const {
  // Linux uses udelay() in the RF/RFK register paths.  A busy wait avoids the
  // much coarser default Windows timer resolution for these short delays.
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::microseconds(us);
  while (std::chrono::steady_clock::now() < deadline) {
    std::this_thread::yield();
  }
}

void Rtw8852aPhy::Impl::table_delay(std::uint32_t address) {
  // phy.c:1364-1385 and :1706-1725 delay sentinels.
  switch (address) {
    case 0xfe: std::this_thread::sleep_for(50ms); break;
    case 0xfd: std::this_thread::sleep_for(5ms); break;
    case 0xfc: std::this_thread::sleep_for(1ms); break;
    case 0xfb: {
      const auto end = std::chrono::steady_clock::now() + 50us;
      while (std::chrono::steady_clock::now() < end) std::this_thread::yield();
      break;
    }
    case 0xfa: {
      const auto end = std::chrono::steady_clock::now() + 5us;
      while (std::chrono::steady_clock::now() < end) std::this_thread::yield();
      break;
    }
    case 0xf9: {
      const auto end = std::chrono::steady_clock::now() + 1us;
      while (std::chrono::steady_clock::now() < end) std::this_thread::yield();
      break;
    }
    default: break;
  }
}

bool Rtw8852aPhy::Impl::rf_read(std::uint8_t path, std::uint32_t address,
                                std::uint32_t& value, std::string& error) const {
  if (path > kRfPathB) {
    error = "invalid AX RF path " + std::to_string(path);
    return false;
  }
  const std::uint32_t base = path == kRfPathA ? kRfBaseA : kRfBaseB;
  const std::uint32_t direct = base + ((address & 0xffu) << 2);
  const std::uint32_t physical = kPhyCrBase + direct;
  const std::uint32_t raw = proxy.read32(physical);
  if (proxy.failed() || raw == 0xffffffffu || raw == 0xeaeaeaeau) {
    error = "RF read path=" + std::string(path == 0 ? "A" : "B") + " address=" +
            hex32(address & 0xffu) + " logical_direct=" + hex32(direct) +
            " physical=" + hex32(physical) + " old=" + hex32(raw) +
            " [dead bus or proxy failure]";
    return false;
  }
  if ((raw & ~kRfMask) != 0) {
    error = "RF read path=" + std::string(path == 0 ? "A" : "B") + " address=" +
            hex32(address & 0xffu) + " logical_direct=" + hex32(direct) +
            " physical=" + hex32(physical) + " raw=" + hex32(raw) +
            " upper12=" + hex32(raw & ~kRfMask) + " [invalid non-20-bit RF value]";
    return false;
  }
  value = raw & kRfMask;
  return true;
}

bool Rtw8852aPhy::Impl::rf_write(std::uint8_t path, std::uint32_t address,
                                 std::uint32_t mask, std::uint32_t data,
                                 std::string& error) {
  // phy.c:1145-1172 rtw89_phy_write_rf: direct window, 20-bit RMW, then 1 us.
  if (path > kRfPathB) {
    error = "invalid AX RF path " + std::to_string(path);
    return false;
  }
  const std::uint32_t base = path == kRfPathA ? kRfBaseA : kRfBaseB;
  const std::uint32_t direct = base + ((address & 0xffu) << 2);
  const std::uint32_t physical = kPhyCrBase + direct;
  const std::uint32_t rf_mask = mask & kRfMask;
  const std::uint32_t old = proxy.read32(physical);
  std::ostringstream detail;
  detail << "RF write path=" << (path == 0 ? "A" : "B") << " address=0x"
         << std::hex << std::setw(2) << std::setfill('0') << (address & 0xffu)
         << std::dec << " logical_direct=" << hex32(direct) << " physical="
         << hex32(physical) << " mask=" << hex32(rf_mask) << " data=" << hex32(data)
         << " old=" << hex32(old);
  if (proxy.failed() || old == 0xffffffffu || old == 0xeaeaeaeau) {
    error = detail.str() + " [dead bus or proxy failure]";
    return false;
  }
  if ((old & ~kRfMask) != 0) {
    error = detail.str() + " upper12=" + hex32(old & ~kRfMask) +
            " [invalid non-20-bit RF old value]";
    return false;
  }
  const std::uint32_t updated = (old & ~rf_mask) | field(data, rf_mask);
  if (!proxy.write32(physical, updated)) {
    error = detail.str() + " new=" + hex32(updated) + " [write failed]";
    return false;
  }
  delay_us(1);
  return true;
}

bool Rtw8852aPhy::Impl::apply_bb_table(std::span<const ElmRegister> table,
                                       const char* name, std::size_t& written,
                                       std::size_t& skipped, std::size_t& delays,
                                       std::string& error) {
  for (std::size_t i = 0; i < table.size(); ++i) {
    const auto& entry = table[i];
    if (entry.address >= 0xf9 && entry.address <= 0xfe) {
      table_delay(entry.address);
      ++delays;
      continue;
    }
    if (entry.data == kBypassCrData) {
      ++skipped;
      continue;
    }
    // rtw89_phy_write32 -> io->phy_write32 adds phy_def->cr_base=0x10000.
    // There is no BE 0x20000 base extra and no PHY1 offset (dbcc false).
    if ((entry.address & 3u) || entry.address > proxy.bar_len() ||
        kPhyCrBase > proxy.bar_len() ||
        entry.address + 4 > proxy.bar_len() - kPhyCrBase) {
      error = std::string(name) + " ELM entry " + std::to_string(i) +
              " has invalid logical address " + hex32(entry.address) +
              " (physical +cr_base would be " + hex32(entry.address + kPhyCrBase) + ')';
      return false;
    }
    if (!wr32(entry.address, entry.data, error, name)) {
      error += " [ELM entry " + std::to_string(i) + "/" + std::to_string(table.size()) +
               " logical=" + hex32(entry.address) + " physical=" +
               hex32(kPhyCrBase + entry.address) + " data=" + hex32(entry.data) + ']';
      return false;
    }
    ++written;
  }
  return true;
}

bool Rtw8852aPhy::Impl::inspect_reports(std::optional<std::uint8_t> wait_seq,
                                        std::uint8_t wait_class,
                                        std::uint8_t wait_func, bool& matched,
                                        std::string& error) {
  for (const auto& report : dma.take_c2h_reports()) {
    if (report.size() < 12) {
      ++other_c2h;
      if (log) log("rtw8852a: PHY C2H short report ignored (" +
                   std::to_string(report.size()) + " bytes)");
      continue;
    }
    const std::uint32_t w0 = read_le32(report.data());
    const std::uint32_t w1 = read_le32(report.data() + 4);
    const std::uint32_t w2 = read_le32(report.data() + 8);
    const std::uint8_t cat = static_cast<std::uint8_t>(w0 & 3u);
    const std::uint8_t hclass = static_cast<std::uint8_t>((w0 >> 2) & 0x3fu);
    const std::uint8_t func = static_cast<std::uint8_t>((w0 >> 8) & 0xffu);
    if (cat == 1 && hclass == 0 && func == 0) { // MAC C2H info REC_ACK
      ++rec_acks;
      const std::uint8_t ac = static_cast<std::uint8_t>(w2 & 3u);
      const std::uint8_t acl = static_cast<std::uint8_t>((w2 >> 2) & 0x3fu);
      const std::uint8_t af = static_cast<std::uint8_t>((w2 >> 8) & 0xffu);
      const std::uint8_t aseq = static_cast<std::uint8_t>((w2 >> 16) & 0xffu);
      if (log) {
        std::ostringstream out;
        out << "rtw8852a: PHY H2C REC_ACK cat=" << unsigned(ac) << " class="
            << unsigned(acl) << " func=" << unsigned(af) << " seq=" << unsigned(aseq)
            << " w2=" << hex32(w2);
        if (wait_seq && ac == 2 && acl == wait_class && af == wait_func &&
            aseq == *wait_seq) {
          matched = true;
          out << " [matches RF_REG page]";
        }
        log(out.str());
      }
      continue;
    }
    if (cat == 1 && hclass == 0 && func == 1) { // MAC C2H info DONE_ACK
      ++done_acks;
      const std::uint8_t ac = static_cast<std::uint8_t>(w2 & 3u);
      const std::uint8_t acl = static_cast<std::uint8_t>((w2 >> 2) & 0x3fu);
      const std::uint8_t af = static_cast<std::uint8_t>((w2 >> 8) & 0xffu);
      const std::uint8_t ret = static_cast<std::uint8_t>((w2 >> 16) & 0xffu);
      const std::uint8_t aseq = static_cast<std::uint8_t>((w2 >> 24) & 0xffu);
      if (log) {
        std::ostringstream out;
        out << "rtw8852a: PHY observed H2C DONE_ACK cat=" << unsigned(ac)
            << " class=" << unsigned(acl) << " func=" << unsigned(af)
            << " ret=" << unsigned(ret) << " seq=" << unsigned(aseq)
            << " w2=" << hex32(w2);
        log(out.str());
      }
      continue;
    }
    ++other_c2h;
    if (log) {
      std::ostringstream out;
      out << "rtw8852a: PHY non-ACK C2H report cat=" << unsigned(cat)
          << " class=" << unsigned(hclass) << " func=" << unsigned(func)
          << " len=" << (w1 & 0x3fffu) << " (ignored)";
      log(out.str());
    }
  }
  error.clear();
  return true;
}

bool Rtw8852aPhy::Impl::wait_rec_ack(std::uint8_t seq, std::uint8_t hclass,
                                     std::uint8_t func, std::string& error) {
  const auto deadline = std::chrono::steady_clock::now() + 3s;
  do {
    std::string pump_error;
    if (!dma.pump_c2h(pump_error)) {
      error = "C2H pump waiting for RF_REG REC_ACK: " + pump_error;
      return false;
    }
    bool matched = false;
    if (!inspect_reports(seq, hclass, func, matched, error)) return false;
    if (matched) return true;
    std::this_thread::sleep_for(1ms);
  } while (std::chrono::steady_clock::now() < deadline);
  error = "RF_REG H2C REC_ACK timeout cat=2 class=" + std::to_string(hclass) +
          " func(page)=" + std::to_string(func) + " seq=" + std::to_string(seq) +
          " (3s)";
  return false;
}

bool Rtw8852aPhy::Impl::apply_rf_table(const ElmElement& table,
                                       std::size_t& selected, std::size_t& written,
                                       std::size_t& pages, std::size_t& words_sent,
                                       std::string& error) {
  selected = table.selected_entries.size();
  const std::uint8_t path = table.metadata.rf_path;
  if (path > kRfPathB) {
    error = "invalid RF ELM path " + std::to_string(path);
    return false;
  }
  std::vector<std::uint32_t> words;
  words.reserve(std::min(selected, kRfPageWords * kRfPageCount));
  for (std::size_t i = 0; i < table.selected_entries.size(); ++i) {
    const auto& entry = table.selected_entries[i];
    if (entry.address >= 0xf9 && entry.address <= 0xfe) {
      table_delay(entry.address);
      continue;
    }
    if (entry.data == kBypassCrData) continue;
    // AX radio ELM records are plain 8-bit RF addresses (no BE ADSEL bit) and
    // 20-bit data.  Linux stores (reg->addr << 20) | reg->data for every
    // non-delay write after issuing it directly.
    if (entry.address > 0xffu || entry.data > kRfMask) {
      error = "RF ELM" + std::to_string(table.metadata.id) + " entry " +
              std::to_string(i) + " address/data outside AX 8-bit/20-bit range: " +
              hex32(entry.address) + "/" + hex32(entry.data);
      return false;
    }
    if (!rf_write(path, entry.address, kRfMask, entry.data, error)) {
      error += " [RF ELM" + std::to_string(table.metadata.id) + " entry " +
               std::to_string(i) + "/" + std::to_string(table.selected_entries.size()) +
               " addr=" + hex32(entry.address) + " data=" + hex32(entry.data) + ']';
      return false;
    }
    words.push_back((entry.address << 20) | entry.data);
    ++written;
  }
  // If the last direct RF write disconnected the link, catch it before any
  // firmware command is submitted.  Per-entry failures are caught by the RMW
  // read of the following entry with full address/data context.
  if (!link_canary("direct RF ELM writes", error)) return false;
  if (words.size() > kRfPageWords * kRfPageCount) {
    error = "RF ELM" + std::to_string(table.metadata.id) + " has " +
            std::to_string(words.size()) + " words, exceeding AX firmware's " +
            std::to_string(kRfPageWords * kRfPageCount) + "-word limit";
    return false;
  }

  const std::uint8_t hclass = static_cast<std::uint8_t>(8u + path);
  for (std::size_t offset = 0; offset < words.size(); offset += kRfPageWords) {
    const std::size_t count = std::min(kRfPageWords, words.size() - offset);
    const std::uint8_t page = static_cast<std::uint8_t>(offset / kRfPageWords);
    const std::size_t payload_len = count * sizeof(std::uint32_t);
    const std::uint8_t seq = h2c_seq;
    const bool rec_ack = (seq % 4u) == 0u; // AX rtw89_h2c_pkt_set_hdr rule
    const auto header = build_h2c_header(seq, rec_ack, false, 2, hclass, page,
                                         payload_len);
    std::vector<std::uint8_t> frame(8 + payload_len);
    std::memcpy(frame.data(), header.data(), header.size());
    for (std::size_t i = 0; i < count; ++i) {
      store_le32(frame.data() + 8 + i * 4, words[offset + i]);
    }
    if (log) {
      std::ostringstream out;
      out << "rtw8852a: RF_REG H2C path=" << (path == kRfPathA ? 'A' : 'B')
          << " class=" << unsigned(hclass) << " page=" << unsigned(page)
          << " words=" << count << " bytes=" << payload_len << " seq=" << unsigned(seq)
          << " rec_ack=" << rec_ack << " hdr=" << hex32(read_le32(header.data())) << '/'
          << hex32(read_le32(header.data() + 4));
      log(out.str());
    }
    if (!dma.send_h2c(frame, error)) {
      error = "RF ELM" + std::to_string(table.metadata.id) + " path " +
              (path == kRfPathA ? "A" : "B") + " page " + std::to_string(page) +
              " H2C transmit failed: " + error;
      return false;
    }
    ++h2c_seq;
    ++h2c_sent;
    ++pages;
    words_sent += count;
    if (rec_ack) {
      if (!wait_rec_ack(seq, hclass, page, error)) {
        error = "RF ELM" + std::to_string(table.metadata.id) + " path " +
                (path == kRfPathA ? "A" : "B") + " page " + std::to_string(page) +
                ": " + error;
        return false;
      }
    } else {
      // Fire-and-forget in Linux.  Still drain any asynchronous C2H so its
      // content is in the log; absence of an ACK is expected here.
      std::string pump_error;
      if (!dma.pump_c2h(pump_error)) {
        error = "PHY C2H pump after RF page: " + pump_error;
        return false;
      }
      bool dummy = false;
      if (!inspect_reports(std::nullopt, 0, 0, dummy, error)) return false;
    }
  }
  return true;
}

bool Rtw8852aPhy::Impl::disable_bb_rf(std::string& error) {
  // mac.c:4300-4311 rtw89_mac_disable_bb_rf.
  if (!clr8(kRaxSysFuncEn, static_cast<std::uint8_t>(kBBResetBits), error,
            "reset_bb_rf disable SYS_FUNC_EN")
      || !mac_clr32(kRaxWlrfCtrl, kWlrfEnableBits, error, "reset_bb_rf disable WLRF")
      || !clr8(kRaxPhyregSet, static_cast<std::uint8_t>(kPhyregAllCycle), error,
               "reset_bb_rf disable PHYREG cycle"))
    return false;
  return true;
}

bool Rtw8852aPhy::Impl::enable_bb_rf(std::string& error) {
  // mac.c:4287-4298 rtw89_mac_enable_bb_rf.
  if (!set8(kRaxSysFuncEn, static_cast<std::uint8_t>(kBBResetBits), error,
            "reset_bb_rf enable SYS_FUNC_EN")
      || !mac_set32(kRaxWlrfCtrl, kWlrfEnableBits, error, "reset_bb_rf enable WLRF")
      || !set8(kRaxPhyregSet, static_cast<std::uint8_t>(kPhyregAllCycle), error,
               "reset_bb_rf enable PHYREG cycle"))
    return false;
  return true;
}

bool Rtw8852aPhy::Impl::txpwr_unit_init(std::string& error) {
  // rtw8852a.c:1633-1649 rtw8852a_init_txpwr_unit(PHY0), called from
  // rtw89_phy_init_bb_reg after the BB table and before bb_reset.
  // rtw89_mac_txpwr_write32 -> get_txpwr_cr_ax returns the raw MAC address for
  // PHY0/SCC; these do NOT use phy_def->cr_base.
  if (!mac_wr32(phyreg::R_AX_PWR_UL_CTRL2, 0x07763333u, error, "TX power unit UL_CTRL2") ||
      !mac_wr32(phyreg::R_AX_PWR_COEXT_CTRL, 0x01ebf004u, error, "TX power unit COEXT_CTRL") ||
      !mac_wr32(phyreg::R_AX_PWR_UL_CTRL0, 0x0002f8ffu, error, "TX power unit UL_CTRL0"))
    return false;
  return true;
}

bool Rtw8852aPhy::Impl::bb_reset(std::string& error) {
  // rtw8852a.c:1269-1305: reset-all is a 1->0->1 write of B_RSTB_ASYNC_ALL
  // while TX power/TSSI blocks are held in manual state.
  if (!set32(phyreg::R_P0_TXPW_RSTB, phyreg::B_P0_TXPW_RSTB_MANON, error,
             "bb_reset P0 txpw manual")
      || !set32(phyreg::R_P0_TSSI_TRK, phyreg::B_P0_TSSI_TRK_EN, error,
                "bb_reset P0 tssi manual")
      || !set32(phyreg::R_P1_TXPW_RSTB, phyreg::B_P1_TXPW_RSTB_MANON, error,
                "bb_reset P1 txpw manual")
      || !set32(phyreg::R_P1_TSSI_TRK, phyreg::B_P1_TSSI_TRK_EN, error,
                "bb_reset P1 tssi manual"))
    return false;
  if (!mask32(phyreg::R_RSTB_ASYNC, phyreg::B_RSTB_ASYNC_ALL, 1, error,
              "bb_reset assert") ||
      !mask32(phyreg::R_RSTB_ASYNC, phyreg::B_RSTB_ASYNC_ALL, 0, error,
              "bb_reset toggle low") ||
      !mask32(phyreg::R_RSTB_ASYNC, phyreg::B_RSTB_ASYNC_ALL, 1, error,
              "bb_reset release"))
    return false;
  if (!clr32(phyreg::R_P0_TXPW_RSTB, phyreg::B_P0_TXPW_RSTB_MANON, error,
             "bb_reset P0 txpw release")
      || !clr32(phyreg::R_P0_TSSI_TRK, phyreg::B_P0_TSSI_TRK_EN, error,
                "bb_reset P0 tssi release")
      || !clr32(phyreg::R_P1_TXPW_RSTB, phyreg::B_P1_TXPW_RSTB_MANON, error,
                "bb_reset P1 txpw release")
      || !clr32(phyreg::R_P1_TSSI_TRK, phyreg::B_P1_TSSI_TRK_EN, error,
                "bb_reset P1 tssi release"))
    return false;
  return true;
}

bool Rtw8852aPhy::Impl::bb_sethw(std::string& error) {
  // rtw8852a.c:1317-1340 with CV=CBV (<=CCV) and PHY0/SCC only.
  if (!clr32(phyreg::R_P0_EN_SOUND_WO_NDP, phyreg::B_P0_EN_SOUND_WO_NDP, error,
             "bb_sethw P0 sound")
      || !clr32(phyreg::R_P1_EN_SOUND_WO_NDP, phyreg::B_P1_EN_SOUND_WO_NDP, error,
                "bb_sethw P1 sound"))
    return false;
  if (cv <= 2) {
    if (!set32(phyreg::R_RSTB_WATCH_DOG, phyreg::B_P0_RSTB_WATCH_DOG, error,
               "bb_sethw watchdog")
        || !wr32(phyreg::R_BRK_ASYNC_RST_EN_1, 0x864FA000u, error, "bb_sethw BRK1")
        || !wr32(phyreg::R_BRK_ASYNC_RST_EN_2, 0x0000043Fu, error, "bb_sethw BRK2")
        || !wr32(phyreg::R_BRK_ASYNC_RST_EN_3, 0x00007FFFu, error, "bb_sethw BRK3")
        || !set32(phyreg::R_SPOOF_ASYNC_RST, phyreg::B_SPOOF_ASYNC_RST, error,
                  "bb_sethw spoof reset")
        || !set32(phyreg::R_P0_TXPW_RSTB, phyreg::B_P0_TXPW_RSTB_MANON, error,
                  "bb_sethw P0 txpw manual")
        || !set32(phyreg::R_P1_TXPW_RSTB, phyreg::B_P1_TXPW_RSTB_MANON, error,
                  "bb_sethw P1 txpw manual")
        || !set32(phyreg::R_PLCP_HISTOGRAM, phyreg::B_STS_PARSING_TIME, error,
                  "bb_sethw PLCP histogram"))
      return false;
  }
  if (!mask32(phyreg::R_CFO_TRK0, phyreg::B_CFO_TRK_MSK, 0x1f, error,
              "bb_sethw CFO TRK0")
      || !mask32(phyreg::R_CFO_TRK1, phyreg::B_CFO_TRK_MSK, 0x0c, error,
                 "bb_sethw CFO TRK1")
      // Linux writes MAC_SEL for PHY0 and PHY1 with idx(); dbcc_en is false on
      // 8852A/SCC so both resolve to the same physical register/value.
      || !mask32(phyreg::R_MAC_SEL, phyreg::B_MAC_SEL_MOD, 0, error,
                 "bb_sethw MAC_SEL")
      || !clr32(phyreg::R_NDP_BRK0, phyreg::B_NDP_RU_BRK, error, "bb_sethw NDP BRK0")
      || !set32(phyreg::R_NDP_BRK1, phyreg::B_NDP_RU_BRK, error, "bb_sethw NDP BRK1"))
    return false;
  // rtw8852a_bb_macid_ctrl_init: 128 PWR_MACID_LMT_TABLE registers cleared.
  for (std::uint32_t address = phyreg::R_AX_PWR_MACID_LMT_TABLE0;
       address <= phyreg::R_AX_PWR_MACID_LMT_TABLE127; address += 4) {
    // rtw89_mac_txpwr_write32 -> direct MAC register, no phy cr_base.
    if (!mac_wr32(address, 0, error, "bb_sethw PWR_MACID_LMT_TABLE")) return false;
  }
  return true;
}

bool Rtw8852aPhy::Impl::preinit_rf_nctl(std::string& error) {
  // phy.c:2058-2088 rtw89_phy_preinit_rf_nctl_ax for RTL8852A.
  if (!set32(phyreg::R_IOQ_IQK_DPK, 0x3u, error, "NCTL preinit IQK/DPK clock reset") ||
      !set32(phyreg::R_GNT_BT_WGT_EN, 0x1u, error, "NCTL preinit BT weight grant") ||
      !set32(phyreg::R_P0_PATH_RST, 0x08000000u, error, "NCTL preinit P0 path reset") ||
      !set32(phyreg::R_P1_PATH_RST, 0x08000000u, error, "NCTL preinit P1 path reset") ||
      !wr32(phyreg::R_NCTL_CFG, 0x8u, error, "NCTL preinit R_NCTL_CFG"))
    return false;
  const auto deadline = std::chrono::steady_clock::now() + 500ms;
  std::uint32_t value = 0;
  do {
    // rtw89_phy_nctl_poll: write 4 at 0x8080, wait 1 us, read back.  Linux
    // retries every 10 us for 1 ms; Windows gets a bounded 500 ms budget.
    if (!wr32(phyreg::R_NCTL_RW, 0x4u, error, "NCTL poll request")) return false;
    delay_us(1);
    if (!rd32(phyreg::R_NCTL_RW, value, error, "NCTL poll response")) return false;
    if (value == 0x4u) return true;
    delay_us(10);
  } while (std::chrono::steady_clock::now() < deadline);
  error = "NCTL poll timeout: R_NCTL_RW=" + hex32(value) + " expected 0x00000004";
  return false;
}

bool Rtw8852aPhy::Impl::txpwr_ref(std::string& error) {
  // rtw8852a.c:1585-1616 set_txpwr_ref(PHY0): no explicit per-rate table is
  // needed, only the common reference.  ref_ofdm=ref_cck=0 in this path.
  if (!mac_mask32(phyreg::R_AX_PWR_RATE_CTRL, 0x0ffffc00u, 0, error,
                  "txpwr_ref clear RATE_CTRL"))
    return false;
  constexpr std::array<std::uint32_t, 4> addresses{0x5804, 0x5808, 0x7804, 0x7808};
  for (const auto address : addresses) {
    // rtw8852a_bb_cal_txpwr_ref packs bits27:0 directly; mask0x7fffffff has
    // shift 0.  Both ref=0 passes produce kTxpwrRefZero.
    if (!rmw_raw(address, 0x07ffffffu, kTxpwrRefZero, error, "txpwr_ref BB value")) return false;
    ++txpwr_ref_writes;
  }
  return true;
}

bool Rtw8852aPhy::Impl::power_trim(std::string& error) {
  // rtw8852a.c:786-851 thermal_trim/pa_bias_trim.  Fields came from
  // early::read_efuse()/parse_phycap(); unprogrammed trims are 0xff and skipped.
  if (trims.pg_thermal_trim) {
    for (std::uint8_t path = 0; path < 2; ++path) {
      const std::uint8_t value = thermal_trim_setting(trims.thermal_trim[path]);
      if (!rf_write(path, phyreg::RR_TM2, phyreg::RR_TM2_OFF, value, error)) {
        error = "power_trim thermal path " + std::to_string(path) + ": " + error;
        return false;
      }
      if (log) log("rtw8852a: power_trim thermal path=" + std::to_string(path) +
                   " raw=" + hex32(trims.thermal_trim[path]) + " setting=" + hex32(value));
    }
  } else if (log) {
    log("rtw8852a: power_trim thermal: PG trim not programmed, skipped");
  }
  if (trims.pg_pa_bias_trim) {
    for (std::uint8_t path = 0; path < 2; ++path) {
      const std::uint8_t raw = trims.pa_bias_trim[path];
      const auto txg = pa_bias_2g(raw);
      const auto txa = pa_bias_5g(raw);
      if (!rf_write(path, phyreg::RR_BIASA, phyreg::RR_BIASA_TXG, txg, error) ||
          !rf_write(path, phyreg::RR_BIASA, phyreg::RR_BIASA_TXA, txa, error)) {
        error = "power_trim PA bias path " + std::to_string(path) + ": " + error;
        return false;
      }
      if (log) log("rtw8852a: power_trim PA bias path=" + std::to_string(path) +
                   " raw=" + hex32(raw) + " 2G=" + hex32(txg) + " 5G=" + hex32(txa));
    }
  } else if (log) {
    log("rtw8852a: power_trim PA bias: PG trim not programmed, skipped");
  }
  return true;
}

bool Rtw8852aPhy::Impl::ppdu_status(bool enable, std::string& error) {
  // mac.c:6372-6394 rtw89_mac_cfg_ppdu_status_ax(MAC0).  R_AX_PPDU_STAT and
  // R_AX_HW_RPT_FWD are direct MAC registers (rtw89_write32*, no cr_base).
  if (!enable) {
    return mac_clr32(phyreg::R_AX_PPDU_STAT, phyreg::B_AX_PPDU_STAT_RPT_EN, error,
                     "PPDU status disable");
  }
  constexpr std::uint32_t kPpduRpt = phyreg::B_AX_PPDU_STAT_RPT_EN |
      phyreg::B_AX_APP_MAC_INFO_RPT | phyreg::B_AX_APP_PLCP_HDR_RPT |
      phyreg::B_AX_PPDU_STAT_RPT_CRC32;
  if (!mac_wr32(phyreg::R_AX_PPDU_STAT, kPpduRpt, error, "PPDU status enable") ||
      !mac_mask32(phyreg::R_AX_HW_RPT_FWD, phyreg::B_AX_FWD_PPDU_STAT_MASK,
                  phyreg::RTW89_PRPT_DEST_HOST, error, "PPDU status forward to host"))
    return false;
  return true;
}

bool Rtw8852aPhy::Impl::set_channel_20(rtw89::Band band, std::uint8_t channel,
                                        std::string& error) {
  // rtw8852a.c:875-1380, 1390-1458, 875-912.  This implements the 20 MHz MAC/BB
  // tune for both bands.  The 2.4G path is the hardware-validated M5 path;
  // the 5G path follows Linux's is_2g / cck_en branches.  No scheduler traffic
  // exists yet, so stop/resume_sch_tx are intentionally omitted. Both bands
  // apply their matching static WW 20MHz TXPWR plan before enter/exit completes.
  const bool is_2g = band == rtw89::Band::Ghz2;
  const bool valid_2g = channel >= 1 && channel <= 14;
  const bool valid_5g = rtw89::make_channel(rtw89::Band::Ghz5, channel, 0, 20).has_value();
  if ((is_2g && !valid_2g) || (!is_2g && !valid_5g)) {
    error = std::string("unsupported ") + (is_2g ? "2.4 GHz channel 1..14" : "5 GHz 20 MHz channel") +
            " (requested channel " + std::to_string(channel) + ")";
    return false;
  }
  if (log) log("rtw8852a: set_channel enter channel=" + std::to_string(channel) +
               " band=" + (is_2g ? "2.4GHz" : "5GHz") + " width=20MHz");

  // ---- set_channel_help(enter=true) ----
  if (!ppdu_status(false, error)) {
    error = "channel enter PPDU status disable: " + error;
    return false;
  }
  // rtw8852a_dfs_en(false): R_UPD_P0 is BB logical 0, physical 0x10000.
  if (!mask32(phyreg::R_UPD_P0, phyreg::B_UPD_P0_EN, 0, error,
              "channel enter DFS disable")) {
    return false;
  }
  // rtw8852a_tssi_cont_en_phyidx(false): hold both paths in manual mode.
  for (const std::uint32_t address : {phyreg::R_P0_TXPW_RSTB, phyreg::R_P0_TSSI_TRK,
                                      phyreg::R_P1_TXPW_RSTB, phyreg::R_P1_TSSI_TRK}) {
    if (!mask32(address, phyreg::B_P0_TXPW_RSTB_MANON, 1, error,
                "channel enter TSSI/TXPW continuous disable")) {
      return false;
    }
  }
  // rtw8852a_adc_en(false): reset ADC FIFO (four high bits all set).
  if (!mask32(phyreg::R_ADC_FIFO, phyreg::B_ADC_FIFO_RST, 0xf, error,
              "channel enter ADC reset")) {
    return false;
  }
  std::this_thread::sleep_for(40ms); // Linux fsleep(40)
  if (!mask32(phyreg::R_RSTB_ASYNC, phyreg::B_RSTB_ASYNC_ALL, 0, error,
              "channel enter BB reset assert")) {
    return false;
  }

  // ---- rtw8852a_set_channel_mac: 2.4G 20MHz ----
  // rtw89_write8_clr(R_AX_WMAC_RFMOD, RFMOD_MASK=0x3).
  if (!clr8(phyreg::R_AX_WMAC_RFMOD,
            static_cast<std::uint8_t>(phyreg::B_AX_WMAC_RFMOD_MASK), error,
            "channel MAC RFMOD 20MHz") ||
      !mac_wr32(phyreg::R_AX_TX_SUB_CARRIER_VALUE, 0, error,
                "channel MAC TX subcarrier 20MHz")) {
    return false;
  }
  // rtw8852a.c:914-919: 5G sets CHECK_CCK_EN|RTS_LIMIT_IN_OFDM6; 2.4G clears.
  constexpr std::uint8_t kRateCheckBits = static_cast<std::uint8_t>(
      phyreg::B_AX_CHECK_CCK_EN | phyreg::B_AX_RTS_LIMIT_IN_OFDM6);
  if (is_2g) {
    if (!clr8(phyreg::R_AX_TXRATE_CHK, kRateCheckBits, error,
              "channel MAC clear CCK rate check (2.4GHz)")) return false;
  } else {
    if (!set8(phyreg::R_AX_TXRATE_CHK, kRateCheckBits, error,
              "channel MAC set CCK rate check (5GHz)")) return false;
  }

  // ---- rtw8852a_set_channel_bb ----
  constexpr std::array<std::uint32_t, 14> kBarker{
      0x1cfea, 0x1d0e1, 0x1d1d7, 0x1d2cd, 0x1d3c3, 0x1d4b9, 0x1d5b0,
      0x1d6a6, 0x1d79c, 0x1d892, 0x1d988, 0x1da7f, 0x1db75, 0x1ddc4};
  constexpr std::array<std::uint32_t, 14> kCck{
      0x27de3, 0x27f35, 0x28088, 0x281da, 0x2832d, 0x2847f, 0x285d2,
      0x28724, 0x28877, 0x289c9, 0x28b1c, 0x28c6e, 0x28dc1, 0x290ed};
  // rtw8852a_ctrl_sco_cck for BW20 is 2.4G-only (cck_en = channel <= 14).
  // 5G skips both threshold writes and leaves the registers untouched.
  if (is_2g) {
    const std::uint8_t ch_element = static_cast<std::uint8_t>(channel - 1);
    if (!mask32(phyreg::R_RXSCOBC, phyreg::B_RXSCOBC_TH, kBarker[ch_element], error,
                "channel SCO barker threshold") ||
        !mask32(phyreg::R_RXSCOCCK, phyreg::B_RXSCOCCK_TH, kCck[ch_element], error,
                "channel SCO CCK threshold")) {
      return false;
    }
  }

  // rtw8852a_ctrl_ch: RF RR_CFGCH(0x18) on A and B, clear bits0x303ff then
  // program central channel.  For channel <=14 no BAND0/BAND1 bits are added.
  for (std::uint8_t path = 0; path < 2; ++path) {
    std::uint32_t val = 0;
    if (!rf_read(path, phyreg::RR_CFGCH, val, error)) {
      error = "channel RF_CFGCH read path " + std::to_string(path) + ": " + error;
      return false;
    }
    val &= ~0x000303ffu;
    val |= channel;
    if (channel > 14) val |= (1u << 16) | (1u << 8);
    if (!rf_write(path, phyreg::RR_CFGCH, kRfMask, val, error)) {
      error = "channel RF_CFGCH write path " + std::to_string(path) + ": " + error;
      return false;
    }
  }
  // rtw8852a_ctrl_ch: path A TIA select / path B P1_MODE_SEL = is_2g?1:0.
  // FC0_BW_INV is the Linux rtw8852a_sco_mapping(central_ch) compensation.
  // BANDEDGE_EN is enabled only for 2.4G.
  const std::uint32_t path_band = is_2g ? 1u : 0u;
  std::uint32_t sco_comp = 0;
  if (channel == 1) sco_comp = 109;
  else if (channel >= 2 && channel <= 6) sco_comp = 108;
  else if (channel >= 7 && channel <= 10) sco_comp = 107;
  else if (channel >= 11 && channel <= 14) sco_comp = 106;
  else if (channel == 36 || channel == 38) sco_comp = 51;
  else if (channel >= 40 && channel <= 58) sco_comp = 50;
  else if (channel >= 60 && channel <= 64) sco_comp = 49;
  else if (channel == 100 || channel == 102) sco_comp = 48;
  else if (channel >= 104 && channel <= 126) sco_comp = 47;
  else if (channel >= 128 && channel <= 151) sco_comp = 46;
  else if (channel >= 153 && channel <= 177) sco_comp = 45;
  if (!mask32(phyreg::R_PATH0_TIA_ERR_G1, phyreg::B_PATH0_TIA_ERR_G1_SEL,
              path_band, error, "channel path A TIA band select") ||
      !mask32(phyreg::R_P1_MODE, phyreg::B_P1_MODE_SEL, path_band, error,
              "channel path B mode band select") ||
      !mask32(phyreg::R_FC0_BW, phyreg::B_FC0_BW_INV, sco_comp, error,
              "channel FC0 BW inverse SCO mapping") ||
      !mask32(phyreg::R_BANDEDGE, phyreg::B_BANDEDGE_EN, path_band, error,
              "channel band edge band enable")) {
    return false;
  }

  // rtw8852a_ctrl_ch CCK TX FIR coefficients (non-channel-14 defaults).
  struct TxFir {
    std::uint32_t address;
    std::uint32_t mask;
    std::uint32_t value;
  };
  constexpr std::array<TxFir, 8> normal_fir{{
      {phyreg::R_TXFIR0, phyreg::B_TXFIR_C01, 0x3d23ff},
      {phyreg::R_TXFIR2, phyreg::B_TXFIR_C23, 0x29b354},
      {phyreg::R_TXFIR4, phyreg::B_TXFIR_C45, 0x0fc1c8},
      {phyreg::R_TXFIR6, phyreg::B_TXFIR_C67, 0xfdb053},
      {phyreg::R_TXFIR8, phyreg::B_TXFIR_C89, 0xf86f9a},
      {phyreg::R_TXFIRA, phyreg::B_TXFIR_CAB, 0xfaef92},
      {phyreg::R_TXFIRC, phyreg::B_TXFIR_CCD, 0xfe5fcc},
      {phyreg::R_TXFIRE, phyreg::B_TXFIR_CEF, 0xffdff5}}};
  constexpr std::array<TxFir, 8> ch14_fir{{
      {phyreg::R_TXFIR0, phyreg::B_TXFIR_C01, 0x3b13ff},
      {phyreg::R_TXFIR2, phyreg::B_TXFIR_C23, 0x1c42de},
      {phyreg::R_TXFIR4, phyreg::B_TXFIR_C45, 0xfdb0ad},
      {phyreg::R_TXFIR6, phyreg::B_TXFIR_C67, 0xf60f6e},
      {phyreg::R_TXFIR8, phyreg::B_TXFIR_C89, 0xfd8f92},
      {phyreg::R_TXFIRA, phyreg::B_TXFIR_CAB, 0x02d011},
      {phyreg::R_TXFIRC, phyreg::B_TXFIR_CCD, 0x01c02c},
      {phyreg::R_TXFIRE, phyreg::B_TXFIR_CEF, 0xfff00a}}};
  for (const auto& fir : (channel == 14 ? ch14_fir : normal_fir)) {
    if (!mask32(fir.address, fir.mask, fir.value, error, "channel CCK TXFIR")) return false;
  }

  // rtw8852a_ctrl_bw(20MHz): FC0_BW_SET=0, CHBW_MOD_SBW=0, PRICH=0.
  if (!mask32(phyreg::R_FC0_BW, phyreg::B_FC0_BW_SET, 0, error,
              "channel FC0 BW set 20MHz") ||
      !mask32(phyreg::R_CHBW_MOD, phyreg::B_CHBW_MOD_SBW, 0, error,
              "channel CHBW SBW 20MHz") ||
      !mask32(phyreg::R_CHBW_MOD, phyreg::B_CHBW_MOD_PRICH, 0, error,
              "channel CHBW PRICH 20MHz")) {
    return false;
  }
  // rtw8852a_bw_setting(20, A/B): ADC sel=0, WBADC sel=2, RF CFGCH bits
  // 11:10=both set.  DBCC is false so both physical paths are tuned.
  for (std::uint8_t path = 0; path < 2; ++path) {
    const std::uint32_t adc_sel = path == 0 ? 0x12d0u : 0x32d0u;
    const std::uint32_t wbadc_sel = path == 0 ? 0x12ecu : 0x32ecu;
    if (!mask32(adc_sel, 0x6000u, 0, error, "channel BW ADC select") ||
        !mask32(wbadc_sel, 0x0030u, 2, error, "channel BW WBADC select")) {
      return false;
    }
    std::uint32_t val = 0;
    if (!rf_read(path, phyreg::RR_CFGCH, val, error)) {
      error = "channel BW RF_CFGCH read path " + std::to_string(path) + ": " + error;
      return false;
    }
    val &= ~((1u << 11) | (1u << 10));
    val |= (1u << 11) | (1u << 10); // BW20
    if (!rf_write(path, phyreg::RR_CFGCH, kRfMask, val, error)) {
      error = "channel BW RF_CFGCH write path " + std::to_string(path) + ": " + error;
      return false;
    }
  }

  // rtw8852a_set_channel_bb: cck_en = channel <= 14. 2.4G clears
  // RXCCA_DIS; 5G sets RXCCA_DIS=1 and runs rtw8852a_bbrst_for_rfk:
  // set P0/P1_TSSI_TRK bit30 -> RSTB_ASYNC all 1,0,1 -> clear both TSSI_TRK
  // bits -> udelay(1).
  if (is_2g) {
    if (!mask32(phyreg::R_RXCCA, phyreg::B_RXCCA_DIS, 0, error,
                "channel 2G RXCCA enable")) {
      return false;
    }
  } else {
    if (!mask32(phyreg::R_RXCCA, phyreg::B_RXCCA_DIS, 1, error,
                "channel 5G RXCCA disable CCK metric") ||
        !set32(phyreg::R_P0_TSSI_TRK, phyreg::B_P0_TSSI_TRK_EN, error,
               "channel 5G bbrst_for_rfk P0 TSSI_TRK set") ||
        !set32(phyreg::R_P1_TSSI_TRK, phyreg::B_P1_TSSI_TRK_EN, error,
               "channel 5G bbrst_for_rfk P1 TSSI_TRK set") ||
        !mask32(phyreg::R_RSTB_ASYNC, phyreg::B_RSTB_ASYNC_ALL, 1, error,
                "channel 5G bbrst_for_rfk reset1") ||
        !mask32(phyreg::R_RSTB_ASYNC, phyreg::B_RSTB_ASYNC_ALL, 0, error,
                "channel 5G bbrst_for_rfk reset0") ||
        !mask32(phyreg::R_RSTB_ASYNC, phyreg::B_RSTB_ASYNC_ALL, 1, error,
                "channel 5G bbrst_for_rfk release") ||
        !clr32(phyreg::R_P0_TSSI_TRK, phyreg::B_P0_TSSI_TRK_EN, error,
               "channel 5G bbrst_for_rfk P0 TSSI_TRK clear") ||
        !clr32(phyreg::R_P1_TSSI_TRK, phyreg::B_P1_TSSI_TRK_EN, error,
               "channel 5G bbrst_for_rfk P1 TSSI_TRK clear")) {
      return false;
    }
    delay_us(1);
  }
  // rtw8852a_spur_elimination: ch153/ch151 special notches; all other
  // supported 5G and 2.4G channels take the disable/clear else branch.
  if (channel == 153 || channel == 151) {
    const std::uint32_t csi_idx = channel == 153 ? 0x7c0u : 0x40u;
    if (!mask32(phyreg::R_P0_NBIIDX, phyreg::B_P0_NBIIDX_VAL, 0x210, error,
                "channel spur P0 NBIIDX VAL") ||
        !mask32(phyreg::R_P1_NBIIDX, phyreg::B_P1_NBIIDX_VAL, 0x210, error,
                "channel spur P1 NBIIDX VAL") ||
        !mask32(phyreg::R_SEG0CSI, phyreg::B_SEG0CSI_IDX, csi_idx, error,
                "channel spur SEG0CSI IDX") ||
        !mask32(phyreg::R_P0_NBIIDX, phyreg::B_P0_NBIIDX_NOTCH_EN, 1, error,
                "channel spur P0 notch enable") ||
        !mask32(phyreg::R_P1_NBIIDX, phyreg::B_P1_NBIIDX_NOTCH_EN, 1, error,
                "channel spur P1 notch enable") ||
        !mask32(phyreg::R_SEG0CSI_EN, phyreg::B_SEG0CSI_EN, 1, error,
                "channel spur CSI enable")) {
      return false;
    }
  } else if (channel == 155) {
    // Not a legal 20MHz primary on this chip, but keep the Linux branch for
    // completeness if a wider-channel caller later supplies central_ch=155.
    if (!mask32(phyreg::R_P0_NBIIDX, phyreg::B_P0_NBIIDX_VAL, 0x2d0, error,
                "channel spur P0 NBIIDX VAL ch155") ||
        !mask32(phyreg::R_P1_NBIIDX, phyreg::B_P1_NBIIDX_VAL, 0x2d0, error,
                "channel spur P1 NBIIDX VAL ch155") ||
        !mask32(phyreg::R_SEG0CSI, phyreg::B_SEG0CSI_IDX, 0x740, error,
                "channel spur SEG0CSI IDX ch155") ||
        !mask32(phyreg::R_P0_NBIIDX, phyreg::B_P0_NBIIDX_NOTCH_EN, 1, error,
                "channel spur P0 notch enable ch155") ||
        !mask32(phyreg::R_P1_NBIIDX, phyreg::B_P1_NBIIDX_NOTCH_EN, 1, error,
                "channel spur P1 notch enable ch155") ||
        !mask32(phyreg::R_SEG0CSI_EN, phyreg::B_SEG0CSI_EN, 1, error,
                "channel spur CSI enable ch155")) {
      return false;
    }
  } else {
    for (const std::uint32_t address : {phyreg::R_P0_NBIIDX, phyreg::R_P1_NBIIDX}) {
      const std::uint32_t mask = address == phyreg::R_P0_NBIIDX
                                     ? phyreg::B_P0_NBIIDX_NOTCH_EN
                                     : phyreg::B_P1_NBIIDX_NOTCH_EN;
      if (!mask32(address, mask, 0, error, "channel spur notch disable")) return false;
    }
    if (!mask32(phyreg::R_SEG0CSI_EN, phyreg::B_SEG0CSI_EN, 0, error,
                "channel spur CSI disable")) return false;
  }
  if (!mask32(phyreg::R_MAC_PIN_SEL, phyreg::B_CH_IDX_SEG0, channel, error,
              "channel MAC pin primary channel") ||
      !mask32(phyreg::R_RSTB_ASYNC, phyreg::B_RSTB_ASYNC_ALL, 1, error,
              "channel BB reset toggle 1") ||
      !mask32(phyreg::R_RSTB_ASYNC, phyreg::B_RSTB_ASYNC_ALL, 0, error,
              "channel BB reset toggle 0") ||
      !mask32(phyreg::R_RSTB_ASYNC, phyreg::B_RSTB_ASYNC_ALL, 1, error,
              "channel BB reset release")) {
    return false;
  }

  // Linux __rtw89_set_channel: chip->ops->set_channel -> chip->ops->set_txpwr
  // -> rtw89_chip_set_channel_done (set_channel_help exit).  Apply the matching
  // band's 20MHz static-default WW TX power plan (2.4G original verified table,
  // or M4 5G Linux WW default table) while entered; exit restores PPDU/ADC/TXPW.
  if (!txpwr_apply_20(band, channel, error)) {
    error = "rtw8852a_set_txpwr: " + error;
    return false;
  }

  // ---- set_channel_help(enter=false) ----
  // Linux order: ppdu status restore -> ADC on -> DFS on -> TSSI/TXPW
  // continuous on -> BB reset release -> resume scheduler (no traffic here).
  if (!ppdu_status(true, error)) {
    error = "channel exit PPDU status enable: " + error;
    return false;
  }
  if (!mask32(phyreg::R_ADC_FIFO, phyreg::B_ADC_FIFO_RST, 0, error,
              "channel exit ADC enable")) {
    return false;
  }
  if (!mask32(phyreg::R_UPD_P0, phyreg::B_UPD_P0_EN, 1, error,
              "channel exit DFS enable")) {
    return false;
  }
  for (const std::uint32_t address : {phyreg::R_P0_TXPW_RSTB, phyreg::R_P0_TSSI_TRK,
                                      phyreg::R_P1_TXPW_RSTB, phyreg::R_P1_TSSI_TRK}) {
    if (!mask32(address, phyreg::B_P0_TXPW_RSTB_MANON, 0, error,
                "channel exit TSSI continuous enable")) {
      return false;
    }
  }
  if (!mask32(phyreg::R_RSTB_ASYNC, phyreg::B_RSTB_ASYNC_ALL, 1, error,
              "channel exit BB reset release")) {
    return false;
  }

  // Readback summary; values are diagnostics, errors above are authoritative.
  std::uint32_t cfa = 0, cfb = 0, fc0bw = 0, pin = 0;
  std::uint32_t bandedge = 0, tia = 0, p1mode = 0, rxcca = 0, txratechk = 0;
  const bool diag = rf_read(kRfPathA, phyreg::RR_CFGCH, cfa, error) &&
                    rf_read(kRfPathB, phyreg::RR_CFGCH, cfb, error) &&
                    rd32(phyreg::R_FC0_BW, fc0bw, error, "channel FC0_BW readback") &&
                    rd32(phyreg::R_MAC_PIN_SEL, pin, error, "channel MAC_PIN_SEL readback") &&
                    rd32(phyreg::R_BANDEDGE, bandedge, error, "channel BANDEDGE readback") &&
                    rd32(phyreg::R_PATH0_TIA_ERR_G1, tia, error, "channel TIA readback") &&
                    rd32(phyreg::R_P1_MODE, p1mode, error, "channel P1_MODE readback") &&
                    rd32(phyreg::R_RXCCA, rxcca, error, "channel RXCCA readback") &&
                    mac_rd32(phyreg::R_AX_TXRATE_CHK, txratechk, error, "channel TXRATE_CHK readback");
  if (!diag) {
    error = "channel post-tune readback: " + error;
    return false;
  }
  if (log) {
    std::ostringstream out;
    out << "rtw8852a: set_channel complete: channel=" << unsigned(channel)
        << " band=" << (is_2g ? "2.4GHz" : "5GHz") << " width=20MHz primary=" << unsigned(channel)
        << " central=" << unsigned(channel) << " sco_comp=" << sco_comp
        << " RF_CFGCH_A=" << hex32(cfa)
        << " RF_CFGCH_B=" << hex32(cfb) << " FC0_BW=" << hex32(fc0bw)
        << " FC0_BW_INV=" << hex32(fc0bw & phyreg::B_FC0_BW_INV)
        << " BANDEDGE=" << hex32(bandedge) << " TIA_G1=" << hex32(tia)
        << " P1_MODE=" << hex32(p1mode) << " RXCCA=" << hex32(rxcca)
        << " TXRATE_CHK=" << hex32(txratechk)
        << " MAC_PIN_SEL=" << hex32(pin)
        << (is_2g ? " TXPWR=static-WW-default(2.4G20) RFK=separate"
                  : " TXPWR=static-WW-default(5G20) M4-TX-enabled RFK=separate");
    log(out.str());
  }
  return true;
}

bool Rtw8852aPhy::Impl::configure_monitor_rx(bool enable, std::string& error) {
  // Linux AX has one R_AX_RX_FLTR_OPT (0xCE20); there is no OPT_2/OPT_3 in
  // this snapshot.  Preserve the RMAC MPDU limit field [21:16]=23 set by
  // rmac_init_ax.  Monitor policy mirrors the existing ND/BE translation:
  // SNIFFER_MODE + multicast + broadcast, UID_FILTER=15 and FTM_REQ common.
  // The normal error-drop policy is retained; management/control/data type
  // tables already point every subtype to host (0x55555555).
  std::uint32_t current = 0;
  if (!mac_rd32(phyreg::R_AX_RX_FLTR_OPT, current, error, "RX_FLTR_OPT read"))
    return false;
  constexpr std::uint32_t kMpduLimitMask = 0x003f0000u;
  constexpr std::uint32_t kMonitorFilter =
      (0x0fu << 24) | phyreg::B_AX_A_FTM_REQ | phyreg::B_AX_SNIFFER_MODE |
      phyreg::B_AX_A_MC | phyreg::B_AX_A_BC;
  const std::uint32_t wanted =
      (current & kMpduLimitMask) |
      (enable ? kMonitorFilter : 0x030044beu /* DEFAULT_AX_RX_FLTR */);
  if (enable) {
    // Reassert all three frame-type tables to host.  AX encodes the target as
    // alternating bits, so 0x55555555 is RX_FLTR_FRAME_TO_HOST (not 0xffffffff).
    if (!mac_wr32(0xCE28u, 0x55555555u, error, "monitor MGNT filter to host") ||
        !mac_wr32(0xCE24u, 0x55555555u, error, "monitor CTRL filter to host") ||
        !mac_wr32(0xCE2Cu, 0x55555555u, error, "monitor DATA filter to host")) {
      return false;
    }
  }
  if (!mac_wr32(phyreg::R_AX_RX_FLTR_OPT, wanted, error, "RX_FLTR_OPT monitor config") ||
      !mac_clr32(phyreg::R_AX_RX_FUNCTION_STOP, phyreg::B_AX_HDR_RX_STOP, error,
                 "RX HDR stop clear")) {
    return false;
  }
  if (!ppdu_status(enable, error)) return false;
  std::uint32_t readback = 0, ppdu = 0, hw_fwd = 0;
  if (!mac_rd32(phyreg::R_AX_RX_FLTR_OPT, readback, error, "RX_FLTR_OPT readback") ||
      !mac_rd32(phyreg::R_AX_PPDU_STAT, ppdu, error, "PPDU_STAT readback") ||
      !mac_rd32(phyreg::R_AX_HW_RPT_FWD, hw_fwd, error, "HW_RPT_FWD readback")) return false;
  if (log) {
    std::ostringstream out;
    out << "rtw8852a: monitor RX " << (enable ? "enabled" : "restored default")
        << ": RX_FLTR_OPT=0x" << std::hex << readback << " (sniffer="
        << ((readback & phyreg::B_AX_SNIFFER_MODE) ? 1 : 0)
        << " MC=" << ((readback & phyreg::B_AX_A_MC) ? 1 : 0)
        << " BC=" << ((readback & phyreg::B_AX_A_BC) ? 1 : 0)
        << " FTM_REQ=" << ((readback & phyreg::B_AX_A_FTM_REQ) ? 1 : 0)
        << " MPDU_MAX_FIELD=" << ((readback & kMpduLimitMask) >> 16)
        << ") PPDU_STAT=0x" << ppdu << " HW_RPT_FWD=0x"
        << hw_fwd << std::dec;
    log(out.str());
  }
  return true;
}

bool Rtw8852aPhy::Impl::dm_cfo_init(std::string& error) {
  // rtw89_phy_cfo_init -> crystal cap from efuse xtal_k, then dcfo_comp_init.
  // RTL8852A cfo_hw_comp=false: R_DCFO=1 and clear PWR_UL_CFO in MAC UL_CTRL2.
  constexpr std::uint32_t kXtalOnCtrl0 = 0x0280;
  constexpr std::uint32_t kXtalScXoMask = 0x00fe0000; // bits23:17
  constexpr std::uint32_t kXtalScXiMask = 0x0001fc00; // bits16:10
  constexpr std::uint32_t kDcfoOpt = 0x4494;          // + cr_base
  constexpr std::uint32_t kDcfoWeight = 0x4490;
  constexpr std::uint32_t kDcfo = 0x4264;
  constexpr std::uint32_t kPwrUlCtrl2 = 0xD248;
  std::uint32_t before_xtal = 0, before_opt = 0, before_weight = 0, before_dcfo = 0, before_ul = 0;
  if (!mac_rd32(kXtalOnCtrl0, before_xtal, error, "CFO pre XTAL_ON_CTRL0")) return false;
  if (!rd32(kDcfoOpt, before_opt, error, "CFO pre DCFO_OPT")) return false;
  if (!rd32(kDcfoWeight, before_weight, error, "CFO pre DCFO_WEIGHT")) return false;
  if (!rd32(kDcfo, before_dcfo, error, "CFO pre DCFO")) return false;
  if (!mac_rd32(kPwrUlCtrl2, before_ul, error, "CFO pre PWR_UL_CTRL2")) return false;
  const std::uint8_t cap = static_cast<std::uint8_t>(xtal_cap & 0x7fu);
  if (!mac_mask32(kXtalOnCtrl0, kXtalScXoMask, cap, error, "CFO crystal cap XO")) return false;
  if (!mac_mask32(kXtalOnCtrl0, kXtalScXiMask, cap, error, "CFO crystal cap XI")) return false;
  // rtw89_dcfo_comp_init: valid seg0=1 (bit29), weighting=8 (bits27:24),
  // then AX non-HW-comp path R_DCFO=1 and clear AX_PWR_UL_CTRL2[2:0].
  if (!mask32(kDcfoOpt, 1u << 29, 1, error, "CFO DCFO_OPT valid_0")) return false;
  if (!mask32(kDcfoWeight, 0x0f000000u, 8, error, "CFO DCFO_WEIGHT")) return false;
  if (!mask32(kDcfo, 0x000000ffu, 1, error, "CFO DCFO enable")) return false;
  if (!mac_mask32(kPwrUlCtrl2, 0x00000007u, 0, error, "CFO clear PWR_UL_CTRL2")) return false;
  std::uint32_t after_xtal = 0, after_opt = 0, after_weight = 0, after_dcfo = 0, after_ul = 0;
  if (!mac_rd32(kXtalOnCtrl0, after_xtal, error, "CFO post XTAL_ON_CTRL0")) return false;
  if (!rd32(kDcfoOpt, after_opt, error, "CFO post DCFO_OPT")) return false;
  if (!rd32(kDcfoWeight, after_weight, error, "CFO post DCFO_WEIGHT")) return false;
  if (!rd32(kDcfo, after_dcfo, error, "CFO post DCFO")) return false;
  if (!mac_rd32(kPwrUlCtrl2, after_ul, error, "CFO post PWR_UL_CTRL2")) return false;
  if (log) {
    std::ostringstream out;
    out << "rtw8852a: DM cfo_init (Linux rtw89_phy_cfo_init minimal): efuse_xtal_cap="
        << hex32(cap) << " XTAL_ON_CTRL0[0280] pre=" << hex32(before_xtal)
        << " post=" << hex32(after_xtal) << " (XO cap=" << unsigned((after_xtal & kXtalScXoMask) >> 17)
        << " XI cap=" << unsigned((after_xtal & kXtalScXiMask) >> 10) << ')'
        << " DCFO_OPT[14494] " << hex32(before_opt) << "->" << hex32(after_opt)
        << " DCFO_WEIGHT[14490] " << hex32(before_weight) << "->" << hex32(after_weight)
        << " DCFO[14264] " << hex32(before_dcfo) << "->" << hex32(after_dcfo)
        << " PWR_UL_CTRL2[D248] " << hex32(before_ul) << "->" << hex32(after_ul);
    log(out.str());
  }
  return true;
}

bool Rtw8852aPhy::Impl::dm_edcca_init(std::string& error) {
  // rtw89_phy_edcca_init for AX 8852A: the non-8922 branch is one write,
  // rtw8852a_edcca_regs.tx_collision_t2r_st=R_TX_COLLISION_T2R_ST (logical
  // 0x0C70, cr_base applies), B_TX_COLLISION_T2R_ST_M bits25:20 = 0x29.
  constexpr std::uint32_t kTxCollisionT2rSt = 0x0C70;
  constexpr std::uint32_t kMask = 0x03f00000u;
  std::uint32_t before = 0, after = 0;
  if (!rd32(kTxCollisionT2rSt, before, error, "EDCCA pre TX_COLLISION_T2R_ST")) return false;
  if (!mask32(kTxCollisionT2rSt, kMask, 0x29, error, "EDCCA tx_collision_t2r_st=0x29")) return false;
  if (!rd32(kTxCollisionT2rSt, after, error, "EDCCA post TX_COLLISION_T2R_ST")) return false;
  if (log) {
    std::ostringstream out;
    out << "rtw8852a: DM edcca_init (Linux rtw89_phy_edcca_init exact 8852A action): "
        "TX_COLLISION_T2R_ST[10C70] field=0x" << std::hex << ((after & kMask) >> 20)
        << std::dec << " pre=" << hex32(before) << " post=" << hex32(after)
        << " mask=0x03f00000 expected_field=0x29";
    log(out.str());
    if ((after & kMask) != 0x02900000u) {
      log("rtw8852a: WARNING EDCCA TX_COLLISION_T2R_ST readback field differs from expected 0x29; continuing");
    }
  }
  return true;
}

bool Rtw8852aPhy::Impl::dm_init_minimal(std::string& error) {
  // Only deterministic TX/CCA-relevant pieces of rtw89_phy_dm_init are run:
  // CFO crystal/DC compensation and EDCCA init.  DIG init only reads RX AGC
  // gain tables and programs RX gain/dynamic PD thresholds; NHM/CCX/physts/dtp/
  // antdiv initialize RX measurement/report tracking.  Those are intentionally
  // deferred to avoid perturbing the already-working M5 monitor RX path.
  if (!dm_cfo_init(error)) return false;
  if (!dm_edcca_init(error)) return false;
  if (log) log("rtw8852a: minimal DM init complete (CFO+DCFO+EDCCA only; DIG/RFK/TSSI/DPK still not run)");
  error.clear();
  return true;
}

bool Rtw8852aPhy::Impl::txpwr_apply_20(rtw89::Band band, std::uint8_t channel,
                                        std::string& error) {
  // rtw89_chip_set_channel calls chip->ops->set_txpwr after rtw8852a_set_channel
  // and before set_channel_help(exit).  For RTL8852A that op is
  // rtw8852a_set_txpwr -> rtw89_phy_set_txpwr_{byrate,offset,limit,limit_ru}_ax.
  // All four MAC txpower blocks are direct CMAC0 registers (get_txpwr_cr_ax,
  // no cr_base), so they use mac_mask32/mac_rd32.  Band5 selects the Linux
  // 8852A WW default 5G20 pages; band2 preserves the original verified plan.
  Rtw8852aTxpwrPlan plan;
  std::string plan_error;
  const bool plan_ok = band == rtw89::Band::Ghz5
      ? rtw8852a_build_txpwr_plan_5g20(channel, plan, plan_error)
      : rtw8852a_build_txpwr_plan_2g20(channel, plan, plan_error);
  if (!plan_ok) {
    error = "AX TXPWR plan: " + plan_error;
    return false;
  }
  // Capture the live pre-apply values: on a cold bring-up these tables are
  // the prime evidence for whether BB/PHY init had left TX power at zero.
  std::vector<std::uint32_t> before;
  before.reserve(plan.writes.size());
  for (const auto& w : plan.writes) {
    std::uint32_t actual = 0;
    const std::string what = std::string("TXPWR pre-apply read ") + w.name;
    if (!mac_rd32(w.address, actual, error, what.c_str())) return false;
    before.push_back(actual);
  }
  if (log) {
    std::ostringstream pre;
    pre << "rtw8852a: TXPWR pre-apply readback RATE_OFST_CTRL[D204]=" << hex32(before[11])
        << " BY_RATE[D2C0..D2E8]=";
    for (std::size_t i = 0; i < 11; ++i) { if (i) pre << ','; pre << hex32(before[i]); }
    pre << " PWR_LMT[D2EC..D338]=";
    for (std::size_t i = 12; i < 32; ++i) { if (i > 12) pre << ','; pre << hex32(before[i]); }
    pre << " PWR_RU_LMT[D33C..D368]=";
    for (std::size_t i = 32; i < 44; ++i) { if (i > 32) pre << ','; pre << hex32(before[i]); }
    log(pre.str());
  }
  for (const auto& w : plan.writes) {
    const std::string what = std::string("TXPWR ") + w.name;
    if (!mac_mask32(w.address, w.mask, w.value, error, what.c_str())) return false;
  }
  std::vector<std::uint32_t> readbacks;
  readbacks.reserve(plan.writes.size());
  std::size_t mismatches = 0;
  for (const auto& w : plan.writes) {
    std::uint32_t actual = 0;
    const std::string what = std::string("TXPWR readback ") + w.name;
    if (!mac_rd32(w.address, actual, error, what.c_str())) return false;
    readbacks.push_back(actual);
    const std::uint32_t expected = w.mask == 0xffffffffu ? w.value : field(w.value, w.mask);
    if ((actual & w.mask) != (expected & w.mask)) ++mismatches;
  }
  std::uint32_t pwr_rate_ctrl_after = 0;
  if (!mac_rd32(0xD200, pwr_rate_ctrl_after, error, "TXPWR post PWR_RATE_CTRL")) return false;
  if (log) {
    std::ostringstream plan_line;
    plan_line << "rtw8852a: TXPWR plan channel=" << unsigned(channel)
              << " band=" << (band == rtw89::Band::Ghz5 ? "5GHz" : "2.4GHz")
              << " bw=20MHz source=Linux-static-rtw89_8852a_dflt_parms(WW,RFE dflt) RF->MAC>>1 writes="
              << plan.writes.size() << " OFDM6_byrate_MAC=" << plan.ofdm6_tx_agc
              << " OFDM6_limit_MAC=" << plan.ofdm6_mac;
    for (const auto& w : plan.writes) {
      if (std::strstr(w.name, "ZERO") != nullptr) continue;
      plan_line << ' ' << w.name << "[" << hex32(w.address) << "]=" << hex32(w.mask == 0xffffffffu ? w.value : (field(w.value, w.mask) & w.mask));
    }
    log(plan_line.str());
    std::ostringstream rb_line;
    rb_line << "rtw8852a: TXPWR apply/readback complete: band="
            << (band == rtw89::Band::Ghz5 ? "5GHz" : "2.4GHz") << " channel=" << unsigned(channel)
            << " writes=" << plan.writes.size()
            << " mismatches=" << mismatches << " PWR_RATE_CTRL[D200]=" << hex32(pwr_rate_ctrl_after)
            << " RATE_OFST_CTRL[D204]="
            << hex32(readbacks[11]) << " BY_RATE[D2C0..D2E8]=";
    for (std::size_t i = 0; i < 11; ++i) {
      if (i) rb_line << ',';
      rb_line << hex32(readbacks[i]);
    }
    rb_line << " PWR_LMT[D2EC..D338]=";
    bool first = true;
    for (std::size_t i = 12; i < 32; ++i) {
      if (readbacks[i] == 0) continue;
      if (!first) rb_line << ',';
      first = false;
      rb_line << '[' << hex32(plan.writes[i].address) << "]=" << hex32(readbacks[i]);
    }
    rb_line << " PWR_RU_LMT[D33C..D368]=";
    first = true;
    for (std::size_t i = 32; i < 44; ++i) {
      if (readbacks[i] == 0) continue;
      if (!first) rb_line << ',';
      first = false;
      rb_line << '[' << hex32(plan.writes[i].address) << "]=" << hex32(readbacks[i]);
    }
    log(rb_line.str());
    if (mismatches != 0) {
      log("rtw8852a: WARNING TXPWR readback differs from planned mask on " +
          std::to_string(mismatches) + " register(s); continuing so air TX can be observed");
    }
  }
  error.clear();
  return true;
}

Rtw8852aPhy::Rtw8852aPhy(Rtw89Proxy& proxy, Rtw8852aDma& dma, std::uint8_t cv,
                         const PhycapFields& trims, std::uint8_t first_h2c_seq,
                         std::uint8_t xtal_cap)
    : impl_(std::make_unique<Impl>(proxy, dma, cv, trims, first_h2c_seq, xtal_cap)) {}

Rtw8852aPhy::~Rtw8852aPhy() = default;

bool Rtw8852aPhy::init(const rtw89::FirmwareImage& image, std::uint8_t rfe_type,
                       std::string& error,
                       const std::function<void(const std::string&)>& log,
                       PhyStopAfter stop_after) {
  if (!impl_ || initialized_) {
    error = "RTL8852AE PHY is already initialized or object is invalid";
    return false;
  }
  if (!impl_->dma.initialized()) {
    error = "RTL8852AE PHY requires a completed firmware+MAC session";
    return false;
  }
  error.clear();
  impl_->log = log;

  rtw89::ElmImage elm;
  std::string detail;
  const rtw89::ElmParseOptions options{rfe_type, impl_->cv, 0};
  const auto elm_error = rtw89::parse_elm(image, options, elm, &detail);
  if (elm_error != rtw89::ElmError::None) {
    error = "parse_elm(RFE=" + std::to_string(rfe_type) + ", CV=" +
            std::to_string(impl_->cv) + ", AID=0): " +
            rtw89::elm_error_string(elm_error) +
            (detail.empty() ? std::string{} : " — " + detail);
    return false;
  }
  const auto* bb = elm.selected_element(rtw89::ElmId::BbReg);
  const auto* radio_a = elm.selected_radio(0);
  const auto* radio_b = elm.selected_radio(1);
  const auto* nctl = elm.selected_element(rtw89::ElmId::RfNctl);
  if (!bb || !radio_a || !radio_b || !nctl) {
    error = "RTL8852AE PHY ELM selection missing BB, RADIO_A, RADIO_B or RF_NCTL";
    return false;
  }
  if (radio_a->metadata.rf_path != kRfPathA || radio_b->metadata.rf_path != kRfPathB) {
    error = "RTL8852AE radio ELM path metadata is not A=0/B=1";
    return false;
  }
  if (log) {
    std::ostringstream out;
    out << "rtw8852a: ELM selection RFE=" << unsigned(rfe_type) << " CV="
        << unsigned(impl_->cv) << " AID=0: BB " << bb->selected_entries.size()
        << " (raw " << bb->raw_entries.size() << "), RADIO_A "
        << radio_a->selected_entries.size() << " (raw "
        << radio_a->raw_entries.size() << "), RADIO_B "
        << radio_b->selected_entries.size() << " (raw "
        << radio_b->raw_entries.size() << "), NCTL " << nctl->selected_entries.size()
        << (bb->selected_entries.size() == kExpectedBb &&
                    radio_a->selected_entries.size() == kExpectedRadioA &&
                    radio_b->selected_entries.size() == kExpectedRadioB &&
                    nctl->selected_entries.size() == kExpectedNctl
                ? " [matches pinned fw-1 counts 933/1412/1417/1036]"
                : " [counts differ from pinned fw-1 reference]");
    if (const auto* gain = elm.selected_element(rtw89::ElmId::BbGain)) {
      out << ", BB_GAIN present " << gain->selected_entries.size()
          << " (optional; not applied in this AX RFE path)";
    } else {
      out << ", BB_GAIN absent (optional, expected for 8852A)";
    }
    log(out.str());
  }

  // core.c:6788 rtw89_chip_reset_bb_rf (AX only): disable then enable.
  if (!impl_->disable_bb_rf(error) || !impl_->enable_bb_rf(error)) {
    error = "rtw89_chip_reset_bb_rf: " + error;
    return false;
  }
  impl_->bb_rf_reset_done = true;
  if (log) log("rtw8852a: chip_reset_bb_rf complete (enable -> disable -> enable)");
  if (!impl_->link_canary("chip_reset_bb_rf", error)) {
    error = "link canary: " + error;
    return false;
  }
  if (stop_after == PhyStopAfter::ResetBbRf) {
    initialized_ = true;
    if (log) log("rtw8852a: PHY bisect stop-after reset reached; intentionally returning success");
    return true;
  }
  if (!impl_->link_canary("before BB ELM", error)) {
    error = "link canary: " + error;
    return false;
  }

  // rtw89_phy_init_bb_reg: ELM BB -> init_txpwr_unit -> optional BB gain
  // (absent) -> chip bb_reset.
  impl_->bb_selected = bb->selected_entries.size();
  if (!impl_->apply_bb_table(bb->selected_entries, "BB ELM", impl_->bb_written,
                             impl_->bb_skipped, impl_->bb_delays, error)) {
    error = "rtw89_phy_init_bb_reg: " + error;
    return false;
  }
  impl_->bb_table_done = true;
  if (log) {
    log("rtw8852a: BB ELM applied: selected=" + std::to_string(impl_->bb_selected) +
        " written=" + std::to_string(impl_->bb_written) + " bypass=" +
        std::to_string(impl_->bb_skipped) + " delays=" +
        std::to_string(impl_->bb_delays) + " (PHY logical addresses + AX cr_base 0x10000)");
  }
  if (!impl_->link_canary("BB ELM", error)) {
    error = "link canary: " + error;
    return false;
  }
  if (stop_after == PhyStopAfter::BbTable) {
    initialized_ = true;
    if (log) log("rtw8852a: PHY bisect stop-after bb reached; intentionally returning success");
    return true;
  }
  if (!impl_->txpwr_unit_init(error)) {
    error = "rtw8852a_init_txpwr_unit: " + error;
    return false;
  }
  if (!impl_->link_canary("init_txpwr_unit", error)) {
    error = "link canary: " + error;
    return false;
  }
  if (stop_after == PhyStopAfter::TxpwrUnit) {
    initialized_ = true;
    if (log) log("rtw8852a: PHY bisect stop-after txpwr reached; intentionally returning success");
    return true;
  }
  if (!impl_->bb_reset(error)) {
    error = "rtw8852a_bb_reset: " + error;
    return false;
  }
  if (!impl_->link_canary("bb_reset", error)) {
    error = "link canary: " + error;
    return false;
  }
  if (stop_after == PhyStopAfter::BbReset) {
    initialized_ = true;
    if (log) log("rtw8852a: PHY bisect stop-after bbreset reached; intentionally returning success");
    return true;
  }
  if (log) log("rtw8852a: init_txpwr_unit and BB reset (RSTB_ASYNC 1->0->1) complete");

  // rtw89_phy_init_rf_reg(false): direct RF writes then OUTSRC RF_REG pages.
  std::uint32_t rf_probe = 0;
  if (!impl_->rf_read(kRfPathA, 0x00, rf_probe, error)) {
    error = "RF pre-write canary path A address=0x00: " + error;
    return false;
  }
  if (log) {
    log("rtw8852a: RF pre-write canary OK path A address=0x00 physical=0x0001c000 value=" +
        hex32(rf_probe));
  }
  if (!impl_->apply_rf_table(*radio_a, impl_->a_selected, impl_->a_written,
                             impl_->a_h2c_pages, impl_->a_h2c_words, error)) {
    error = "rtw89_phy_init_rf_reg(RF_PATH_A): " + error;
    return false;
  }
  if (!impl_->link_canary("RF path A ELM and H2C pages", error)) {
    error = "link canary: " + error;
    return false;
  }
  if (stop_after == PhyStopAfter::RfPathA) {
    initialized_ = true;
    if (log) log("rtw8852a: PHY bisect stop-after rfa reached; intentionally returning success");
    return true;
  }
  if (log) {
    log("rtw8852a: RF path A ELM applied: selected=" +
        std::to_string(impl_->a_selected) + " written=" +
        std::to_string(impl_->a_written) + " H2C pages=" +
        std::to_string(impl_->a_h2c_pages) + " words=" +
        std::to_string(impl_->a_h2c_words));
  }
  if (!impl_->apply_rf_table(*radio_b, impl_->b_selected, impl_->b_written,
                             impl_->b_h2c_pages, impl_->b_h2c_words, error)) {
    error = "rtw89_phy_init_rf_reg(RF_PATH_B): " + error;
    return false;
  }
  if (!impl_->link_canary("RF path B ELM and H2C pages", error)) {
    error = "link canary: " + error;
    return false;
  }
  impl_->rf_tables_done = true;
  if (log) {
    log("rtw8852a: RF path B ELM applied: selected=" +
        std::to_string(impl_->b_selected) + " written=" +
        std::to_string(impl_->b_written) + " H2C pages=" +
        std::to_string(impl_->b_h2c_pages) + " words=" +
        std::to_string(impl_->b_h2c_words));
  }

  // Minimal deterministic part of rtw89_phy_dm_init for this milestone:
  // bb_sethw -> preinit_rf_nctl_ax + NCTL ELM -> chip_set_txpwr_ctrl
  // (set_txpwr_ref) -> chip_power_trim.  RFK init is intentionally the next
  // milestone; dig/cfo/env-monitor/edcca/physts/... tuning algorithms are not
  // silently claimed as done.
  if (!impl_->bb_sethw(error)) {
    error = "rtw8852a_bb_sethw: " + error;
    return false;
  }
  impl_->sethw_done = true;
  if (log) log("rtw8852a: bb_sethw complete (CV<=CCV branch, CFO TRK, MAC_SEL, 128 MACID power limits cleared)");

  if (!impl_->preinit_rf_nctl(error)) {
    error = "rtw89_phy_preinit_rf_nctl_ax: " + error;
    return false;
  }
  if (log) log("rtw8852a: preinit_rf_nctl_ax complete (IQK/DPK clock/reset, P0/P1 path reset, NCTL 0x8080 poll=4)");
  impl_->nctl_selected = nctl->selected_entries.size();
  if (!impl_->apply_bb_table(nctl->selected_entries, "NCTL ELM",
                             impl_->nctl_written, impl_->nctl_skipped,
                             impl_->nctl_delays, error)) {
    error = "rtw89_phy_init_rf_nctl: " + error;
    return false;
  }
  impl_->nctl_done = true;
  if (log) {
    log("rtw8852a: NCTL ELM applied: selected=" + std::to_string(impl_->nctl_selected) +
        " written=" + std::to_string(impl_->nctl_written) + " bypass=" +
        std::to_string(impl_->nctl_skipped) + " delays=" +
        std::to_string(impl_->nctl_delays));
  }
  if (!impl_->txpwr_ref(error)) {
    error = "rtw8852a_set_txpwr_ref: " + error;
    return false;
  }
  impl_->txpwr_ref_done = true;
  if (log) log("rtw8852a: set_txpwr_ref complete (PWR_RATE_CTRL ref cleared, BB 0x5804/5808/7804/7808 packed ref)");
  if (!impl_->power_trim(error)) {
    error = "rtw8852a_power_trim: " + error;
    return false;
  }
  impl_->power_trim_done = true;

  if (!impl_->dm_init_minimal(error)) return false;

  initialized_ = true;
  std::uint8_t sys = 0, phyreg = 0;
  sys = impl_->proxy.read8(kRaxSysFuncEn);
  phyreg = impl_->proxy.read8(kRaxPhyregSet);
  if (log) {
    std::ostringstream out;
    out << "rtw8852a: PHY init complete: SYS_FUNC_EN=" << hex32(sys)
        << " WLRF_CTRL=" << hex32(impl_->proxy.read32(kRaxWlrfCtrl))
        << " PHYREG_SET=" << hex32(phyreg)
        << " PHY_NCTL_CFG(0x18000)="
        << hex32(impl_->proxy.read32(kPhyCrBase + phyreg::R_NCTL_CFG))
        << " PHY_NCTL_RW(0x18080)="
        << hex32(impl_->proxy.read32(kPhyCrBase + phyreg::R_NCTL_RW))
        << " PHY_RSTB_ASYNC(0x10704)="
        << hex32(impl_->proxy.read32(kPhyCrBase + phyreg::R_RSTB_ASYNC))
        << " PWR_RATE_CTRL(MAC 0xd200)="
        << hex32(impl_->proxy.read32(phyreg::R_AX_PWR_RATE_CTRL))
        << "; ELM writes BB/NCTL=" << (impl_->bb_written + impl_->nctl_written)
        << " RF_A=" << impl_->a_written << " RF_B=" << impl_->b_written
        << "; RF H2C pages=" << (impl_->a_h2c_pages + impl_->b_h2c_pages)
        << " words=" << (impl_->a_h2c_words + impl_->b_h2c_words)
        << " h2c_sent=" << impl_->h2c_sent << " h2c_seq_next="
        << unsigned(impl_->h2c_seq) << " REC_ACK=" << impl_->rec_acks
        << " DONE_ACK=" << impl_->done_acks;
    log(out.str());
  }
  return true;
}

bool Rtw8852aPhy::read_rf_register(std::uint8_t path, std::uint32_t address,
                                   std::uint32_t& value, std::string& error) const {
  if (!impl_) {
    error = "RTL8852AE PHY object is invalid";
    return false;
  }
  return impl_->rf_read(path, address, value, error);
}

bool Rtw8852aPhy::set_channel(rtw89::Band band, std::uint8_t channel,
                              std::uint8_t width_mhz, std::string& error) {
  if (!impl_ || !initialized_) {
    error = "RTL8852AE channel tune requires a completed PHY initialization";
    return false;
  }
  if (width_mhz != 20) {
    error = "only 20 MHz channel width is implemented (requested " +
            std::to_string(width_mhz) + " MHz)";
    return false;
  }
  error.clear();
  return impl_->set_channel_20(band, channel, error);
}

bool Rtw8852aPhy::configure_monitor_rx(bool enable, std::string& error) {
  if (!impl_ || !initialized_) {
    error = "RTL8852AE monitor RX configuration requires PHY initialization";
    return false;
  }
  error.clear();
  return impl_->configure_monitor_rx(enable, error);
}

bool Rtw8852aPhy::write_rf_register(std::uint8_t path, std::uint32_t address,
                                    std::uint32_t mask, std::uint32_t data,
                                    std::string& error) {
  if (!impl_) {
    error = "RTL8852AE PHY object is invalid";
    return false;
  }
  // The public helper has Linux rtw89_write_rf terminology: mask is an
  // already-aligned 20-bit mask and data is the unshifted field value.
  return impl_->rf_write(path, address, mask, data, error);
}

std::string Rtw8852aPhy::describe_status() const {
  if (!impl_) return "rtw8852a: PHY snapshot unavailable\n";
  struct Entry {
    const char* name;
    std::uint32_t address;
    bool phy_space; // true => rtw89_phy_*: add cr_base 0x10000
  };
  constexpr std::array<Entry, 26> entries{{
      {"WLRF_CTRL", kRaxWlrfCtrl, false},
      {"BB_RSTB_WATCH_DOG", phyreg::R_RSTB_WATCH_DOG, true},
      {"BB_BRK_ASYNC_RST_EN_1", phyreg::R_BRK_ASYNC_RST_EN_1, true},
      {"BB_BRK_ASYNC_RST_EN_2", phyreg::R_BRK_ASYNC_RST_EN_2, true},
      {"BB_BRK_ASYNC_RST_EN_3", phyreg::R_BRK_ASYNC_RST_EN_3, true},
      {"BB_SPOOF_ASYNC_RST", phyreg::R_SPOOF_ASYNC_RST, true},
      {"BB_RSTB_ASYNC", phyreg::R_RSTB_ASYNC, true},
      {"BB_P0_TXPW_RSTB", phyreg::R_P0_TXPW_RSTB, true},
      {"BB_P1_TXPW_RSTB", phyreg::R_P1_TXPW_RSTB, true},
      {"BB_P0_TSSI_TRK", phyreg::R_P0_TSSI_TRK, true},
      {"BB_P1_TSSI_TRK", phyreg::R_P1_TSSI_TRK, true},
      {"BB_PLCP_HISTOGRAM", phyreg::R_PLCP_HISTOGRAM, true},
      {"BB_IOQ_IQK_DPK", phyreg::R_IOQ_IQK_DPK, true},
      {"BB_GNT_BT_WGT_EN", phyreg::R_GNT_BT_WGT_EN, true},
      {"BB_P0_PATH_RST", phyreg::R_P0_PATH_RST, true},
      {"BB_P1_PATH_RST", phyreg::R_P1_PATH_RST, true},
      {"BB_NCTL_CFG", phyreg::R_NCTL_CFG, true},
      {"BB_NCTL_RW", phyreg::R_NCTL_RW, true},
      {"PWR_UL_CTRL2(MAC)", phyreg::R_AX_PWR_UL_CTRL2, false},
      {"PWR_COEXT_CTRL(MAC)", phyreg::R_AX_PWR_COEXT_CTRL, false},
      {"PWR_UL_CTRL0(MAC)", phyreg::R_AX_PWR_UL_CTRL0, false},
      {"PWR_RATE_CTRL(MAC)", phyreg::R_AX_PWR_RATE_CTRL, false},
      {"BB_TXPWR_REF_A_OFDM", 0x5804, true},
      {"BB_TXPWR_REF_A_CCK", 0x5808, true},
      {"BB_TXPWR_REF_B_OFDM", 0x7804, true},
      {"BB_TXPWR_REF_B_CCK", 0x7808, true},
  }};
  std::ostringstream out;
  out << "rtw8852a: PHY register snapshot";
  out << "\n  SYS_FUNC_EN=" << hex32(impl_->proxy.read8(kRaxSysFuncEn));
  out << "\n  PHYREG_SET=" << hex32(impl_->proxy.read8(kRaxPhyregSet));
  for (const auto& entry : entries) {
    const std::uint32_t physical =
        entry.address + (entry.phy_space ? kPhyCrBase : 0u);
    out << "\n  " << entry.name << '=' << hex32(impl_->proxy.read32(physical));
  }
  out << "\n  MMIO: BB_ELM=" << impl_->bb_written << '/' << impl_->bb_selected
      << " NCTL=" << impl_->nctl_written << '/' << impl_->nctl_selected
      << " RF_A=" << impl_->a_written << '/' << impl_->a_selected
      << " RF_B=" << impl_->b_written << '/' << impl_->b_selected
      << " RF_H2C_pages=" << (impl_->a_h2c_pages + impl_->b_h2c_pages)
      << " RF_H2C_words=" << (impl_->a_h2c_words + impl_->b_h2c_words);
  out << "\n  H2C: next_seq=" << unsigned(impl_->h2c_seq)
      << " sent=" << impl_->h2c_sent << " REC_ACK=" << impl_->rec_acks
      << " DONE_ACK=" << impl_->done_acks << " other_C2H=" << impl_->other_c2h;
  out << "\n  flags: bb_rf_reset=" << impl_->bb_rf_reset_done
      << " bb_table=" << impl_->bb_table_done << " rf_tables=" << impl_->rf_tables_done
      << " bb_sethw=" << impl_->sethw_done << " nctl=" << impl_->nctl_done
      << " txpwr_ref=" << impl_->txpwr_ref_done << " power_trim="
      << impl_->power_trim_done;
  out << "\n  trims: pg_thermal=" << impl_->trims.pg_thermal_trim
      << " pg_pa_bias=" << impl_->trims.pg_pa_bias_trim;
  if (impl_->proxy.failed()) out << " [one or more MMIO reads failed]";
  return out.str();
}

} // namespace rtw89::ax
