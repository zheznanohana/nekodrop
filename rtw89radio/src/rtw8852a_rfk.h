// SPDX-License-Identifier: GPL-2.0-only
// RTL8852A (RTW89_CHIP_AX, 10EC:8852) host-side RFK calibration.
//
// Partial port of Linux drivers/net/wireless/realtek/rtw89/rtw8852a_rfk.c from
// the pinned snapshot research/linux-8852a/linux/ (torvalds/linux commit
// 204d9a62039b78714199e4e77b03d07618af1f3e).  RTL8852A has no firmware RFK:
// the host driver directly programs RF (0xc000/0xd000 windows, 20-bit RMW +
// 1 us) and BB (logical address + AX cr_base 0x10000) registers.
//
// Implemented, line-by-line against the snapshot:
//   rtw8852a_rfk_init    = rtw8852a_rck -> rtw8852a_dack -> rtw8852a_rx_dck(true)
//                          (rtw8852a.c:1486-1494, ops at rtw8852a.c:2295-2308)
//     * RCK  : _rck                    rtw8852a_rfk.c:1550-1591
//     * DACK : _dac_cal/_afe_init/_addck*/_dack*/_dack_reload*/_check_*
//              rtw8852a_rfk.c:164-551, wrapper at :3622-3632
//     * RXDCK: _set_rx_dck/_rx_dck/_wait_rx_mode
//              rtw8852a_rfk.c:1674-1778, wrapper at :3655-3675
//   rtw8852a_rfk_channel = rtw8852a_rx_dck(phy0, true) -> rtw8852a_iqk(phy0)
//                          -> rtw8852a_tssi(phy0) -> rtw8852a_dpk(phy0)
//                          (rtw8852a.c:1496-1512)
//     * RXDCK: as above (first step, always run).
//     * IQK  : rtw8852a_iqk/_wait_rx_mode/_iqk_init/_iqk/_doiqk/_iqk_by_path/
//              _iqk_get_ch_info/_iqk_macbb_setting/_iqk_preset/_doik... TXK +
//              RXK (2G: _iqk_nbrxk, 5G: _rxk_group_sel) + FLOK coarse/fine +
//              _iqk_restore/_iqk_afebb_restore + RF/BB backup/restore
//              rtw8852a_rfk.c:552-1672, wrapper :3641-3653.  Single-PHY
//              (dbcc_en=false): non-dbcc tables; the *_dbcc0 dump helpers
//              (iqk_xym_en/fft_en/sram_en/cfir_en, all false) are omitted.
//              Channel context (band/bw/channel) is derived from the tuned
//              hardware RF RR_CFGCH on path A (see read_chan_info).
//     * TSSI : rtw8852a_tssi (:3700-3729) = _tssi_disable -> per-path RF/
//              sys/txpwr_ctrl_bb/he_tb/dck/tmeter/dac_gain/slope_cal_org/
//              rf_gap/slope/pak -> _tssi_enable -> _tssi_set_efuse_to_de ->
//              _tssi_high_power.  Requires the factory TSSI calibration
//              (Rtw8852aRfkTssiCalib); WITHOUT it TSSI is skipped with a
//              warning.  NOT ported inside TSSI: _tssi_pre_tx (15 ms PMAC TX
//              measurement needing rtw89_phy_read_txpwr_limit and the
//              rtw8852a_bb_* PMAC helpers); _tssi_high_power takes the
//              conservative non-tracking branch for the same reason
//              (tracking/thermal compensation only, not emission).
//     * DPK  : rtw8852a_dpk (:3677-3693) -> _dpk (:2712-2725) with
//              _dpk_bypass_check/_dpk_force_bypass/_dpk_cal_select/_dpk_main/
//              _dpk_agc (SYNC->DGAIN->GAIN_LOSS->TXAGC loop)/_dpk_sync/_dpk_
//              gainloss/_dpk_pas_read/_dpk_set_offset/_dpk_idl_mpa/_dpk_fill_
//              result/_dpk_onoff/_dpk_kip_setting+restore/_dpk_manual_txcfir/
//              _dpk_bypass_rxcfir/_dpk_rf_setting/_dpk_tpg_sel/_dpk_table_
//              select/_dpk_set_mdpd_para/_dpk_lbk_rxiqk/_dpk_get_thermal and
//              the BB/RF/KIP backup+restore.  kpath=RF_AB (non-dbcc), gain=1,
//              force=false, is_dpk_enable=true, is_dpk_reload_en=false.
//              DPK leaves RR_MODOPT at the txagc it found (the TX AGC used for
//              normal TX) and writes R_DPD_CH0A/R_TXAGC_RFK/R_DPD_BND results.
//              _dpk_bypass_check uses options.fem_epa_{2,5}g (RFE=1 => false);
//              _dpk_kip_restore uses options.chip_cv (CBV=1 => no R_DPD_COM).
//
// Not ported (and not silently faked): DPK runtime tracking (_dpk_track /
// rtw8852a_dpk_track), TSSI track / tssi_scan / wifi_scan_notify,
// _tssi_pre_tx.  All 74 upstream reg5 tables are in rtw8852a_rfk_tables.inc.
//
// BTC coex notifications (rtw89_btc_ntfy_wl_rfk / rtw89_btc_phymap /
// rtw89_btc_ntfy_preserve_bt_time / rtw89_btc_ntfy_conn_rfk) and the MAC
// scheduler pause (rtw89_chip_stop_sch_tx / resume_sch_tx) have no counterpart
// in this codebase; they are intentional no-ops at the exact upstream call
// sites (see the comments in rtw8852a_rfk.cpp).
//
// ---------------------------------------------------------------------------
// How to call (rtw89aprobe / integration)
// ---------------------------------------------------------------------------
// Every step is a plain RF/BB register sequence over the already-initialized
// Rtw8852aPhy RF helpers and the existing RegProxy; no DMA/H2C queue is used,
// so RFK must run after Rtw8852aPhy::init() has loaded BB/RF/NCTL tables and
// the RF power state is enabled:
//
//   // once, after phy->init(...success...) and before/after set_channel():
//   std::string rfk_error;
//   if (!rtw89::ax::rtw8852a_rfk_init(*phy, proxy, log, rfk_error)) { ... }
//   // after every phy->set_channel(channel, width, ...) on channel change:
//   if (!rtw89::ax::rtw8852a_rfk_channel(*phy, proxy, log, rfk_error)) { ... }
//     -> runs RXDCK + IQK; TSSI is skipped (no factory calibration).
//   // TSSI-enabled variant (pass the early-stage state that is already in scope):
//   if (!rtw89::ax::rtw8852a_rfk_channel(*phy, proxy, log, rfk_error, state)) { ... }
//     -> RXDCK + IQK + TSSI; state.efuse / state.phycap_fields supply the TSSI
//        efuse offsets/thermal and phycap tssi_trim.  Equivalent explicit form:
//        auto calib = rtw89::ax::rtw8852a_rfk_tssi_calib_from_efuse(
//            state.efuse, state.phycap_fields);
//        rtw8852a_rfk_channel(*phy, proxy, log, rfk_error, calib);
//        or Rtw8852aRfk::set_tssi_calib(calib) before channel().
//
// Linux order is: rfk_init inside rtw89_phy_dm_init (after bb_sethw/NCTL and
// before set_channel), and rfk_channel after the RF/BB channel tune
// (rtw89_chip_set_channel -> rtw89_set_channel and set_channel_done).
// For this bring-up tree: call rtw8852a_rfk_init() once after phy->init() and
// call rtw8852a_rfk_channel() right after each successful phy->set_channel().
// RX calibration leaves RF mode in RX (RF 0x00 MOD=3) and restores the saved
// RSV1 / DCK fine tune, so it is safe to run with monitor RX armed.
//
// proxy is used directly for BB reads/writes; the logical Linux rtw89_phy_*
// addresses are converted here with +0x10000 (AX phy_def.cr_base, phy.c:9438),
// exactly like rtw8852a_phy.cpp.  No BE register or HWSI/ADSEL path is used.
// RF accesses go through Rtw8852aPhy::read_rf_register/write_rf_register, which
// already add cr_base and the required 1 us post-write delay.
//
// `Logger` is rtw89::ax::Logger (std::function<void(const std::string&)>);
// pass {} to stay silent.  Logs are prefixed "rtw8852a-rfk: ".
//
// Error / timeout policy (revised after the first real-card run)
// --------------------------------------------------------------
// Bus errors (failed proxy/RF read/write) abort immediately and return false
// with a stage/register/value description.  Calibration polls (RCK, ADDCK,
// MSBK, DADCK, wait_rx_mode) keep Linux's read_poll_timeout_atomic structure
// (read first, then delay_us, then timeout_us from the first read), but the
// TIMEOUTS are widened for user-mode RegProxy/IOCTL latency: Linux's atomic
// bus gives RCK 20 us and ADDCK/MSBK/DADCK/wait_rx_mode 5-10 ms, which is far
// below one Windows MMIO round trip.  The first real-card run showed RCK's
// done bit (RF 0x1c BIT(3)) already set in the very next register read after
// the poll had "timed out", and the RCK result was written back before the
// hardware calibration finished.  Timeouts now are: RCK 50 ms, ADDCK 100 ms,
// MSBK/DADCK 100 ms per poll, wait_rx_mode 50 ms (delay_us arguments stay
// upstream's 2/1/2 us).  In addition, a completion observed by a confirming
// re-read after the deadline is accepted as success (the bit may have landed
// while the final read was in flight).
//
// On a genuine poll timeout the remaining upstream steps are still executed,
// the timeout is logged ("TIMEOUT: ...") and counted in stats().  By default
// fail_on_timeout is FALSE (bring-up): timeouts are reported as warnings in
// the log and init()/channel() still return true so the probe can reach
// set_channel()/TX and report diagnostics.  Set options.fail_on_timeout=true
// for strict mode, where the call returns false with the timeout list.
// Per-stage results are always available in stats() and describe_status().
//
// State: DACK measurements live in this object (Rtw8852aRfk).  The convenience
// free functions create a fresh object per call; the Linux flow has no cross-
// call dependency on DACK state (dack_done/dack_cnt are informational), so
// both styles behave identically.  Use the class if you want to keep stats().
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>

