// SPDX-License-Identifier: GPL-2.0-only
// RTL8852AE minimal host-side coex/PTA bring-up.
// Direct MAC/RF subset of Linux rtw89_btc_ntfy_init ->
// rtw8852a_btc_set_rfe + rtw8852a_btc_init_cfg (rtw89_mac_coex_init).
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>

class Rtw89Proxy;

namespace rtw89::ax {

using Rtw8852aCoexLog = std::function<void(const std::string&)>;

// Fine-grained bisection mask for rtw8852a_coex_init (uint16_t groups).
// Full/default is 0x7ff.  Each bit gates only its own register family; a bit
// that is clear causes no MMIO for that family (so partial runs are safe to
// compare against --no-coex and against each other).
inline constexpr std::uint16_t kCoexGroupGpioMux       = 1u << 0; // 0x001 GPIO_MUXCFG ENBT / BTMODE RtkMode / byte1 INNER
inline constexpr std::uint16_t kCoexGroupPtaWlTxEn     = 1u << 1; // 0x002 BTC_FUNC_EN bit1 PTA_WL_TX_EN
inline constexpr std::uint16_t kCoexGroupBtcModeCfg     = 1u << 2; // 0x004 BT_COEX_CFG2+1 polarity, TDMA bit0, BT_COEX_CFG5=5
inline constexpr std::uint16_t kCoexGroupCsrStats       = 1u << 3; // 0x008 CSR_MODE stats/WL_ACT/CNT_RST
inline constexpr std::uint16_t kCoexGroupCcaCfg         = 1u << 4; // 0x010 CCA_CFG0 BTCCA_EN set, BRK_TXOP clear
inline constexpr std::uint16_t kCoexGroupRspChk         = 1u << 5; // 0x020 TRXPTCL_RESP_0 clear RSP_CHK_BTCCA
inline constexpr std::uint16_t kCoexGroupWlPriority     = 1u << 6; // 0x040 BT_COEX_MSK_TABLE bit3 + WL_PRI_MSK bit8
inline constexpr std::uint16_t kCoexGroupBreakTable    = 1u << 7; // 0x080 BTC_BREAK_TABLE=0xf0ffffff
inline constexpr std::uint16_t kCoexGroupRfWlSel       = 1u << 8; // 0x100 RF RR_WLSEL=0 path A/B
inline constexpr std::uint16_t kCoexGroupRfTrxMask     = 1u << 9; // 0x200 RF TRX mask LUT A/B (0x5ff or0x5df)
inline constexpr std::uint16_t kCoexGroupLteSwCfg      = 1u << 10; // 0x400 indirect LTE_SW_CFG2 retain bit8
inline constexpr std::uint16_t kCoexGroupAll            = 0x7ffu;
// Empirically validated over-air TX default (ef5e88c follow-up): all direct
// coex groups except CCA_CFG (BTCCA_EN/BRK_TXOP), whose write stalled ACH0 TX.
// TX probe pairs this with Rtw8852aGrantDiag::WOnly by default.
inline constexpr std::uint16_t kCoexTxDefaultGroups = kCoexGroupAll & ~kCoexGroupCcaCfg; // 0x7ef

// rtw89_phy_write_rf-like callback: path 0=A,1=B; 8-bit RF address; aligned
// 20-bit mask and unshifted field value.  Usually wraps
// Rtw8852aPhy::write_rf_register.
using Rtw8852aCoexRfWrite = std::function<bool(
    std::uint8_t path, std::uint32_t address, std::uint32_t mask,
    std::uint32_t data, std::string& error)>;

struct Rtw8852aCoexStatus {
  std::uint32_t btc_func_en = 0;       // 0xDA20
  std::uint32_t gpio_muxcfg = 0;       // 0x0040 (includes byte 0x0041)
  std::uint32_t csr_mode = 0;          // 0xDA40
  std::uint32_t wl_pri_msk = 0;        // 0xDA10
  std::uint32_t btc_break_table = 0;   // 0xDA2C
  std::uint32_t bt_coex_msk_table = 0; // 0xDA30
  std::uint32_t bt_coex_cfg_2 = 0;     // 0xDA34
  std::uint32_t tdma_mode = 0;         // 0xDA4C
  std::uint32_t bt_coex_cfg_5 = 0;     // 0xDA6C
  std::uint32_t cca_cfg_0 = 0;         // 0xC340 low 16 bits
  std::uint32_t trxptcl_resp_0 = 0;    // 0xCC04
  bool pta_wl_tx_en = false;           // BTC_FUNC_EN bit1
  bool enbt = false;                   // GPIO_MUXCFG bit5
  bool rtk_bt_enable = false;          // TDMA_MODE bit0
  bool btcca_enabled = false;          // CCA_CFG_0 bit5
  bool btcca_brk_txop_disabled = false; // CCA_CFG_0 bit9 == 0
  bool rsp_chk_btcca_disabled = false; // TRXPTCL_RESP_0 bit25 == 0
  bool csr_bt_stats_enabled = false;   // CSR_MODE bits{16,3,2} all set
  bool wl_tx_resp_hi = false;          // BT_COEX_MSK_TABLE bit3
  bool wl_beacon_hi = false;           // WL_PRI_MSK bit8
  bool break_table_set = false;        // ==0xf0ffffff
};

// Linux rtw89_btc_ntfy_poweron only updates driver counters, no MMIO.  Capture
// and log the pre-init hardware evidence at this exact staging point.
[[nodiscard]] Rtw8852aCoexStatus rtw8852a_coex_read_status(Rtw89Proxy& proxy);
void rtw8852a_coex_log_status(Rtw89Proxy& proxy, std::string_view context,
                              const Rtw8852aCoexLog& log);

void rtw8852a_coex_poweron(Rtw89Proxy& proxy, const Rtw8852aCoexLog& log = {});

// rtw89_btc_ntfy_init(BTC_MODE_NORMAL) deterministic hardware subset:
// rtw8852a_btc_set_rfe(rfe_type) then rtw8852a_btc_init_cfg = PTA init,
// WL-TX-response/BEACON priority, RF WLSEL/TRX mask table, break table and
// BT counters.  Host BTC firmware bookkeeping/H2C messages are NOT included.
// groups selects fine-grained kCoexGroup* bits (default all).  RFE/antenna
// decision is computed even for partial masks; RF LUT writes happen only when
// kCoexGroupRfTrxMask is set, RR_WLSEL only when kCoexGroupRfWlSel is set.
[[nodiscard]] bool rtw8852a_coex_init(Rtw89Proxy& proxy, std::uint8_t rfe_type,
                                      const Rtw8852aCoexRfWrite& rf_write,
                                      std::string& error,
                                      const Rtw8852aCoexLog& log = {},
                                      std::uint16_t groups = kCoexGroupAll);

// ---- Zero-H2C grant diagnostic (opt-in; default None) ----
// Derived from Linux rtw89_mac_cfg_sb (mac.c:6690), _set_ant(BTC_ANT_WONLY)
// -> _set_gnt(SW_HI,SW_LO,SW_HI) -> rtw89_mac_cfg_gnt (mac.c:6572),
// rtw89_mac_cfg_ctrl_path(mac.c:6719), rtw89_mac_cfg_plt_ax(mac.c:6665).
// This is a bring-up diagnostic / fallback, not the full Linux BTC state machine.
enum class Rtw8852aGrantDiag : std::uint8_t {
  None = 0,
  Scoreboard = 1, // R_AX_SCOREBOARD RMW equivalent of rtw89_mac_cfg_sb(scbd ACTIVE|ON|BTLOG)
  WOnly = 2,      // Scoreboard + force GNT_WL high/GNT_BT low + ctrl path WL + PLT WL
};

// Applies the selected grant diagnostic.  WOnly sends the whole word
// 0x77007700 to R_AX_LTE_SW_CFG_1 (offset0x0038) via the existing LTE indirect
// access, then sets SDIO_CTRL+3 bit2 and writes BT_PLT=0x0111.  Call after
// coex_init (or standalone with --no-coex), before RFK/channel/TX.
[[nodiscard]] bool rtw8852a_grant_diag_apply(Rtw89Proxy& proxy,
                                             Rtw8852aGrantDiag mode,
                                             std::string& error,
                                             const Rtw8852aCoexLog& log = {});

// Reads back scoreboard/SDIO_CTRL/BT_PLT and indirectly reads LTE_SW_CFG_1.
// Logs actual values and whether WOnly targets are retained.
void rtw8852a_grant_diag_log_status(Rtw89Proxy& proxy,
                                    Rtw8852aGrantDiag mode,
                                    std::string_view context,
                                    const Rtw8852aCoexLog& log = {});

} // namespace rtw89::ax
