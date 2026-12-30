// SPDX-License-Identifier: GPL-2.0-only
// Minimal deterministic MAC/RF subset of Linux RTL8852A coex startup.
// Snapshot: research/linux-8852a/linux/{mac.c rtw8852a.c coex.c reg.h}.
#include "rtw8852a_coex.h"

#include "rtw89_proxy.h"

#include <chrono>
#include <cstdio>
#include <sstream>
#include <thread>

namespace rtw89::ax {
namespace {
constexpr std::uint32_t kGpioMuxCfg = 0x0040;
constexpr std::uint32_t kCcaCfg0 = 0xC340;
constexpr std::uint32_t kTrxptclResp0 = 0xCC04;
constexpr std::uint32_t kRaxWlPriMsk = 0xDA10;
constexpr std::uint32_t kRaxBtcFuncEn = 0xDA20;
constexpr std::uint32_t kRtcBreakTable = 0xDA2C;
constexpr std::uint32_t kBtcBtCoexMskTable = 0xDA30;
constexpr std::uint32_t kRaxBtCoexCfg2 = 0xDA34;
constexpr std::uint32_t kRaxCsrMode = 0xDA40;
constexpr std::uint32_t kRaxTdmaMode = 0xDA4C;
constexpr std::uint32_t kRaxBtCoexCfg5 = 0xDA6C;
constexpr std::uint32_t kRaxLteCtrl = 0xDAF0;
constexpr std::uint32_t kRaxLteWdata = 0xDAF4;
constexpr std::uint32_t kRaxLteRdata = 0xDAF8;
constexpr std::uint32_t kRaxLteSwCfg2 = 0x003C;
constexpr std::uint32_t kBtcBreakParam = 0xf0ffffffu;

std::string hx(std::uint32_t v, int digits = 8) {
  char b[16]{};
  std::snprintf(b, sizeof(b), "%0*x", digits, v);
  return b;
}

bool fail(std::string& error, const std::string& what) {
  error = what;
  return false;
}
bool wr8(Rtw89Proxy& p, std::uint32_t a, std::uint8_t v, std::string& e, const char* what) {
  if (!p.write8(a, v) || p.failed()) return fail(e, std::string("COEX ") + what + " write8 @" + hx(a, 4) + " failed");
  return true;
}
bool wr16(Rtw89Proxy& p, std::uint32_t a, std::uint16_t v, std::string& e, const char* what) {
  if (!p.write16(a, v) || p.failed()) return fail(e, std::string("COEX ") + what + " write16 @" + hx(a, 4) + " failed");
  return true;
}
bool wr32(Rtw89Proxy& p, std::uint32_t a, std::uint32_t v, std::string& e, const char* what) {
  if (!p.write32(a, v) || p.failed()) return fail(e, std::string("COEX ") + what + " write32 @" + hx(a, 4) + " failed");
  return true;
}
bool rmw8(Rtw89Proxy& p, std::uint32_t a, std::uint8_t clear_bits, std::uint8_t set_bits,
          std::string& e, const char* what) {
  const auto old = p.read8(a);
  if (p.failed()) return fail(e, std::string("COEX ") + what + " read8 failed");
  return wr8(p, a, static_cast<std::uint8_t>((old & ~clear_bits) | set_bits), e, what);
}
bool rmw16(Rtw89Proxy& p, std::uint32_t a, std::uint16_t clear_bits, std::uint16_t set_bits,
           std::string& e, const char* what) {
  const auto old = p.read16(a);
  if (p.failed()) return fail(e, std::string("COEX ") + what + " read16 failed");
  return wr16(p, a, static_cast<std::uint16_t>((old & ~clear_bits) | set_bits), e, what);
}
bool rmw32(Rtw89Proxy& p, std::uint32_t a, std::uint32_t clear_bits, std::uint32_t set_bits,
           std::string& e, const char* what) {
  const auto old = p.read32(a);
  if (p.failed()) return fail(e, std::string("COEX ") + what + " read32 failed");
  return wr32(p, a, (old & ~clear_bits) | set_bits, e, what);
}

// Linux rtw89_mac_read/write_lte: poll R_AX_LTE_CTRL+3 bit5 (50us, timeout50ms),
// then indirect command/data registers.  A timeout is reported but, unlike the
// Linux early return, we continue the direct PTA programming and expose it.
bool wait_lte(Rtw89Proxy& p, std::string& e, bool& ready, const char* what) {
  using namespace std::chrono_literals;
  const auto deadline = std::chrono::steady_clock::now() + 50ms;
  do {
    if (p.read8(kRaxLteCtrl + 3) & 0x20u) {
      ready = !p.failed();
      return !p.failed() || fail(e, std::string("COEX ") + what + " LTE read failed");
    }
    if (p.failed()) return fail(e, std::string("COEX ") + what + " LTE poll failed");
    std::this_thread::sleep_for(1ms);
  } while (std::chrono::steady_clock::now() < deadline);
  ready = false;
  return true;
}

bool lte_read(Rtw89Proxy& p, std::uint32_t offset, std::uint32_t& value,
              std::string& e, bool& ready, const char* what) {
  if (!wait_lte(p, e, ready, what)) return false;
  if (!wr32(p, kRaxLteCtrl, 0x800f0000u | offset, e, what)) return false;
  value = p.read32(kRaxLteRdata);
  if (p.failed()) return fail(e, std::string("COEX ") + what + " LTE RDATA read failed");
  return true;
}
bool lte_write(Rtw89Proxy& p, std::uint32_t offset, std::uint32_t value,
               std::string& e, bool& ready, const char* what) {
  if (!wait_lte(p, e, ready, what)) return false;
  if (!wr32(p, kRaxLteWdata, value, e, what)) return false;
  return wr32(p, kRaxLteCtrl, 0xc00f0000u | offset, e, what);
}

// rtw8852a_set_trx_mask: RF LUT19-style indirect write sequence.
bool set_trx_mask(const Rtw8852aCoexRfWrite& rf, std::uint8_t path, std::uint32_t group,
                  std::uint32_t value, std::string& e, const char* what) {
  if (!rf(path, 0xef, 0xfffffu, 0x20000u, e)) return fail(e, std::string("COEX ") + what + " RR_LUTWE write failed: " + e);
  if (!rf(path, 0x33, 0xfffffu, group, e)) return fail(e, std::string("COEX ") + what + " RR_LUTWA write failed: " + e);
  if (!rf(path, 0x3f, 0xfffffu, value, e)) return fail(e, std::string("COEX ") + what + " RR_LUTWD0 write failed: " + e);
  if (!rf(path, 0xef, 0xfffffu, 0u, e)) return fail(e, std::string("COEX ") + what + " RR_LUTWE close failed: " + e);
  return true;
}
std::string group_names(std::uint16_t groups) {
  struct G { std::uint16_t bit; const char* name; };
  static constexpr G all[] = {
      {kCoexGroupGpioMux, "GPIO_MUX"}, {kCoexGroupPtaWlTxEn, "PTA_WL_TX_EN"},
      {kCoexGroupBtcModeCfg, "BTC_MODE_CFG"}, {kCoexGroupCsrStats, "CSR_STATS"},
      {kCoexGroupCcaCfg, "CCA_CFG"}, {kCoexGroupRspChk, "RSP_CHK"},
      {kCoexGroupWlPriority, "WL_PRIORITY"}, {kCoexGroupBreakTable, "BREAK_TABLE"},
      {kCoexGroupRfWlSel, "RF_WLSEL"}, {kCoexGroupRfTrxMask, "RF_TRX_MASK"},
      {kCoexGroupLteSwCfg, "LTE_SW_CFG"}};
  std::string out;
  for (const auto& g : all) {
    if (!(groups & g.bit)) continue;
    if (!out.empty()) out += ',';
    out += g.name;
  }
  return out.empty() ? "NONE" : out;
}
} // namespace

Rtw8852aCoexStatus rtw8852a_coex_read_status(Rtw89Proxy& p) {
  Rtw8852aCoexStatus s;
  s.btc_func_en = p.read32(kRaxBtcFuncEn);
  s.gpio_muxcfg = p.read32(kGpioMuxCfg);
  s.csr_mode = p.read32(kRaxCsrMode);
  s.wl_pri_msk = p.read32(kRaxWlPriMsk);
  s.btc_break_table = p.read32(kRtcBreakTable);
  s.bt_coex_msk_table = p.read32(kBtcBtCoexMskTable);
  s.bt_coex_cfg_2 = p.read32(kRaxBtCoexCfg2);
  s.tdma_mode = p.read32(kRaxTdmaMode);
  s.bt_coex_cfg_5 = p.read32(kRaxBtCoexCfg5);
  s.cca_cfg_0 = p.read16(kCcaCfg0);
  s.trxptcl_resp_0 = p.read32(kTrxptclResp0);
  s.pta_wl_tx_en = (s.btc_func_en & 0x2u) != 0;
  s.enbt = (s.gpio_muxcfg & 0x20u) != 0;
  s.rtk_bt_enable = (s.tdma_mode & 0x1u) != 0;
  s.btcca_enabled = (s.cca_cfg_0 & 0x20u) != 0;
  s.btcca_brk_txop_disabled = (s.cca_cfg_0 & 0x200u) == 0;
  s.rsp_chk_btcca_disabled = (s.trxptcl_resp_0 & (1u << 25)) == 0;
  s.csr_bt_stats_enabled = (s.csr_mode & ((1u << 16) | (1u << 3) | (1u << 2))) ==
                           ((1u << 16) | (1u << 3) | (1u << 2));
  s.wl_tx_resp_hi = (s.bt_coex_msk_table & (1u << 3)) != 0;
  s.wl_beacon_hi = (s.wl_pri_msk & (1u << 8)) != 0;
  s.break_table_set = s.btc_break_table == kBtcBreakParam;
  return s;
}

void rtw8852a_coex_log_status(Rtw89Proxy& proxy, std::string_view context,
                              const Rtw8852aCoexLog& log) {
  if (!log) return;
  const auto s = rtw8852a_coex_read_status(proxy);
  std::ostringstream out;
  out << "rtw8852a: COEX status[" << context << "] BTC_FUNC_EN[DA20]=" << hx(s.btc_func_en)
      << " PTA_WL_TX_EN(bit1)=" << (s.pta_wl_tx_en ? 1 : 0)
      << " GPIO_MUXCFG[0040]=" << hx(s.gpio_muxcfg) << " ENBT(bit5)=" << (s.enbt ? 1 : 0)
      << " mux_byte0=" << hx(s.gpio_muxcfg & 0xffu, 2) << " mux_byte1=" << hx((s.gpio_muxcfg >> 8) & 0xffu, 2)
      << " CSR_MODE[DA40]=" << hx(s.csr_mode) << " BT_STAT_EN=" << (s.csr_bt_stats_enabled ? 1 : 0)
      << " WL_PRI_MSK[DA10]=" << hx(s.wl_pri_msk) << " BCN_PRI(bit8)=" << (s.wl_beacon_hi ? 1 : 0)
      << " BREAK_TABLE[DA2C]=" << hx(s.btc_break_table) << " expected=" << hx(kBtcBreakParam)
      << " BT_COEX_MSK[DA30]=" << hx(s.bt_coex_msk_table) << " TX_RESP_PRI(bit3)=" << (s.wl_tx_resp_hi ? 1 : 0)
      << " BT_COEX_CFG2[DA34]=" << hx(s.bt_coex_cfg_2)
      << " TDMA[DA4C]=" << hx(s.tdma_mode) << " RTK_BT_EN=" << (s.rtk_bt_enable ? 1 : 0)
      << " COEX_CFG5[DA6C]=" << hx(s.bt_coex_cfg_5)
      << " CCA_CFG0[C340]=" << hx(s.cca_cfg_0, 4) << " BTCCA_EN=" << (s.btcca_enabled ? 1 : 0)
      << " BTCCA_BRK_TXOP_DIS=" << (s.btcca_brk_txop_disabled ? 1 : 0)
      << " TRXPTCL_RESP0[CC04]=" << hx(s.trxptcl_resp_0) << " RSP_CHK_BTCCA_DIS=" << (s.rsp_chk_btcca_disabled ? 1 : 0);
  log(out.str());
  if (proxy.failed()) log("rtw8852a: COEX status[" + std::string(context) + "] WARNING proxy reported MMIO failure");
}

void rtw8852a_coex_poweron(Rtw89Proxy& proxy, const Rtw8852aCoexLog& log) {
  // Exact Linux rtw89_btc_ntfy_poweron: only counters, zero hardware writes.
  if (log) {
    log("rtw8852a: COEX btc_ntfy_poweron(BTC_MODE_NORMAL staging): driver-counter notification only, no MMIO writes");
  }
  rtw8852a_coex_log_status(proxy, "post-MAC/pre-PHY baseline (before coex_init)", log);
}

bool rtw8852a_coex_init(Rtw89Proxy& proxy, std::uint8_t rfe_type,
                        const Rtw8852aCoexRfWrite& rf_write,
                        std::string& error, const Rtw8852aCoexLog& log,
                        std::uint16_t groups) {
  error.clear();
  if (groups & ~kCoexGroupAll)
    return fail(error, "COEX init groups mask contains unknown bits: 0x" + hx(groups, 4) + " allowed=0x07ff");
  auto on = [&](std::uint16_t bit) { return (groups & bit) != 0; };
  if (!rf_write) return fail(error, "COEX init requires RF write callback (PHY not ready)");
  if (log) {
    rtw8852a_coex_log_status(proxy, "pre-coex_init", log);
    std::ostringstream line;
    line << "rtw8852a: COEX init begin groups=0x" << hx(groups, 3) << " enabled=" << group_names(groups)
         << " (fine-grained bisection; disabled families receive zero writes)";
    log(line.str());
  }

  // ---- rtw8852a_btc_set_rfe: RFE1 is odd => 2 antennas => SHARED ----
  const unsigned ant_num = rfe_type > 0 ? ((rfe_type % 2u) ? 2u : 3u) : 2u;
  const bool shared_ant = ant_num == 2;

  // ---- rtw89_mac_coex_init, RTW89_MAC_AX_COEX_RTK_MODE + INNER ----
  // group 0: GPIO_MUXCFG(0x40) ENBT, RTK BTMODE, and GPIO_MUXCFG+1 direction.
  if (on(kCoexGroupGpioMux)) {
    if (!rmw8(proxy, kGpioMuxCfg, 0, 0x20u, error, "PTA GPIO ENBT")) return false;
  }
  // group 1: R_AX_BTC_FUNC_EN(0xDA20) |= PTA_WL_TX_EN bit1.
  if (on(kCoexGroupPtaWlTxEn)) {
    if (!rmw8(proxy, kRaxBtcFuncEn, 0, 0x02u, error, "PTA_WL_TX_EN")) return false;
  }
  // group 2: polarity byte, then later TDMA/CFG5 rate/mode.
  if (on(kCoexGroupBtcModeCfg)) {
    if (!rmw8(proxy, kRaxBtCoexCfg2 + 1, 0, 0x01u, error, "GNT_BT_POLARITY byte1")) return false;
  }
  // group 3: CSR_MODE low byte B_AX_STATIS_BT_EN bit2 | B_AX_WL_ACT_MSK bit3.
  if (on(kCoexGroupCsrStats)) {
    if (!rmw8(proxy, kRaxCsrMode, 0, 0x0cu, error, "CSR_MODE STATIS_BT_EN|WL_ACT_MSK")) return false;
  }
  // group 3: R_AX_CSR_MODE+2(0xDA42) |= BT_CNT_RST>>16 (byte bit0).
  if (on(kCoexGroupCsrStats)) {
    if (!rmw8(proxy, kRaxCsrMode + 2, 0, 0x01u, error, "CSR_MODE BT_CNT_RST byte2")) return false;
  }
  // group 5: clear RSP_CHK_BTCCA (bit25) via byte 0xCC07 bit1.
  if (on(kCoexGroupRspChk)) {
    if (!rmw8(proxy, kTrxptclResp0 + 3, 0x02u, 0, error, "clear RSP_CHK_BTCCA byte3")) return false;
  }
  // group 4: CCA_CFG_0 set BTCCA_EN bit5, clear BTCCA_BRK_TXOP_EN bit9.
  if (on(kCoexGroupCcaCfg)) {
    if (!rmw16(proxy, kCcaCfg0, 0x0200u, 0x0020u, error, "CCA_CFG_0 BTCCA_EN/BRK_TXOP")) return false;
  }

  // group 10: LTE indirect read-modify-write, retain only B_AX_WL_RX_CTRL bit8.
  bool lte_ready = false, lte_write_ready = false;
  std::uint32_t lte_before = 0, lte_sw_cfg2 = 0;
  if (on(kCoexGroupLteSwCfg)) {
    if (!lte_read(proxy, kRaxLteSwCfg2, lte_sw_cfg2, error, lte_ready, "LTE_SW_CFG_2 read")) return false;
    lte_before = lte_sw_cfg2;
    lte_sw_cfg2 &= 0x00000100u;
    if (!lte_write(proxy, kRaxLteSwCfg2, lte_sw_cfg2, error, lte_write_ready, "LTE_SW_CFG_2 write")) return false;
    if (!lte_ready || !lte_write_ready) {
      if (log) log(std::string("rtw8852a: WARNING COEX LTE ready poll timed out (read_ready=") +
                   (lte_ready ? "1" : "0") + " write_ready=" + (lte_write_ready ? "1" : "0") +
                   ", 50ms each); Linux would return error here; continuing deterministic PTA programming");
    }
  }

  // group 0: pta_mode=RTK_MODE => clear GPIO_MUXCFG BTMODE bits7:6.
  if (on(kCoexGroupGpioMux)) {
    if (!rmw8(proxy, kGpioMuxCfg, 0xc0u, 0, error, "GPIO BTMODE=RTK_MODE")) return false;
  }
  // group 2: TDMA_MODE |= RTK_BT_ENABLE bit0; BT_COEX_CFG_5[5:0]=RTK_RATE(5).
  if (on(kCoexGroupBtcModeCfg)) {
    if (!rmw8(proxy, kRaxTdmaMode, 0, 0x01u, error, "TDMA RTK_BT_ENABLE")) return false;
    if (!rmw8(proxy, kRaxBtCoexCfg5, 0x3fu, 0x05u, error, "BT_COEX_CFG_5 RTK_RATE=5")) return false;
  }
  // group 0: direction=INNER on GPIO_MUXCFG+1: clear bit2, set bit1.
  if (on(kCoexGroupGpioMux)) {
    if (!rmw8(proxy, kGpioMuxCfg + 1, 0x04u, 0x02u, error, "GPIO MUXCFG+1 direction INNER")) return false;
  }

  // ---- rtw8852a_btc_init_cfg after rtw89_mac_coex_init ----
  // group 6: TX response Hi-Pri at BT_COEX_MSK_TABLE bit3; beacon Hi-Pri at WL_PRI_MSK bit8.
  if (on(kCoexGroupWlPriority)) {
    if (!rmw32(proxy, kBtcBtCoexMskTable, 0, 0x08u, error, "WL TX_RESP hi-priority")) return false;
    if (!rmw32(proxy, kRaxWlPriMsk, 0, 0x100u, error, "WL BEACON hi-priority")) return false;
  }

  // group 8: RF gnt debug off RR_WLSEL(0x02)=0 on both paths.
  if (on(kCoexGroupRfWlSel)) {
    for (std::uint8_t path = 0; path < 2; ++path) {
      if (!rf_write(path, 0x02, 0xfffffu, 0, error)) {
        return fail(error, "COEX RF RR_WLSEL write failed on path " + std::to_string(path) + ": " + error);
      }
    }
  }
  // group 9: TRX mask table.  BTC_BT_SS_GROUP=0, BTC_BT_TX_GROUP=2.
  if (on(kCoexGroupRfTrxMask)) {
    if (shared_ant) {
      if (!set_trx_mask(rf_write, 0, 0, 0x5ffu, error, "RF path A BT_SS_GROUP")) return false;
      if (!set_trx_mask(rf_write, 1, 0, 0x5ffu, error, "RF path B BT_SS_GROUP")) return false;
      if (!set_trx_mask(rf_write, 0, 2, 0x5ffu, error, "RF path A BT_TX_GROUP")) return false;
    } else {
      if (!set_trx_mask(rf_write, 0, 0, 0x5dfu, error, "RF path A BT_SS_GROUP(3-ant)")) return false;
      if (!set_trx_mask(rf_write, 1, 0, 0x5dfu, error, "RF path B BT_SS_GROUP(3-ant)")) return false;
    }
  }

  // group 7: PTA break table.
  if (on(kCoexGroupBreakTable)) {
    if (!wr32(proxy, kRtcBreakTable, kBtcBreakParam, error, "BTC_BREAK_TABLE")) return false;
  }
  // group 3: enable BT counters: CSR_MODE |= BT_CNT_RST(16)|STATIS_BT_EN(2).
  if (on(kCoexGroupCsrStats)) {
    if (!rmw32(proxy, kRaxCsrMode, 0, (1u << 16) | (1u << 2), error, "CSR_MODE BT_CNT_RST|STATIS_BT_EN")) return false;
  }

  if (log) {
    std::ostringstream out;
    out << "rtw8852a: COEX init pass complete groups=0x" << hx(groups, 3)
        << " enabled=" << group_names(groups)
        << " source=Linux btc_ntfy_init deterministic MAC/RF subset rfe_type=0x" << hx(rfe_type, 2)
        << " ant_num=" << ant_num << " ant_type=" << (shared_ant ? "SHARED" : "DEDICATED_3ANT");
    if (on(kCoexGroupGpioMux) || on(kCoexGroupBtcModeCfg))
      out << " pta_mode=RTK_MODE direction=INNER";
    out << " LTE_SW_CFG_2 " << hx(lte_before) << "->" << hx(lte_sw_cfg2)
        << " LTE_group=" << (on(kCoexGroupLteSwCfg) ? "on" : "off")
        << " LTE_ready read/write=" << (lte_ready ? 1 : 0) << '/' << (lte_write_ready ? 1 : 0)
        << " host_btc_fw_h2c=not_implemented";
    log(out.str());
    rtw8852a_coex_log_status(proxy, "post-coex_init", log);
  }
  error.clear();
  return true;
}


// ===================== opt-in zero-H2C grant diagnostic =====================
// Values below are checked against the pinned Linux snapshot:
//   scoreboard: mac.c:6690-6707 + coex.c:835-853,7439-7474,9491-9492
//   WONLY GNT:  coex.c:3960-4065 -> mac.c:6572-6609; reg.h:3773-3794
//   ctrl path:  coex.c:5980-5993 -> mac.c:6719-6727; reg.h:120-126
//   PLUT:       coex.c:5906-5935 -> mac.c:6665-6688; reg.h:2623-2635
namespace {
constexpr std::uint32_t kRaxScoreboard = 0x00AC;
constexpr std::uint32_t kRaxSysSdioCtrl = 0x0070;
constexpr std::uint32_t kRaxBtPlt = 0xC67C;
constexpr std::uint32_t kRaxLteSwCfg1 = 0x0038;
constexpr std::uint32_t kScbdActiveOnBtlog = 0x00004003u; // ACTIVE bit0 | ON bit1 | BTLOG bit14
constexpr std::uint32_t kGntWonly = 0x77007700u;           // WL SW_CTRL+SW_VAL=1; BT SW_CTRL=1,SW_VAL=0 for S0/S1 RFC/BB
constexpr std::uint16_t kPltWonly = 0x0111u;               // PLT_EN bit8 | RX/TX GNT_WL bits4/0
const char* grant_mode_name(Rtw8852aGrantDiag mode) {
  switch (mode) {
    case Rtw8852aGrantDiag::None: return "none";
    case Rtw8852aGrantDiag::Scoreboard: return "scoreboard";
    case Rtw8852aGrantDiag::WOnly: return "wonly";
  }
  return "invalid";
}

bool apply_scoreboard_diag(Rtw89Proxy& proxy, std::string& error,
                           const Rtw8852aCoexLog& log) {
  const auto before = proxy.read32(kRaxScoreboard);
  if (proxy.failed()) return fail(error, "GRANT scoreboard read 0x00AC failed");
  // rtw89_mac_cfg_sb: keep FW-side bits[30:24], clear BTGS1 notify bit0, notify TP major.
  // We are in power-on state (RTW89_FLAG_POWERON set), so notify=0x81.  FIELD_PREP
  // keeps only FW_MASK bits30:24, so notify bit7 is dropped; B_AX_TOGGLE supplies bit31.
  std::uint32_t fw = (before >> 24) & 0x7fu;
  fw &= ~0x1u;      // B_MAC_AX_BTGS1_NOTIFY
  fw |= 0x81u;      // MAC_AX_NOTIFY_TP_MAJOR; bit7 later discarded by the 7-bit field mask
  fw &= 0x7fu;
  const std::uint32_t after_expected = 0x80000000u | (fw << 24) |
      (kScbdActiveOnBtlog & 0x00ffffffu); // driver mask bits23:0 from wl->scbd
  if (!wr32(proxy, kRaxScoreboard, after_expected, error, "GRANT scoreboard cfg_sb"))
    return false;
  std::this_thread::sleep_for(std::chrono::milliseconds(1)); // Linux fsleep(1000)
  const auto after = proxy.read32(kRaxScoreboard);
  if (proxy.failed()) return fail(error, "GRANT scoreboard post-read 0x00AC failed");
  if (log) {
    std::ostringstream out;
    out << "rtw8852a: GRANT scoreboard apply rtw89_mac_cfg_sb(wl_scbd=ACTIVE|ON|BTLOG=0x"
        << hx(kScbdActiveOnBtlog) << "): SCOREBOARD[00AC] " << hx(before) << "->" << hx(after)
        << " expected=" << hx(after_expected) << " drv_low24=0x" << hx(after & 0xffffffu, 6)
        << " toggle(bit31)=" << ((after & 0x80000000u) ? 1 : 0)
        << " fw_field[30:24]=0x" << hx((after >> 24) & 0x7fu, 2)
        << " low_match=" << (((after & 0x00ffffffu) == kScbdActiveOnBtlog) ? 1 : 0)
        << " toggle_match=" << ((after & 0x80000000u) ? 1 : 0);
    log(out.str());
    if ((after & 0x00ffffffu) != kScbdActiveOnBtlog || !(after & 0x80000000u))
      log("rtw8852a: WARNING GRANT scoreboard readback differs from the derived cfg_sb value (BT firmware may update toggle/driver bits; Linux itself only writes+sleeps, it does not verify this readback)");
  }
  return true;
}
} // namespace

bool rtw8852a_grant_diag_apply(Rtw89Proxy& proxy, Rtw8852aGrantDiag mode,
                               std::string& error, const Rtw8852aCoexLog& log) {
  error.clear();
  if (mode == Rtw8852aGrantDiag::None) {
    if (log) log("rtw8852a: GRANT diag mode=none (no scoreboard/grant writes)");
    return true;
  }
  if (mode != Rtw8852aGrantDiag::Scoreboard && mode != Rtw8852aGrantDiag::WOnly) {
    return fail(error, "GRANT diag invalid mode");
  }
  if (log) {
    log(std::string("rtw8852a: GRANT diag begin mode=") + grant_mode_name(mode) +
        (mode == Rtw8852aGrantDiag::WOnly
             ? " (zero-H2C WONLY: scoreboard + GNT_WL high/BT low + ctrl-path WL + PLUT WL)"
             : " (zero-H2C scoreboard ACTIVE|ON|BTLOG only)"));
  }
  if (!apply_scoreboard_diag(proxy, error, log)) return false;
  if (mode == Rtw8852aGrantDiag::Scoreboard) {
    if (log) log("rtw8852a: GRANT diag scoreboard apply complete (no GNT/ctrl-path/PLUT writes in this mode)");
    return true;
  }

  // ---- _set_ant(BTC_ANT_WONLY) / _set_gnt(SW_HI,SW_LO,SW_HI) ----
  // AX cfg_gnt writes the whole LTE_SW_CFG_1 word, does not preserve other bits.
  bool pre_ready = false, post_ready = false;
  std::uint32_t gnt_before = 0, gnt_after = 0;
  if (!lte_read(proxy, kRaxLteSwCfg1, gnt_before, error, pre_ready, "GRANT pre LTE_SW_CFG_1"))
    return false;
  if (log) {
    std::ostringstream out;
    out << "rtw8852a: GRANT WONLY LTE_SW_CFG_1[0038] pre=" << hx(gnt_before)
        << " lte_ready=" << (pre_ready ? 1 : 0)
        << " target=0x77007700 (WL RFC/BB S0+S1 SW_CTRL=1/SW_VAL=1; BT RFC/BB S0+S1 SW_CTRL=1/SW_VAL=0; no wlan_act on 8852A)";
    log(out.str());
  }
  if (!pre_ready) {
    if (log) log("rtw8852a: WARNING GRANT LTE pre-read ready poll timed out; proceeding with WONLY write as diagnostic");
  }
  bool write_ready = false;
  if (!lte_write(proxy, kRaxLteSwCfg1, kGntWonly, error, write_ready, "GRANT WONLY LTE_SW_CFG_1"))
    return false;
  if (!lte_read(proxy, kRaxLteSwCfg1, gnt_after, error, post_ready, "GRANT post LTE_SW_CFG_1"))
    return false;
  if (log) {
    std::ostringstream out;
    out << "rtw8852a: GRANT WONLY LTE_SW_CFG_1[0038] post=" << hx(gnt_after)
        << " target=0x77007700 sw_cfg_readback_match=" << (gnt_after == kGntWonly ? 1 : 0)
        << " lte_write_ready=" << (write_ready ? 1 : 0) << " lte_read_ready=" << (post_ready ? 1 : 0);
    log(out.str());
    if (gnt_after != kGntWonly || !post_ready)
      log("rtw8852a: WARNING GRANT WONLY LTE_SW_CFG_1 readback does not confirm 0x77007700");
  }

  // ---- rtw89_chip_cfg_ctrl_path(true): R_AX_SYS_SDIO_CTRL+3 bit2 = 1 ----
  auto ctrl_before = proxy.read8(kRaxSysSdioCtrl + 3);
  if (proxy.failed()) return fail(error, "GRANT ctrl path pre-read 0x0073 failed");
  if (!wr8(proxy, kRaxSysSdioCtrl + 3, static_cast<std::uint8_t>(ctrl_before | 0x04u), error, "GRANT ctrl path WL bit2"))
    return false;
  auto ctrl_after = proxy.read8(kRaxSysSdioCtrl + 3);
  if (proxy.failed()) return fail(error, "GRANT ctrl path post-read 0x0073 failed");

  // ---- _set_bt_plut(GNT_WL, GNT_WL): write16 R_AX_BT_PLT=0x0111 (whole word) ----
  const auto plt_before = proxy.read16(kRaxBtPlt);
  if (proxy.failed()) return fail(error, "GRANT PLUT pre-read 0xC67C failed");
  if (!wr16(proxy, kRaxBtPlt, kPltWonly, error, "GRANT BT_PLT WONLY")) return false;
  const auto plt_after = proxy.read16(kRaxBtPlt);
  if (proxy.failed()) return fail(error, "GRANT PLUT post-read 0xC67C failed");

  if (log) {
    std::ostringstream out;
    out << "rtw8852a: GRANT WONLY ctrl-path SDIO_CTRL+3[0073] " << hx(ctrl_before, 2) << "->"
        << hx(ctrl_after, 2) << " bit2=" << ((ctrl_after & 0x04u) ? 1 : 0)
        << " BT_PLT[C67C] " << hx(plt_before, 4) << "->" << hx(plt_after, 4)
        << " expected=0x0111 match=" << (plt_after == kPltWonly ? 1 : 0)
        << " (PLT_EN bit8 | RX_PLT_GNT_WL bit4 | TX_PLT_GNT_WL bit0)";
    log(out.str());
    log("rtw8852a: GRANT diag WONLY apply complete (diagnostic SW-forced WL grant; not full BTC firmware coexistence)");
    if ((ctrl_after & 0x04u) == 0 || plt_after != kPltWonly)
      log("rtw8852a: WARNING GRANT WONLY ctrl-path/PLT readback does not match target");
  }
  error.clear();
  return true;
}

void rtw8852a_grant_diag_log_status(Rtw89Proxy& proxy, Rtw8852aGrantDiag mode,
                                    std::string_view context, const Rtw8852aCoexLog& log) {
  if (!log || mode == Rtw8852aGrantDiag::None) return;
  const auto scbd = proxy.read32(kRaxScoreboard);
  const auto sdio = proxy.read8(kRaxSysSdioCtrl + 3);
  const auto plt = proxy.read16(kRaxBtPlt);
  bool lte_ready = false;
  std::uint32_t gnt = 0;
  std::string lte_error;
  const bool lte_ok = lte_read(proxy, kRaxLteSwCfg1, gnt, lte_error, lte_ready, "GRANT status LTE_SW_CFG_1");
  const bool scbd_ok = (scbd & 0x00ffffffu) == kScbdActiveOnBtlog && (scbd & 0x80000000u) != 0;
  const bool ctrl_ok = (sdio & 0x04u) != 0;
  const bool plt_ok = plt == kPltWonly;
  const bool mmio_ok = !proxy.failed() && lte_ok;
  const bool gnt_cfg_ok = lte_ok && lte_ready && gnt == kGntWonly;
  const bool retained = mmio_ok && (mode == Rtw8852aGrantDiag::Scoreboard ? scbd_ok : (scbd_ok && gnt_cfg_ok && ctrl_ok && plt_ok));
  std::ostringstream out;
  out << "rtw8852a: GRANT status[" << context << "] mode=" << grant_mode_name(mode)
      << " SCOREBOARD[00AC]=" << hx(scbd) << " drv_low24=0x" << hx(scbd & 0xffffffu, 6)
      << " toggle=" << ((scbd & 0x80000000u) ? 1 : 0) << " scoreboard_ok=" << (scbd_ok ? 1 : 0)
      << " SDIO_CTRL3[0073]=" << hx(sdio, 2) << " bit2=" << ((sdio & 0x04u) ? 1 : 0)
      << " BT_PLT[C67C]=" << hx(plt, 4) << " expected=0x0111 plt_ok=" << (plt_ok ? 1 : 0)
      << " LTE_SW_CFG1[0038]=" << (lte_ok ? hx(gnt) : std::string("READ_FAIL"))
      << " expected=0x77007700 lte_ready=" << (lte_ready ? 1 : 0) << " gnt_sw_cfg_readback_ok=" << (gnt_cfg_ok ? 1 : 0)
      << " mmio_ok=" << (mmio_ok ? 1 : 0) << " retained=" << (retained ? "yes" : "no")
      << " (SW_CFG1 confirms software configuration bits only, not directly measured GNT pins)";
  log(out.str());
  if (!retained) log("rtw8852a: WARNING GRANT diagnostic state is not fully retained/confirmed at this checkpoint");
}

} // namespace rtw89::ax