#include "rtw8852a_early.h" // rtw89::ax::Logger (std::function<void(const std::string&)>)

class RegProxy;

namespace rtw89::ax {

class Rtw8852aPhy;

// struct rtw89_reg5_def (core.h:5353-5359) / enum rtw89_rfk_flag (phy.h:923-930).
enum Rtw8852aRfkFlag : std::uint8_t {
  kWrf = 0,   // rtw89_write_rf(path, addr, mask, data)
  kWm = 1,    // rtw89_phy_write32_mask(addr, mask, data)  data = unshifted field value
  kWs = 2,    // rtw89_phy_write32_set(addr, mask)
  kWc = 3,    // rtw89_phy_write32_clr(addr, mask)
  kDelay = 4, // udelay(data) microseconds
};

struct Rtw8852aRfkDef {
  Rtw8852aRfkFlag flag;
  std::uint8_t path;
  std::uint32_t addr;
  std::uint32_t mask;
  std::uint32_t data;
};
static_assert(sizeof(Rtw8852aRfkDef) == 16, "rtw89_reg5_def-compatible layout (u8,u8,pad,u32 x3)");

struct Rtw8852aRfkTable {
  const char* name;
  const Rtw8852aRfkDef* defs;
  std::uint32_t size;
};

// All 74 tables from rtw8852a_rfk_table.c (1232 defs), in upstream order.
// Backed by generated rtw8852a_rfk_tables.inc.
[[nodiscard]] std::span<const Rtw8852aRfkTable> rtw8852a_rfk_tables();
[[nodiscard]] const Rtw8852aRfkTable* rtw8852a_rfk_find_table(std::string_view name);

// struct rtw89_dack_info (core.h:6766-6779), same array shapes.
struct Rtw8852aRfkDackInfo {
  static constexpr std::size_t kPaths = 2;
  static constexpr std::size_t kIdx = 2;
  static constexpr std::size_t kMsbk = 16;
  bool dack_done = false;
  std::uint8_t msbk_d[kPaths][kIdx][kMsbk]{};
  std::uint8_t dadck_d[kPaths][kIdx]{};
  std::uint16_t addck_d[kPaths][kIdx]{};
  std::uint16_t biask_d[kPaths][kIdx]{};
  std::uint32_t dack_cnt = 0;
  bool addck_timeout[kPaths]{};
  bool dadck_timeout[kPaths]{};
  bool msbk_timeout[kPaths]{};
};

// struct rtw89_iqk_info (core.h:6811-6843): fields used by the ported 8852A
// IQK path.  Chanctx index is always 0 (SCC, slot [0][path]).
struct Rtw8852aRfkIqkInfo {
  bool lok_cor_fail[2][2]{};
  bool lok_fin_fail[2][2]{};
  bool iqk_tx_fail[2][2]{};
  bool iqk_rx_fail[2][2]{};
  std::uint32_t iqk_fail_cnt = 0;
  bool is_iqk_init = false;
  std::uint8_t iqk_band[2]{};
  std::uint8_t iqk_ch[2]{};
  std::uint8_t iqk_bw[2]{};
  std::uint8_t iqk_times = 0;
  std::uint8_t version = 0;
  std::uint32_t nb_txcfir[2]{};
  std::uint32_t nb_rxcfir[2]{};
  std::uint32_t bp_txkresult[2]{};
  std::uint32_t bp_rxkresult[2]{};
  std::uint32_t bp_iqkenable[2]{};
  bool is_wb_txiqk[2]{};
  bool is_wb_rxiqk[2]{};
  bool is_nbiqk = false;
  bool iqk_fft_en = false;
  bool iqk_xym_en = false;
  bool iqk_sram_en = false;
  bool iqk_cfir_en = false;
  std::uint32_t syn1to2 = 0;
  std::uint8_t iqk_mcc_ch[2][2]{};
  std::uint8_t iqk_table_idx[2]{};
};

// TSSI factory calibration, copied out of the eFuse by the early stage
// (EfuseFields::tssi / EfuseFields::thermal) and the phycap TSSI trim
// (PhycapFields::tssi_trim).  Mirrors what rtw8852a_efuse_parsing_tssi /
// rtw8852a_phycap_parsing_tssi leave in struct rtw89_tssi_info.  TSSI cannot
// run without it, so the 4-argument rtw8852a_rfk_channel() skips TSSI; pass a
// valid calibration via the overloads / Rtw8852aRfk::set_tssi_calib().
struct Rtw8852aRfkTssiCalib {
  bool valid = false;
  std::int8_t tssi_cck[2][6]{};    // tssi_info.tssi_cck[path][cck_group] (s8)
  std::int8_t tssi_mcs[2][19]{};   // tssi_info.tssi_mcs[path][mcs_group]
  std::int8_t tssi_trim[2][8]{};   // tssi_info.tssi_trim[path][trim_group]
  std::uint8_t thermal[2]{0xFF, 0xFF}; // tssi_info.thermal[path] (eFuse path_a/b_therm)
};

// struct rtw89_tssi_info subset written by the ported TSSI path.
struct Rtw8852aRfkTssiInfo {
  bool is_tssi_mode[2]{};
  bool tssi_done = false;
  std::uint8_t base_thermal[2]{};
  std::uint8_t default_txagc_offset[2]{};
  std::int8_t extra_ofst[2]{};
  bool tssi_tracking_check[2]{};
  std::int8_t tssi_cck_last[2][6]{}; // mirrors of the efuse fields used
  std::int8_t tssi_mcs_last[2][19]{};
  std::int8_t tssi_trim_last[2][8]{};
};

// struct rtw89_dpk_bkup_para / struct rtw89_dpk_info (core.h:6848-6873) subset.
struct Rtw8852aRfkDpkBkup {
  std::uint8_t band = 0;
  std::uint8_t bw = 0;
  std::uint8_t ch = 0;
  std::uint8_t path_ok = 0;
  std::uint8_t mdpd_en = 0;
  std::uint8_t txagc_dpk = 0;
  std::uint8_t ther_dpk = 0;
  std::uint8_t gs = 0;
  std::uint16_t pwsf = 0;
};
struct Rtw8852aRfkDpkInfo {
  bool is_dpk_enable = false;
  bool is_dpk_reload_en = false;
  std::uint16_t dc_i[2][2]{};
  std::uint16_t dc_q[2][2]{};
  std::uint8_t corr_val[2][2]{};
  std::uint8_t corr_idx[2][2]{};
  std::uint8_t cur_idx[2]{};
  std::uint8_t cur_k_set = 0;
  Rtw8852aRfkDpkBkup bp[2][2];
  std::uint8_t max_dpk_txagc[2]{};
  std::uint32_t dpk_order[2]{};
  bool done = false;
};

// Extra diagnostics for bring-up (not part of Linux's structs).
struct Rtw8852aRfkStats {
  std::uint32_t bb_reads = 0;
  std::uint32_t bb_writes = 0;
  std::uint32_t rf_reads = 0;
  std::uint32_t rf_writes = 0;
  std::uint32_t table_executions = 0;
  std::uint32_t table_defs = 0;
  std::uint64_t delay_us = 0; // explicit delays issued (tables + fsleep/udelay)
  std::uint32_t poll_timeouts = 0;
  bool rck_done = false;
  bool rck_timeout[2]{};
  Rtw8852aRfkDackInfo dack;
  std::uint32_t rx_dck_runs = 0;
  std::uint32_t rx_dck_wait_rx_timeouts = 0;
  bool channel_rx_dck_done = false;
  bool channel_iqk_done = false;
  bool channel_tssi_done = false;
  bool channel_dpk_done = false;
  std::uint32_t channel_calls = 0;
  Rtw8852aRfkIqkInfo iqk;
  Rtw8852aRfkTssiInfo tssi;
  Rtw8852aRfkDpkInfo dpk;
};

struct Rtw8852aRfkOptions {
  bool init_rck = true;
  bool init_dack = true;
  bool init_rx_dck = true;
  bool channel_rx_dck = true;
  bool channel_iqk = true;
  // TSSI runs only when Rtw8852aRfkTssiCalib::valid is true; otherwise it is
  // skipped with a warning log.
  bool channel_tssi = true;
  bool channel_dpk = true;
  // Inputs for the DPK path that are not visible to the RFK module:
  // chip CV (0=CAV 1=CBV 2=CCV; DPK _dpk_kip_restore writes R_DPD_COM BIT(15)
  // only when cv > CBV) and the FEM external-PA flags used by
  // _dpk_bypass_check() (rtw8852a_fem_setup: RFE 1 => both false).
  std::uint8_t chip_cv = 1;
  bool fem_epa_2g = false;
  bool fem_epa_5g = false;
  // true: poll timeouts make init()/channel() return false (after running the
  // remaining Linux steps).  false (default, bring-up): timeouts are only
  // logged as warnings and recorded in stats(); the call still returns true.
  bool fail_on_timeout = false;
};

// Stateful RFK runner for one Rtw8852aPhy + RegProxy pair.  Not thread-safe;
// call it from the same control path that runs PHY init / set_channel.
class Rtw8852aRfk {
 public:
  Rtw8852aRfk(Rtw8852aPhy& phy, RegProxy& proxy, Logger log = {});
  ~Rtw8852aRfk();
  Rtw8852aRfk(const Rtw8852aRfk&) = delete;
  Rtw8852aRfk& operator=(const Rtw8852aRfk&) = delete;

  void set_options(const Rtw8852aRfkOptions& options);
  [[nodiscard]] const Rtw8852aRfkOptions& options() const;
  void set_tssi_calib(const Rtw8852aRfkTssiCalib& calib);
  [[nodiscard]] const Rtw8852aRfkTssiCalib& tssi_calib() const;

  // rtw8852a_rfk_init: RCK (both paths) -> DACK (_dac_cal) -> RX_DCK(AFE).
  bool init(std::string& error);
  // rtw8852a_rfk_channel: RX_DCK(AFE) only (IQK/TSSI/DPK not ported).
  bool channel(std::string& error);

  [[nodiscard]] const Rtw8852aRfkStats& stats() const;
  [[nodiscard]] std::string describe_status() const;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

// Convenience entry points requested by the integration contract.
bool rtw8852a_rfk_init(Rtw8852aPhy& phy, RegProxy& proxy, const Logger& log,
                       std::string& error);
bool rtw8852a_rfk_channel(Rtw8852aPhy& phy, RegProxy& proxy, const Logger& log,
                          std::string& error);

// TSSI-enabled variants.  rtw8852a_rfk_tssi_calib_from_efuse() copies the
// early-stage eFuse/phycap fields into Rtw8852aRfkTssiCalib; the EarlyState
// overload is the one-liner for the probe:
//   rtw8852a_rfk_channel(*phy, proxy, log, error, state)
// (equiv. rtw8852a_rfk_channel(*phy, proxy, log, error,
//      rtw8852a_rfk_tssi_calib_from_efuse(state.efuse, state.phycap_fields))).
// The plain 4-argument call keeps IQK enabled and skips TSSI with a log line.
[[nodiscard]] Rtw8852aRfkTssiCalib rtw8852a_rfk_tssi_calib_from_efuse(const EfuseFields& efuse,
                                                                     const PhycapFields& phycap);
bool rtw8852a_rfk_channel(Rtw8852aPhy& phy, RegProxy& proxy, const Logger& log,
                          std::string& error, const Rtw8852aRfkTssiCalib& tssi_calib);
bool rtw8852a_rfk_channel(Rtw8852aPhy& phy, RegProxy& proxy, const Logger& log,
                          std::string& error, const EarlyState& state);

// Optional RX-only diagnostic calibration: runs only the non-TX RX DCK/AFE
// (channel_iqk/tssi/dpk disabled), used during the M3 RX-only bring-up.
// M4 transmit-enabled channel tuning uses the regular full rtw8852a_rfk_channel
// (RX DCK -> IQK -> TSSI -> DPK) for both 2.4 GHz and 5 GHz.
bool rtw8852a_rfk_channel_rx_only(Rtw8852aPhy& phy, RegProxy& proxy,
                                  const Logger& log, std::string& error);

// Offline selftest (no hardware): verifies the generated table set (74 tables,
// 1232 defs, flag histogram, masks/data alignment, key per-table counts and a
// few spot values), the register constants used by the ported functions and
// the table lookup helper.  Returns false and fills error on the first failure.
[[nodiscard]] bool rtw8852a_rfk_selftest(std::string& error);

} // namespace rtw89::ax
