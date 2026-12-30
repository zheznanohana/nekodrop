// SPDX-License-Identifier: GPL-2.0-only
// RTL8852A host-side RFK: RCK + DACK + RX DCK.
//
// Ported line-by-line from the pinned Linux rtw89 snapshot
// research/linux-8852a/linux/rtw8852a_rfk.c (torvalds/linux commit
// 204d9a62039b78714199e4e77b03d07618af1f3e).  Upstream function names are kept
// in the comments next to each method so every block can be diffed directly.
// Register constants and the reg5 tables are generated from the same snapshot
// into rtw8852a_rfk_tables.inc (see the header of that file).
//
// No kernel framework is used here:
//   * rtw89_phy_read32 / write32(_set/_clr/_mask)  -> bb_read/write_field/set/clr
//     on RegProxy with the AX cr_base 0x10000 added (phy.c:9438).
//   * rtw89_read_rf / write_rf                     -> Rtw8852aPhy helpers
//     (direct 0xc000/0xd000 windows, 20-bit, 1 us post-write delay inside PHY).
//   * rtw89_rfk_parser                             -> parse_table() below.
//   * read_poll_timeout_atomic                     -> poll_loop() below, same
//     immediate-first-read / delay_us / timeout_us semantics.
//   * udelay(n) / fsleep(n)                        -> delay_us(n) (busy wait).
//   * BTC coex notifications and scheduler pause    -> no-op, marked NO-OP.
#include "rtw8852a_rfk.h"

#include "rtw8852a_phy.h"

#include <algorithm>
#include <bit>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <iterator>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace rtw89::ax {
namespace rfk {
// Generated inside rtw89::ax::rfk: namespace reg { R_*/B_*/RR_* constants } and
// kT_rtw8852a_* table objects + kAllRfkTables.
#include "rtw8852a_rfk_tables.inc"
} // namespace rfk

namespace {

using namespace rfk;     // kT_* tables
using namespace rfk::reg; // R_*/B_*/RR_* constants (generated from reg.h)

constexpr std::uint32_t kPhyCrBase = 0x10000u; // rtw89_phy_gen_ax.cr_base (phy.c:9438)
constexpr std::uint32_t kRfRegMask = 0x000FFFFFu; // RFREG_MASK (core.h:48)
constexpr std::uint32_t kMaskDword = 0xFFFFFFFFu; // MASKDWORD (core.h:47)
constexpr std::uint8_t kPathA = 0;
constexpr std::uint8_t kPathB = 1;
constexpr std::uint8_t kRfPathMax = 2;
// enum rtw89_rf_path_bit: RF_A = BIT(0), RF_B = BIT(1), RF_AB = RF_A | RF_B.
// _kpath() returns RF_AB because 8852A is single-PHY here (dbcc_en = false).
constexpr std::uint32_t kRfAb = 0x3u;
constexpr std::size_t kDackMsbkNr = 16; // RTW89_DACK_MSBK_NR (core.h:6768)
constexpr std::size_t kAddcTavg = 100;  // ADDC_T_AVG (rtw8852a_rfk.c:354)
// Linux errno ETIMEDOUT, only used for the upstream-style "ret = %d" log lines.
constexpr int kETimedOut = -110;

// Poll timeouts.  Linux's read_poll_timeout_atomic values assume an atomic
// MMIO read costing ~1 us: RCK 20 us (delay 2), ADDCK/MSBK/DADCK 10000 us
// (delay 1), wait_rx_mode 5000 us (delay 2).  A user-mode RegProxy/IOCTL round
// trip on Windows is tens to hundreds of microseconds, so 20 us expires after
// the very first read; the first real-card run showed RF 0x1c.BIT(3) set in
// the next read right after the "timeout".  Keep the upstream delay_us values
// and widen only the timeout budgets to give the hardware hundreds of retries.
constexpr std::uint32_t kRckPollTimeoutUs = 50000;        // Linux: 20 us
constexpr std::uint32_t kAddckPollTimeoutUs = 100000;     // Linux: 10000 us
constexpr std::uint32_t kDackPollTimeoutUs = 100000;      // Linux: 10000 us
constexpr std::uint32_t kWaitRxPollTimeoutUs = 50000;     // Linux: 5000 us
constexpr std::uint32_t kIqkPollTimeoutUs = 100000;       // Linux: 8200 us (R_NCTL_RPT/0xbff8 == 0x55 poll)
constexpr std::uint32_t kMaskByte0 = 0x000000FFu;

// enum rtw8852a_iqk_type (rtw8852a_rfk.c:540-550)
enum IqkType : std::uint8_t {
  kIqkIdTxagc = 0,
  kIqkIdFlokCoarse = 1,
  kIqkIdFlokFine = 2,
  kIqkIdTxk = 3,
  kIqkIdRxagc = 4,
  kIqkIdRxk = 5,
  kIqkIdNbtxk = 6,
  kIqkIdNbrxk = 7,
};

std::string hex32(std::uint32_t value) {
  char text[11]{};
  std::snprintf(text, sizeof(text), "0x%08x", static_cast<unsigned>(value));
  return text;
}

std::string hex20(std::uint32_t value) {
  char text[8]{};
  std::snprintf(text, sizeof(text), "0x%05x", static_cast<unsigned>(value & kRfRegMask));
  return text;
}

// FIELD_GET_SIGNED(mask, reg): extract a (non-contiguous-free) field and sign
// extend from the field's top bit.  Only used by _check_addc's debug averages.
std::int32_t field_get_signed(std::uint32_t mask, std::uint32_t reg) {
  const unsigned shift = static_cast<unsigned>(std::countr_zero(mask));
  const unsigned width = static_cast<unsigned>(std::popcount(mask));
  const std::uint32_t value = (reg & mask) >> shift;
  const std::uint32_t sign_bit = 1u << (width - 1u);
  return static_cast<std::int32_t>((value ^ sign_bit) - sign_bit);
}

} // namespace

// ---------------------------------------------------------------------------
// Rtw8852aRfk::Impl
// ---------------------------------------------------------------------------
struct Rtw8852aRfk::Impl {
  Impl(Rtw8852aPhy& phy_, RegProxy& proxy_, Logger log_)
      : phy(phy_), proxy(proxy_), log(std::move(log_)) {}

  Rtw8852aPhy& phy;
  RegProxy& proxy;
  Logger log;
  Rtw8852aRfkOptions options;
  Rtw8852aRfkStats stats;
  // rtwdev->is_tssi_mode[]: rtw8852a_rfk_init() clears both before RCK
  // (rtw8852a.c:1488-1489).  Only _rx_dck consults it here; TSSI is not
  // ported, so it stays false.  Kept for line-by-line fidelity.
  bool is_tssi_mode[kRfPathMax] = {false, false};
  // Timeout descriptions collected during one init()/channel() call.
  std::vector<std::string> timeouts;
  // Last poll_loop() diagnostics, appended to timeout log lines.
  std::uint32_t last_poll_attempts = 0;
  std::uint32_t last_poll_last_value = 0;
  std::uint32_t last_poll_timeout_us = 0;
  // Channel currently programmed into the hardware (derived from RF RR_CFGCH,
  // set at the start of channel()); enum values match Linux rtw89_band /
  // rtw89_bandwidth: band 0=2G 1=5G; bw 0=20M 1=40M 2=80M.
  std::uint8_t cur_band = 0;
  std::uint8_t cur_bw = 0;
  std::uint8_t cur_ch = 0;
  std::uint8_t cur_subband = 0; // enum rtw89_subband: 0=2G 1=5G band1 3=5G band3 4=5G band4
  // TSSI factory calibration; valid=false by default -> TSSI skipped.
  Rtw8852aRfkTssiCalib tssi_calib;
  // Sticky I/O failure state for the compact IQK (and later TSSI/DPK) surface.
  bool io_ok = true;
  std::string io_error;

  // ---- logging -----------------------------------------------------------
  void log_msg(const std::string& text) const {
    if (log) log("rtw8852a-rfk: " + text);
  }
  void note_timeout(const std::string& what) {
    ++stats.poll_timeouts;
    char diag[96]{};
    std::snprintf(diag, sizeof(diag), " [poll attempts=%u, last=0x%x, budget=%u us]",
                  static_cast<unsigned>(last_poll_attempts),
                  static_cast<unsigned>(last_poll_last_value),
                  static_cast<unsigned>(last_poll_timeout_us));
    const std::string full = what + diag;
    timeouts.push_back(full);
    if (log) log("rtw8852a-rfk: TIMEOUT: " + full);
  }
  std::string timeout_summary() const {
    std::string joined;
    for (const auto& t : timeouts) {
      if (!joined.empty()) joined += "; ";
      joined += t;
    }
    return joined;
  }
  bool finish_timeouts(const char* stage, std::string& error) {
    if (timeouts.empty()) return true;
    if (!options.fail_on_timeout) {
      log_msg(std::string("WARNING: ") + stage + ": " + std::to_string(timeouts.size()) +
              " calibration poll timeout(s) ignored (fail_on_timeout=false): " +
              timeout_summary());
      return true;
    }
    error = std::string(stage) + ": " + std::to_string(timeouts.size()) +
            " calibration poll timeout(s): " + timeout_summary();
    return false;
  }

  // ---- delays ------------------------------------------------------------
  void delay_us(std::uint32_t us) {
    stats.delay_us += us;
    // Linux udelay(): busy wait.  fsleep(600) is 600 MICROseconds as well.
    const auto start = std::chrono::steady_clock::now();
    const auto deadline = start + std::chrono::microseconds(us);
    while (std::chrono::steady_clock::now() < deadline) std::this_thread::yield();
  }

  // ---- BB access (logical rtw89_phy_* address, cr_base added here) -------
  // rtw89_read32(rtwdev, addr + cr_base) / rtw89_phy_read32_mask (phy.h:798-806).
  bool bb_read(std::uint32_t logical, std::uint32_t& value, std::string& error) {
    const std::uint32_t physical = logical + kPhyCrBase;
    const std::uint32_t raw = proxy.read32(physical);
    ++stats.bb_reads;
    if (proxy.failed() || raw == 0xFFFFFFFFu || raw == 0xEAEAEAEAu) {
      error = "BB read logical=" + hex32(logical) + " physical=" + hex32(physical) +
              " returned " + hex32(raw) +
              (proxy.failed() ? " [RegProxy failed]" : " [dead-bus value]");
      return false;
    }
    value = raw;
    return true;
  }
  // rtw89_read32_mask: returns the field shifted down to bit 0.
  bool bb_read_field(std::uint32_t logical, std::uint32_t mask, std::uint32_t& field,
                     std::string& error) {
    if (mask == 0) {
      error = "BB read mask is zero at logical=" + hex32(logical);
      return false;
    }
    std::uint32_t raw = 0;
    if (!bb_read(logical, raw, error)) return false;
    field = (raw & mask) >> std::countr_zero(mask);
    return true;
  }
  // rtw89_raw_write32 / rtw89_phy_write32 (full 32-bit write).
  bool bb_write(std::uint32_t logical, std::uint32_t value, std::string& error) {
    const std::uint32_t physical = logical + kPhyCrBase;
    ++stats.bb_writes;
    if (!proxy.write32(physical, value) || proxy.failed()) {
      error = "BB write logical=" + hex32(logical) + " physical=" + hex32(physical) +
              " value=" + hex32(value) + " failed";
      return false;
    }
    return true;
  }
  // rtw89_write32_mask: data is an unshifted field value; shift by ctz(mask),
  // then (orig & ~mask) | ((data << shift) & mask).  See core.h:8476-8500.
  bool bb_write_field(std::uint32_t logical, std::uint32_t mask, std::uint32_t data,
                      std::string& error) {
    if (mask == 0) {
      error = "BB write mask is zero at logical=" + hex32(logical);
      return false;
    }
    std::uint32_t orig = 0;
    if (!bb_read(logical, orig, error)) return false;
    const unsigned shift = static_cast<unsigned>(std::countr_zero(mask));
    const std::uint32_t updated = (orig & ~mask) | ((data << shift) & mask);
    return bb_write(logical, updated, error);
  }
  // rtw89_write32_set: orig | bits.
  bool bb_set(std::uint32_t logical, std::uint32_t bits, std::string& error) {
    std::uint32_t orig = 0;
    if (!bb_read(logical, orig, error)) return false;
    return bb_write(logical, orig | bits, error);
  }
  // rtw89_write32_clr: orig & ~bits.
  bool bb_clr(std::uint32_t logical, std::uint32_t bits, std::string& error) {
    std::uint32_t orig = 0;
    if (!bb_read(logical, orig, error)) return false;
    return bb_write(logical, orig & ~bits, error);
  }

  // ---- RF access (Rtw8852aPhy direct AX windows, 20-bit, 1 us inside) ----
  // rtw89_read_rf(path, addr, mask): returns the field shifted down to bit 0.
  bool rf_read(std::uint8_t path, std::uint32_t addr, std::uint32_t mask,
               std::uint32_t& field, std::string& error) {
    if (mask == 0 || (mask & ~kRfRegMask) != 0) {
      error = "RF read invalid mask " + hex32(mask) + " at path=" + std::to_string(path) +
              " addr=" + hex20(addr);
      return false;
    }
    std::uint32_t raw = 0;
    std::string detail;
    if (!phy.read_rf_register(path, addr & 0xFFu, raw, detail)) {
      error = "RF read path=" + std::string(path == kPathA ? "A" : "B") + " addr=" +
              hex20(addr) + " mask=" + hex32(mask) + " failed: " + detail;
      return false;
    }
    ++stats.rf_reads;
    field = (raw & mask) >> std::countr_zero(mask);
    return true;
  }
  // rtw89_write_rf(path, addr, mask, data): data is unshifted; PHY does
  // (old & ~mask) | ((data << ctz(mask)) & mask), full 20-bit wire value, then
  // udelay(1).
  bool rf_write(std::uint8_t path, std::uint32_t addr, std::uint32_t mask,
                std::uint32_t data, std::string& error) {
    if (mask == 0 || (mask & ~kRfRegMask) != 0) {
      error = "RF write invalid mask " + hex32(mask) + " at path=" + std::to_string(path) +
              " addr=" + hex20(addr);
      return false;
    }
    std::string detail;
    if (!phy.write_rf_register(path, addr & 0xFFu, mask, data, detail)) {
      error = "RF write path=" + std::string(path == kPathA ? "A" : "B") + " addr=" +
              hex20(addr) + " mask=" + hex32(mask) + " data=" + hex32(data) + " failed: " +
              detail;
      return false;
    }
    ++stats.rf_writes;
    return true;
  }

  // ---- compact I/O surface used by the IQK/TSSI/DPK translations ---------
  // Same bb_*/rf_* primitives as above, but the first bus failure is latched
  // in io_ok/io_error so the upstream-shaped code can stay readable.  The
  // caller checks io_ok() at stage boundaries and turns it into error/false.
  void io_fail(const std::string& what) {
    if (io_ok) {
      io_ok = false;
      io_error = what;
    }
  }
  void io_begin() {
    io_ok = true;
    io_error.clear();
  }
  bool wr32(std::uint32_t logical, std::uint32_t value) {
    if (!io_ok) return false;
    std::string e;
    if (!bb_write(logical, value, e)) { io_fail(e); return false; }
    return true;
  }
  bool wm32(std::uint32_t logical, std::uint32_t mask, std::uint32_t data) {
    if (!io_ok) return false;
    std::string e;
    if (!bb_write_field(logical, mask, data, e)) { io_fail(e); return false; }
    return true;
  }
  bool ws32(std::uint32_t logical, std::uint32_t bits) {
    if (!io_ok) return false;
    std::string e;
    if (!bb_set(logical, bits, e)) { io_fail(e); return false; }
    return true;
  }
  bool wc32(std::uint32_t logical, std::uint32_t bits) {
    if (!io_ok) return false;
    std::string e;
    if (!bb_clr(logical, bits, e)) { io_fail(e); return false; }
    return true;
  }
  bool rd32(std::uint32_t logical, std::uint32_t& value) {
    if (!io_ok) return false;
    std::string e;
    if (!bb_read(logical, value, e)) { io_fail(e); return false; }
    return true;
  }
  bool rdm32(std::uint32_t logical, std::uint32_t mask, std::uint32_t& field) {
    if (!io_ok) return false;
    std::string e;
    if (!bb_read_field(logical, mask, field, e)) { io_fail(e); return false; }
    return true;
  }
  bool rfw(std::uint8_t path, std::uint32_t addr, std::uint32_t mask, std::uint32_t data) {
    if (!io_ok) return false;
    std::string e;
    if (!rf_write(path, addr, mask, data, e)) { io_fail(e); return false; }
    return true;
  }
  bool rfr(std::uint8_t path, std::uint32_t addr, std::uint32_t mask, std::uint32_t& field) {
    if (!io_ok) return false;
    std::string e;
    if (!rf_read(path, addr, mask, field, e)) { io_fail(e); return false; }
    return true;
  }
  bool rfrf(std::uint8_t path, std::uint32_t addr, std::uint32_t& value) {
    return rfr(path, addr, kRfRegMask, value);
  }
  // Convenience: read a masked RF field; 0 on bus failure (io_ok latched false).
  std::uint32_t rfr_field(std::uint8_t path, std::uint32_t addr, std::uint32_t mask) {
    std::uint32_t v = 0;
    if (!io_ok) return 0;
    std::string e;
    if (!rf_read(path, addr, mask, v, e)) {
      io_fail(e);
      return 0;
    }
    return v;
  }

  // ---- read_poll_timeout_atomic equivalent -------------------------------
  // Template matches include/linux/iopoll.h: read first (sleep_before_first =
  // false), succeed iff cond(value), otherwise if timeout_us elapsed since the
  // first read => -ETIMEDOUT, else delay_us and retry.  Bus errors abort.
  // Windows deviation: when the deadline is reached, perform one confirming
  // re-read before declaring a timeout, so a completion bit that landed while
  // the last (slow) IOCTL was in flight is accepted instead of being reported
  // as a timeout.
  template <typename ReadFn, typename CondFn>
  bool poll_loop(std::uint32_t delay_us_arg, std::uint32_t timeout_us, ReadFn&& read,
                 CondFn&& cond, bool& timed_out, std::string& /*error*/) {
    timed_out = false;
    last_poll_attempts = 0;
    last_poll_last_value = 0;
    last_poll_timeout_us = timeout_us;
    const auto start = std::chrono::steady_clock::now();
    for (;;) {
      std::uint32_t value = 0;
      if (!read(value)) return false;
      ++last_poll_attempts;
      last_poll_last_value = value;
      if (cond(value)) return true;
      if (std::chrono::steady_clock::now() - start >= std::chrono::microseconds(timeout_us)) {
        // Late-completion confirmation read (see comment above).
        if (!read(value)) return false;
        ++last_poll_attempts;
        last_poll_last_value = value;
        if (cond(value)) return true;
        timed_out = true;
        return true;
      }
      delay_us(delay_us_arg);
    }
  }
  bool poll_bb_field(std::uint32_t logical, std::uint32_t mask, std::uint32_t delay_us_arg,
                     std::uint32_t timeout_us, bool& timed_out, std::string& error) {
    return poll_loop(
        delay_us_arg, timeout_us,
        [&](std::uint32_t& value) { return bb_read_field(logical, mask, value, error); },
        [](std::uint32_t value) { return value != 0; }, timed_out, error);
  }
  // Like poll_bb_field but succeeds only when the field equals `expected`
  // (Linux read_poll_timeout_atomic(..., val, val == 0x55, ...) for IQK/DPK).
  bool poll_bb_field_eq(std::uint32_t logical, std::uint32_t mask, std::uint32_t expected,
                        std::uint32_t delay_us_arg, std::uint32_t timeout_us,
                        bool& timed_out, std::string& error) {
    return poll_loop(
        delay_us_arg, timeout_us,
        [&](std::uint32_t& value) { return bb_read_field(logical, mask, value, error); },
        [expected](std::uint32_t value) { return value == expected; }, timed_out, error);
  }
  bool poll_rf_field(std::uint8_t path, std::uint32_t addr, std::uint32_t mask,
                     std::uint32_t delay_us_arg, std::uint32_t timeout_us, bool& timed_out,
                     std::string& error) {
    return poll_loop(
        delay_us_arg, timeout_us,
        [&](std::uint32_t& value) { return rf_read(path, addr, mask, value, error); },
        [](std::uint32_t value) { return value != 0; }, timed_out, error);
  }

  // ---- rtw89_rfk_parser (phy.c:8848-8861) --------------------------------
  bool parse_table(const Rtw8852aRfkTable& table, std::string& error) {
    ++stats.table_executions;
    for (std::uint32_t i = 0; i < table.size; ++i) {
      const Rtw8852aRfkDef& def = table.defs[i];
      ++stats.table_defs;
      bool ok = true;
      switch (def.flag) {
        case kWrf:
          ok = rf_write(static_cast<std::uint8_t>(def.path), def.addr, def.mask, def.data,
                        error);
          break;
        case kWm:
          ok = bb_write_field(def.addr, def.mask, def.data, error);
          break;
        case kWs:
          ok = bb_set(def.addr, def.mask, error);
          break;
        case kWc:
          ok = bb_clr(def.addr, def.mask, error);
          break;
        case kDelay:
          delay_us(def.data);
          break;
        default:
          error = "RFK table " + std::string(table.name) + " entry " +
                  std::to_string(i) + " has unknown flag " +
                  std::to_string(static_cast<unsigned>(def.flag));
          return false;
      }
      if (!ok) {
        error = "RFK table " + std::string(table.name) + " entry " + std::to_string(i) +
                "/" + std::to_string(table.size) + " flag=" +
                std::to_string(static_cast<unsigned>(def.flag)) + " path=" +
                std::to_string(static_cast<unsigned>(def.path)) + " addr=" +
                hex32(def.addr) + " mask=" + hex32(def.mask) + " data=" + hex32(def.data) +
                " failed: " + error;
        return false;
      }
    }
    return true;
  }
  // rtw89_rfk_parser_by_cond(dev, cond, tbl_t, tbl_f).
  bool parse_table_cond(bool cond, const Rtw8852aRfkTable& when_true,
                        const Rtw8852aRfkTable& when_false, std::string& error) {
    return parse_table(cond ? when_true : when_false, error);
  }

  // =======================================================================
  // RCK: _rck (rtw8852a_rfk.c:1550-1591)
  // =======================================================================
  bool rck_path(std::uint8_t path, std::string& error) {
    log_msg("[RCK] ====== S" + std::to_string(path) + " RCK ======");
    std::uint32_t rf_reg5 = 0;
    // rtw89_read_rf(path, RR_RSV1, RFREG_MASK)
    if (!rf_read(path, RR_RSV1, kRfRegMask, rf_reg5, error)) return false;
    if (!rf_write(path, RR_RSV1, RR_RSV1_RST, 0x0, error)) return false;
    if (!rf_write(path, RR_MOD, RR_MOD_MASK, RR_MOD_V_RX, error)) return false;

    std::uint32_t mod_val = 0;
    if (!rf_read(path, RR_MOD, kRfRegMask, mod_val, error)) return false;
    log_msg("[RCK] RF0x00 = " + hex20(mod_val));

    // RCK trigger: RR_RCKC (0x1b) = 0x00240 full 20-bit write.
    if (!rf_write(path, RR_RCKC, kRfRegMask, 0x00240u, error)) return false;

    // read_poll_timeout_atomic(rtw89_read_rf, val, val, 2, 20, false,
    //                          rtwdev, path, 0x1c, BIT(3))
    bool timed_out = false;
    if (!poll_rf_field(path, 0x1c, 0x8u, 2, kRckPollTimeoutUs, timed_out, error)) return false;
    if (timed_out) {
      stats.rck_timeout[path] = true;
      note_timeout("[RCK] S" + std::to_string(path) + " timeout: RF 0x1c BIT(3) not set within " +
                   std::to_string(kRckPollTimeoutUs) + " us");
    }
    log_msg("[RCK] RCK ret = " + std::to_string(timed_out ? kETimedOut : 0));

    // rck_val = read_rf(path, RR_RCKC, RR_RCKC_CA); write_rf(path, RR_RCKC,
    // RFREG_MASK, rck_val)
    std::uint32_t rck_val = 0;
    if (!rf_read(path, RR_RCKC, RR_RCKC_CA, rck_val, error)) return false;
    if (!rf_write(path, RR_RCKC, kRfRegMask, rck_val, error)) return false;

    // RCK_ADC_OFFSET
    if (!rf_write(path, RR_RCKO, RR_RCKO_OFF, 0x4, error)) return false;
    if (!rf_write(path, RR_RFC, RR_RFC_CKEN, 0x1, error)) return false;
    if (!rf_write(path, RR_RFC, RR_RFC_CKEN, 0x0, error)) return false;
    if (!rf_write(path, RR_RSV1, kRfRegMask, rf_reg5, error)) return false;

    std::uint32_t c = 0, s = 0, o = 0;
    if (!rf_read(path, RR_RCKC, kRfRegMask, c, error)) return false;
    if (!rf_read(path, RR_RCKS, kRfRegMask, s, error)) return false;
    if (!rf_read(path, RR_RCKO, kRfRegMask, o, error)) return false;
    log_msg("[RCK] RF 0x1b / 0x1c / 0x1d = " + hex20(c) + " / " + hex20(s) + " / " + hex20(o));
    return true;
  }

  // rtw8852a_rck (rtw8852a_rfk.c:3622-3629): both paths, A then B.
  bool rck(std::string& error) {
    for (std::uint8_t path = 0; path < kRfPathMax; ++path) {
      if (!rck_path(path, error)) return false;
    }
    stats.rck_done = true;
    return true;
  }

  // =======================================================================
  // DACK (rtw8852a_rfk.c:164-551, wrapper :3631-3638)
  // =======================================================================
  // _afe_init (:164-167)
  bool afe_init(std::string& error) {
    return parse_table(kT_rtw8852a_rfk_afe_init_defs, error);
  }

  // _addck_backup (:169-185)
  bool addck_backup(std::string& error) {
    Rtw8852aRfkDackInfo& dack = stats.dack;
    if (!bb_clr(R_S0_RXDC2, B_S0_RXDC2_SEL, error)) return false;
    std::uint32_t v = 0;
    if (!bb_read_field(R_S0_ADDCK, B_S0_ADDCK_Q, v, error)) return false;
    dack.addck_d[0][0] = static_cast<std::uint16_t>(v);
    if (!bb_read_field(R_S0_ADDCK, B_S0_ADDCK_I, v, error)) return false;
    dack.addck_d[0][1] = static_cast<std::uint16_t>(v);

    if (!bb_clr(R_S1_RXDC2, B_S1_RXDC2_SEL, error)) return false;
    if (!bb_read_field(R_S1_ADDCK, B_S1_ADDCK_Q, v, error)) return false;
    dack.addck_d[1][0] = static_cast<std::uint16_t>(v);
    if (!bb_read_field(R_S1_ADDCK, B_S1_ADDCK_I, v, error)) return false;
    dack.addck_d[1][1] = static_cast<std::uint16_t>(v);
    return true;
  }

  // _addck_reload (:187-209)
  bool addck_reload(std::string& error) {
    const Rtw8852aRfkDackInfo& dack = stats.dack;
    if (!bb_write_field(R_S0_RXDC, B_S0_RXDC_I, dack.addck_d[0][0], error)) return false;
    if (!bb_write_field(R_S0_RXDC2, B_S0_RXDC2_Q2, (dack.addck_d[0][1] >> 6) & 0xFFFFu, error))
      return false;
    if (!bb_write_field(R_S0_RXDC, B_S0_RXDC_Q, (dack.addck_d[0][1] & 0x3Fu), error))
      return false;
    if (!bb_set(R_S0_RXDC2, B_S0_RXDC2_MEN, error)) return false;

    if (!bb_write_field(R_S1_RXDC, B_S1_RXDC_I, dack.addck_d[1][0], error)) return false;
    if (!bb_write_field(R_S1_RXDC2, B_S1_RXDC2_Q2, (dack.addck_d[1][1] >> 6) & 0xFFFFu, error))
      return false;
    if (!bb_write_field(R_S1_RXDC, B_S1_RXDC_Q, (dack.addck_d[1][1] & 0x3Fu), error))
      return false;
    if (!bb_set(R_S1_RXDC2, B_S1_RXDC2_EN, error)) return false;
    return true;
  }

  // _dack_backup_s0 (:211-246)
  bool dack_backup_s0(std::string& error) {
    Rtw8852aRfkDackInfo& dack = stats.dack;
    if (!bb_set(R_S0_DACKI, B_S0_DACKI_EN, error)) return false;
    if (!bb_set(R_S0_DACKQ, B_S0_DACKQ_EN, error)) return false;
    if (!bb_set(R_P0_NRBW, B_P0_NRBW_DBG, error)) return false;

    for (std::uint32_t i = 0; i < kDackMsbkNr; ++i) {
      std::uint32_t k = 0;
      if (!bb_write_field(R_S0_DACKI, B_S0_DACKI_AR, i, error)) return false;
      if (!bb_read_field(R_S0_DACKI7, B_S0_DACKI7_K, k, error)) return false;
      dack.msbk_d[0][0][i] = static_cast<std::uint8_t>(k);
      if (!bb_write_field(R_S0_DACKQ, B_S0_DACKQ_AR, i, error)) return false;
      if (!bb_read_field(R_S0_DACKQ7, B_S0_DACKQ7_K, k, error)) return false;
      dack.msbk_d[0][1][i] = static_cast<std::uint8_t>(k);
    }
    std::uint32_t k = 0;
    if (!bb_read_field(R_S0_DACKI2, B_S0_DACKI2_K, k, error)) return false;
    dack.biask_d[0][0] = static_cast<std::uint16_t>(k);
    if (!bb_read_field(R_S0_DACKQ2, B_S0_DACKQ2_K, k, error)) return false;
    dack.biask_d[0][1] = static_cast<std::uint16_t>(k);
    if (!bb_read_field(R_S0_DACKI8, B_S0_DACKI8_K, k, error)) return false;
    dack.dadck_d[0][0] = static_cast<std::uint8_t>(static_cast<std::uint8_t>(k) - 8);
    if (!bb_read_field(R_S0_DACKQ8, B_S0_DACKQ8_K, k, error)) return false;
    dack.dadck_d[0][1] = static_cast<std::uint8_t>(static_cast<std::uint8_t>(k) - 8);
    return true;
  }

  // _dack_backup_s1 (:248-282)
  bool dack_backup_s1(std::string& error) {
    Rtw8852aRfkDackInfo& dack = stats.dack;
    if (!bb_set(R_S1_DACKI, B_S1_DACKI_EN, error)) return false;
    if (!bb_set(R_S1_DACKQ, B_S1_DACKQ_EN, error)) return false;
    if (!bb_set(R_P1_DBGMOD, B_P1_DBGMOD_ON, error)) return false;

    for (std::uint32_t i = 0; i < kDackMsbkNr; ++i) {
      std::uint32_t k = 0;
      if (!bb_write_field(R_S1_DACKI, B_S1_DACKI_AR, i, error)) return false;
      if (!bb_read_field(R_S1_DACKI7, B_S1_DACKI_K, k, error)) return false;
      dack.msbk_d[1][0][i] = static_cast<std::uint8_t>(k);
      if (!bb_write_field(R_S1_DACKQ, B_S1_DACKQ_AR, i, error)) return false;
      if (!bb_read_field(R_S1_DACKQ7, B_S1_DACKQ7_K, k, error)) return false;
      dack.msbk_d[1][1][i] = static_cast<std::uint8_t>(k);
    }
    std::uint32_t k = 0;
    if (!bb_read_field(R_S1_DACKI2, B_S1_DACKI2_K, k, error)) return false;
    dack.biask_d[1][0] = static_cast<std::uint16_t>(k);
    if (!bb_read_field(R_S1_DACKQ2, B_S1_DACKQ2_K, k, error)) return false;
    dack.biask_d[1][1] = static_cast<std::uint16_t>(k);
    if (!bb_read_field(R_S1_DACKI8, B_S1_DACKI8_K, k, error)) return false;
    dack.dadck_d[1][0] = static_cast<std::uint8_t>(static_cast<std::uint8_t>(k) - 8);
    if (!bb_read_field(R_S1_DACKQ8, B_S1_DACKQ8_K, k, error)) return false;
    dack.dadck_d[1][1] = static_cast<std::uint8_t>(static_cast<std::uint8_t>(k) - 8);
    return true;
  }

  // _dack_reload_by_path (:284-342)
  bool dack_reload_by_path(std::uint8_t path, std::uint8_t index, std::string& error) {
    const Rtw8852aRfkDackInfo& dack = stats.dack;
    const std::uint32_t idx_offset = index == 0 ? 0u : 0x50u;
    const std::uint32_t path_offset = path == kPathA ? 0u : 0x2000u;
    const std::uint32_t tmp_offset = idx_offset + path_offset;

    // msbk_d: 15/14/13/12 -> 0x5e14, then 11..8 -> 0x5e18, 7..4 -> 0x5e1c,
    // 3..0 -> 0x5e20; one byte per msbk entry.
    for (std::uint32_t group = 0; group < 4; ++group) {
      std::uint32_t tmp = 0;
      // (i + 12), (i + 8), (i + 4), (i + 0) for i = 0..3
      for (std::uint32_t i = 0; i < kDackMsbkNr / 4; ++i) {
        tmp |= static_cast<std::uint32_t>(dack.msbk_d[path][index][i + (3 - group) * 4])
               << (i * 8);
      }
      const std::uint32_t tmp_reg = 0x5E14u + group * 4u + tmp_offset;
      if (!bb_write(tmp_reg, tmp, error)) return false;
      // rtw89_debug("[DACK]0x%x=0x%x", tmp_reg, read32_mask(tmp_reg, MASKDWORD))
      std::uint32_t readback = 0;
      if (!bb_read_field(tmp_reg, kMaskDword, readback, error)) return false;
      log_msg("[DACK]" + hex32(tmp_reg).substr(2) + "=" + hex32(readback));
    }
    // dadak_d/biask_d: (biask << 22) | (dadck << 14) at 0x5e24.
    const std::uint32_t tmp = (static_cast<std::uint32_t>(dack.biask_d[path][index]) << 22) |
                              (static_cast<std::uint32_t>(dack.dadck_d[path][index]) << 14);
    return bb_write(0x5E24u + tmp_offset, tmp, error);
  }

  // _dack_reload (:344-352)
  bool dack_reload(std::uint8_t path, std::string& error) {
    for (std::uint8_t i = 0; i < 2; ++i) {
      if (!dack_reload_by_path(path, i, error)) return false;
    }
    return parse_table_cond(path == kPathA, kT_rtw8852a_rfk_dack_reload_defs_a,
                            kT_rtw8852a_rfk_dack_reload_defs_b, error);
  }

  // _check_addc (:355-380)
  bool check_addc(std::uint8_t path, std::string& error) {
    if (!parse_table_cond(path == kPathA, kT_rtw8852a_rfk_check_addc_defs_a,
                          kT_rtw8852a_rfk_check_addc_defs_b, error))
      return false;
    std::int32_t dc_re = 0, dc_im = 0;
    for (std::size_t i = 0; i < kAddcTavg; ++i) {
      std::uint32_t tmp = 0;
      if (!bb_read_field(R_DBG32_D, kMaskDword, tmp, error)) return false;
      dc_re += field_get_signed(0xFFF000u, tmp);
      dc_im += field_get_signed(0x000FFFu, tmp);
    }
    dc_re /= static_cast<std::int32_t>(kAddcTavg);
    dc_im /= static_cast<std::int32_t>(kAddcTavg);
    char buf[128]{};
    std::snprintf(buf, sizeof(buf), "[DACK]S%u,dc_re = 0x%x,dc_im =0x%x",
                  static_cast<unsigned>(path), static_cast<unsigned>(dc_re),
                  static_cast<unsigned>(dc_im));
    log_msg(buf);
    return true;
  }

  // _addck (:382-419)
  bool addck(std::string& error) {
    bool timed_out = false;
    // S0
    if (!parse_table(kT_rtw8852a_rfk_addck_reset_defs_a, error)) return false;
    log_msg("[DACK]before S0 ADDCK");
    if (!check_addc(kPathA, error)) return false;
    if (!parse_table(kT_rtw8852a_rfk_addck_trigger_defs_a, error)) return false;
    // read_poll_timeout_atomic(rtw89_phy_read32_mask, val, val, 1, 10000, false,
    //                          rtwdev, 0x1e00, BIT(0))
    if (!poll_bb_field(0x1E00u, 0x1u, 1, kAddckPollTimeoutUs, timed_out, error)) return false;
    if (timed_out) {
      stats.dack.addck_timeout[0] = true;
      note_timeout("[DACK]S0 ADDCK timeout: BB 0x1e00 BIT(0) not set within " +
                   std::to_string(kAddckPollTimeoutUs) + " us");
    }
    log_msg("[DACK]ADDCK ret = " + std::to_string(timed_out ? kETimedOut : 0));
    log_msg("[DACK]after S0 ADDCK");
    if (!check_addc(kPathA, error)) return false;
    if (!parse_table(kT_rtw8852a_rfk_addck_restore_defs_a, error)) return false;

    // S1
    if (!parse_table(kT_rtw8852a_rfk_addck_reset_defs_b, error)) return false;
    log_msg("[DACK]before S1 ADDCK");
    if (!check_addc(kPathB, error)) return false;
    if (!parse_table(kT_rtw8852a_rfk_addck_trigger_defs_b, error)) return false;
    if (!poll_bb_field(0x3E00u, 0x1u, 1, kAddckPollTimeoutUs, timed_out, error)) return false;
    if (timed_out) {
      stats.dack.addck_timeout[1] = true;
      note_timeout("[DACK]S1 ADDCK timeout: BB 0x3e00 BIT(0) not set within " +
                   std::to_string(kAddckPollTimeoutUs) + " us");
    }
    log_msg("[DACK]ADDCK ret = " + std::to_string(timed_out ? kETimedOut : 0));
    log_msg("[DACK]after S1 ADDCK");
    if (!check_addc(kPathB, error)) return false;
    if (!parse_table(kT_rtw8852a_rfk_addck_restore_defs_b, error)) return false;
    return true;
  }

  // _check_dadc (:421-434)
  bool check_dadc(std::uint8_t path, std::string& error) {
    if (!parse_table_cond(path == kPathA, kT_rtw8852a_rfk_check_dadc_defs_f_a,
                          kT_rtw8852a_rfk_check_dadc_defs_f_b, error))
      return false;
    if (!check_addc(path, error)) return false;
    return parse_table_cond(path == kPathA, kT_rtw8852a_rfk_check_dadc_defs_r_a,
                            kT_rtw8852a_rfk_check_dadc_defs_r_b, error);
  }

  // _dack_s0 (:436-482)
  bool dack_s0(std::string& error) {
    if (!parse_table(kT_rtw8852a_rfk_dack_defs_f_a, error)) return false;
    bool t1 = false, t2 = false;
    // read_poll_timeout_atomic(rtw89_phy_read32_mask, val, val, 1, 10000,
    //                          false, rtwdev, 0x5e28, BIT(15)) | ... 0x5e78 BIT(15)
    if (!poll_bb_field(0x5E28u, 0x8000u, 1, kDackPollTimeoutUs, t1, error)) return false;
    if (!poll_bb_field(0x5E78u, 0x8000u, 1, kDackPollTimeoutUs, t2, error)) return false;
    if (t1 || t2) {
      stats.dack.msbk_timeout[0] = true;
      note_timeout(std::string("[DACK]S0 MSBK timeout: BB 0x5e28 BIT(15) ") +
                   (t1 ? "timeout" : "ok") + ", BB 0x5e78 BIT(15) " +
                   (t2 ? "timeout" : "ok") + " (" + std::to_string(kDackPollTimeoutUs) +
                   " us each)");
    }
    log_msg("[DACK]DACK ret = " + std::to_string((t1 || t2) ? kETimedOut : 0));

    if (!parse_table(kT_rtw8852a_rfk_dack_defs_m_a, error)) return false;
    t1 = t2 = false;
    // ... 0x5e48 BIT(17) | ... 0x5e98 BIT(17)
    if (!poll_bb_field(0x5E48u, 0x20000u, 1, kDackPollTimeoutUs, t1, error)) return false;
    if (!poll_bb_field(0x5E98u, 0x20000u, 1, kDackPollTimeoutUs, t2, error)) return false;
    if (t1 || t2) {
      stats.dack.dadck_timeout[0] = true;
      note_timeout(std::string("[DACK]S0 DADACK timeout: BB 0x5e48 BIT(17) ") +
                   (t1 ? "timeout" : "ok") + ", BB 0x5e98 BIT(17) " +
                   (t2 ? "timeout" : "ok") + " (" + std::to_string(kDackPollTimeoutUs) +
                   " us each)");
    }
    log_msg("[DACK]DACK ret = " + std::to_string((t1 || t2) ? kETimedOut : 0));

    if (!parse_table(kT_rtw8852a_rfk_dack_defs_r_a, error)) return false;
    log_msg("[DACK]after S0 DADCK");
    if (!check_dadc(kPathA, error)) return false;
    if (!dack_backup_s0(error)) return false;
    if (!dack_reload(kPathA, error)) return false;
    return bb_clr(R_P0_NRBW, B_P0_NRBW_DBG, error);
  }

  // _dack_s1 (:484-530)
  bool dack_s1(std::string& error) {
    if (!parse_table(kT_rtw8852a_rfk_dack_defs_f_b, error)) return false;
    bool t1 = false, t2 = false;
    // ... 0x7e28 BIT(15) | ... 0x7e78 BIT(15)
    if (!poll_bb_field(0x7E28u, 0x8000u, 1, kDackPollTimeoutUs, t1, error)) return false;
    if (!poll_bb_field(0x7E78u, 0x8000u, 1, kDackPollTimeoutUs, t2, error)) return false;
    if (t1 || t2) {
      stats.dack.msbk_timeout[1] = true;
      note_timeout(std::string("[DACK]S1 MSBK timeout: BB 0x7e28 BIT(15) ") +
                   (t1 ? "timeout" : "ok") + ", BB 0x7e78 BIT(15) " +
                   (t2 ? "timeout" : "ok") + " (" + std::to_string(kDackPollTimeoutUs) +
                   " us each)");
    }
    log_msg("[DACK]DACK ret = " + std::to_string((t1 || t2) ? kETimedOut : 0));

    if (!parse_table(kT_rtw8852a_rfk_dack_defs_m_b, error)) return false;
    t1 = t2 = false;
    // ... 0x7e48 BIT(17) | ... 0x7e98 BIT(17)
    if (!poll_bb_field(0x7E48u, 0x20000u, 1, kDackPollTimeoutUs, t1, error)) return false;
    if (!poll_bb_field(0x7E98u, 0x20000u, 1, kDackPollTimeoutUs, t2, error)) return false;
    if (t1 || t2) {
      stats.dack.dadck_timeout[1] = true;
      note_timeout(std::string("[DACK]S1 DADACK timeout: BB 0x7e48 BIT(17) ") +
                   (t1 ? "timeout" : "ok") + ", BB 0x7e98 BIT(17) " +
                   (t2 ? "timeout" : "ok") + " (" + std::to_string(kDackPollTimeoutUs) +
                   " us each)");
    }
    log_msg("[DACK]DACK ret = " + std::to_string((t1 || t2) ? kETimedOut : 0));

    if (!parse_table(kT_rtw8852a_rfk_dack_defs_r_b, error)) return false;
    log_msg("[DACK]after S1 DADCK");
    if (!check_dadc(kPathB, error)) return false;
    if (!dack_backup_s1(error)) return false;
    if (!dack_reload(kPathB, error)) return false;
    return bb_clr(R_P1_DBGMOD, B_P1_DBGMOD_ON, error);
  }

  // _dack (:532-536): S0 then S1.
  bool dack(std::string& error) {
    if (!dack_s0(error)) return false;
    return dack_s1(error);
  }

  // _dack_dump (:110-162): upstream rtw89_debug output, condensed to one line
  // per path (addck/dadck/biask + the 16 msbk bytes for I and Q).
  void dack_dump() const {
    const Rtw8852aRfkDackInfo& dack = stats.dack;
    for (std::uint8_t path = 0; path < 2; ++path) {
      auto hexbytes = [&](const std::uint8_t* p) {
        std::string s;
        char b[4]{};
        for (std::size_t i = 0; i < kDackMsbkNr; ++i) {
          std::snprintf(b, sizeof(b), "%02x", static_cast<unsigned>(p[i]));
          s += b;
        }
        return s;
      };
      char buf[96]{};
      std::snprintf(buf, sizeof(buf), "[DACK]S%u ADC_DCK ic=0x%x qc=0x%x DAC_DCK ic=0x%x qc=0x%x",
                    static_cast<unsigned>(path), static_cast<unsigned>(dack.addck_d[path][0]),
                    static_cast<unsigned>(dack.addck_d[path][1]),
                    static_cast<unsigned>(dack.dadck_d[path][0]),
                    static_cast<unsigned>(dack.dadck_d[path][1]));
      std::string line = buf;
      std::snprintf(buf, sizeof(buf), " biask ic=0x%x qc=0x%x",
                    static_cast<unsigned>(dack.biask_d[path][0]),
                    static_cast<unsigned>(dack.biask_d[path][1]));
      line += buf;
      line += " MSBK ic=" + hexbytes(dack.msbk_d[path][0]) + " qc=" +
              hexbytes(dack.msbk_d[path][1]);
      log_msg(line);
    }
  }

  // _dac_cal (:490-548)
  bool dac_cal(std::string& error) {
    Rtw8852aRfkDackInfo& dack = stats.dack;
    dack.dack_done = false;
    log_msg("[DACK]DACK b");
    log_msg("[DACK]DACK start!!!");
    // rf0_0 = read_rf(A, RR_MOD, RFREG_MASK); rf1_0 = read_rf(B, RR_MOD, ...)
    std::uint32_t rf0_0 = 0, rf1_0 = 0;
    if (!rf_read(kPathA, RR_MOD, kRfRegMask, rf0_0, error)) return false;
    if (!rf_read(kPathB, RR_MOD, kRfRegMask, rf1_0, error)) return false;
    if (!afe_init(error)) return false;
    if (!rf_write(kPathA, RR_RSV1, RR_RSV1_RST, 0x0, error)) return false;
    if (!rf_write(kPathB, RR_RSV1, RR_RSV1_RST, 0x0, error)) return false;
    if (!rf_write(kPathA, RR_MOD, kRfRegMask, 0x30001u, error)) return false;
    if (!rf_write(kPathB, RR_MOD, kRfRegMask, 0x30001u, error)) return false;
    // NO-OP: rtw89_btc_ntfy_wl_rfk(phy0, RF_AB, BTC_WRFKT_DACK, BTC_WRFK_ONESHOT_START)
    if (!addck(error)) return false;
    // NO-OP: rtw89_btc_ntfy_wl_rfk(..., BTC_WRFKT_DACK, BTC_WRFK_ONESHOT_STOP)
    if (!addck_backup(error)) return false;
    if (!addck_reload(error)) return false;
    if (!rf_write(kPathA, RR_MOD, kRfRegMask, 0x40001u, error)) return false;
    if (!rf_write(kPathB, RR_MOD, kRfRegMask, 0x40001u, error)) return false;
    if (!rf_write(kPathA, RR_MODOPT, kRfRegMask, 0x0u, error)) return false;
    if (!rf_write(kPathB, RR_MODOPT, kRfRegMask, 0x0u, error)) return false;
    // NO-OP: rtw89_btc_ntfy_wl_rfk(..., BTC_WRFKT_DACK, BTC_WRFK_ONESHOT_START)
    if (!this->dack(error)) return false;
    // NO-OP: rtw89_btc_ntfy_wl_rfk(..., BTC_WRFKT_DACK, BTC_WRFK_ONESHOT_STOP)
    dack_dump();
    dack.dack_done = true;
    if (!rf_write(kPathA, RR_MOD, kRfRegMask, rf0_0, error)) return false;
    if (!rf_write(kPathB, RR_MOD, kRfRegMask, rf1_0, error)) return false;
    if (!rf_write(kPathA, RR_RSV1, RR_RSV1_RST, 0x1, error)) return false;
    if (!rf_write(kPathB, RR_RSV1, RR_RSV1_RST, 0x1, error)) return false;
    ++dack.dack_cnt;
    log_msg("[DACK]DACK finish!!!");
    return true;
  }

  // =======================================================================
  // RX DCK: _wait_rx_mode (:83-101), _set_rx_dck (:1674-1722), _rx_dck
  // (:1723-1778), rtw8852a_rx_dck (:3655-3675)
  // =======================================================================
  // _wait_rx_mode(rtwdev, _kpath(rtwdev, phy_idx)): for each path in kpath,
  // read_poll_timeout_atomic(rtw89_read_rf, rf_mode, rf_mode != 2, 2, 5000,
  //                          false, rtwdev, path, 0x00, RR_MOD_MASK)
  bool wait_rx_mode(std::uint8_t kpath, std::string& error) {
    for (std::uint8_t path = 0; path < kRfPathMax; ++path) {
      if (!(kpath & (1u << path))) continue;
      bool timed_out = false;
      if (!poll_loop(
              2, kWaitRxPollTimeoutUs,
              [&](std::uint32_t& value) {
                return rf_read(path, 0x00, RR_MOD_MASK, value, error);
              },
              [](std::uint32_t rf_mode) { return rf_mode != 2; }, timed_out, error))
        return false;
      if (timed_out) {
        ++stats.rx_dck_wait_rx_timeouts;
        note_timeout("[RFK] Wait S" + std::to_string(path) +
                     " to Rx mode timeout: RF 0x00 MOD stayed 2 for " +
                     std::to_string(kWaitRxPollTimeoutUs) + " us");
      }
      log_msg("[RFK] Wait S" + std::to_string(path) + " to Rx mode!! (ret = " +
              std::to_string(timed_out ? kETimedOut : 0) + ")");
    }
    return true;
  }

  // _set_rx_dck (:1674-1722)
  bool set_rx_dck(std::uint8_t path, bool is_afe, std::string& error) {
    log_msg("[RX_DCK] ==== S" + std::to_string(path) + " RX DCK (by " +
            (is_afe ? "AFE" : "RFC") + ")====");
    const std::uint32_t path_off = static_cast<std::uint32_t>(path) << 13;
    std::uint32_t ori_val = 0;
    // ori_val = rtw89_phy_read32_mask(rtwdev, R_P0_RXCK + (path << 13), MASKDWORD)
    if (!bb_read_field(R_P0_RXCK + path_off, kMaskDword, ori_val, error)) return false;

    if (is_afe) {
      if (!bb_set(R_P0_NRBW + path_off, B_P0_NRBW_DBG, error)) return false;
      if (!bb_set(R_P0_RXCK + path_off, B_P0_RXCK_ON, error)) return false;
      if (!bb_write_field(R_P0_RXCK + path_off, B_P0_RXCK_VAL, 0x3, error)) return false;
      if (!bb_set(R_S0_RXDC2 + path_off, B_S0_RXDC2_MEN, error)) return false;
      if (!bb_write_field(R_S0_RXDC2 + path_off, B_S0_RXDC2_AVG, 0x3, error)) return false;
      if (!bb_write_field(R_ANAPAR_PW15, B_ANAPAR_PW15_H, 0x3, error)) return false;
      if (!bb_clr(R_ANAPAR, B_ANAPAR_ADCCLK, error)) return false;
      if (!bb_clr(R_ANAPAR, B_ANAPAR_FLTRST, error)) return false;
      if (!bb_set(R_ANAPAR, B_ANAPAR_FLTRST, error)) return false;
      if (!bb_write_field(R_ANAPAR, B_ANAPAR_CRXBB, 0x1, error)) return false;
    }

    if (!rf_write(path, RR_DCK2, RR_DCK2_CYCLE, 0x3f, error)) return false;
    if (!rf_write(path, RR_DCK1, RR_DCK1_SEL, is_afe ? 0x1u : 0x0u, error)) return false;

    // NO-OP: rtw89_btc_ntfy_wl_rfk(phy_map, BTC_WRFKT_RXDCK, BTC_WRFK_ONESHOT_START)
    if (!rf_write(path, RR_DCK, RR_DCK_LV, 0x0, error)) return false;
    if (!rf_write(path, RR_DCK, RR_DCK_LV, 0x1, error)) return false;

    delay_us(600); // fsleep(600): 600 microseconds

    // NO-OP: rtw89_btc_ntfy_wl_rfk(phy_map, BTC_WRFKT_RXDCK, BTC_WRFK_ONESHOT_STOP)
    if (!rf_write(path, RR_DCK, RR_DCK_LV, 0x0, error)) return false;

    if (is_afe) {
      if (!bb_clr(R_P0_NRBW + path_off, B_P0_NRBW_DBG, error)) return false;
      // write32_mask(R_P0_RXCK + (path << 13), MASKDWORD, ori_val)
      if (!bb_write_field(R_P0_RXCK + path_off, kMaskDword, ori_val, error)) return false;
    }
    return true;
  }

  // _rx_dck (:1723-1778)
  bool rx_dck_core(bool is_afe, std::string& error) {
    log_msg("[RX_DCK] ****** RXDCK Start (Ver: 0xe) ******");
    const std::uint8_t kpath = kRfAb; // _kpath(phy0) with dbcc_en=false
    for (std::uint8_t path = 0; path < kRfPathMax; ++path) {
      if (!(kpath & (1u << path))) continue;
      std::uint32_t rf_reg5 = 0;
      if (!rf_read(path, RR_RSV1, kRfRegMask, rf_reg5, error)) return false;
      std::uint32_t dck_tune_raw = 0;
      // dck_tune = (u8)rtw89_read_rf(rtwdev, path, RR_DCK, RR_DCK_FINE)
      if (!rf_read(path, RR_DCK, RR_DCK_FINE, dck_tune_raw, error)) return false;
      const std::uint32_t dck_tune = dck_tune_raw & 0x1u;

      const std::uint32_t addr = 0x5818u + (static_cast<std::uint32_t>(path) << 13);
      if (is_tssi_mode[path]) {
        // TSSI pause: rtw89_phy_write32_set(rtwdev, addr, BIT(30))
        if (!bb_set(addr, 0x40000000u, error)) return false;
      }

      if (!rf_write(path, RR_RSV1, RR_RSV1_RST, 0x0, error)) return false;
      if (!rf_write(path, RR_DCK, RR_DCK_FINE, 0x0, error)) return false;
      if (!rf_write(path, RR_MOD, RR_MOD_MASK, RR_MOD_V_RX, error)) return false;
      if (!set_rx_dck(path, is_afe, error)) return false;
      if (!rf_write(path, RR_DCK, RR_DCK_FINE, dck_tune, error)) return false;
      if (!rf_write(path, RR_RSV1, kRfRegMask, rf_reg5, error)) return false;

      if (is_tssi_mode[path]) {
        // TSSI resume: rtw89_phy_write32_clr(rtwdev, addr, BIT(30))
        if (!bb_clr(addr, 0x40000000u, error)) return false;
      }
    }
    log_msg("[RX_DCK] RXDCK finish!!! (is_afe=" + std::string(is_afe ? "true" : "false") + ")");
    return true;
  }

  // rtw8852a_rx_dck (rtw8852a_rfk.c:3655-3675)
  bool rx_dck(bool is_afe, std::string& error) {
    ++stats.rx_dck_runs;
    // NO-OP: rtw89_btc_ntfy_wl_rfk(phy_map, BTC_WRFKT_RXDCK, BTC_WRFK_START)
    // NO-OP: rtw89_chip_stop_sch_tx(phy0, &tx_en, RTW89_SCH_TX_SEL_ALL)
    //        (no scheduler/TX queue in this codebase; the caller must not have
    //        a TX exchange in flight while calibrating)
    if (!wait_rx_mode(kRfAb, error)) return false;
    if (!rx_dck_core(is_afe, error)) return false;
    // NO-OP: rtw89_chip_resume_sch_tx(phy0, tx_en)
    // NO-OP: rtw89_btc_ntfy_wl_rfk(phy_map, BTC_WRFKT_RXDCK, BTC_WRFK_STOP)
    return true;
  }

  // =======================================================================
  // IQK: rtw8852a_iqk (rtw8852a_rfk.c:3641-3653) -> _wait_rx_mode, _iqk_init,
  // _iqk -> _doiqk(force, phy0, path, chanctx0) for RF_PATH_A then RF_PATH_B
  // (rtw8852a_rfk.c:552-1672).  Single-PHY 8852A (dbcc_en=false): the
  // non-dbcc register tables and the *_dbcc0 debug readers (iqk_xym_en /
  // iqk_fft_en / iqk_sram_en / iqk_cfir_en are all false in normal operation)
  // are not needed and are omitted.
  // =======================================================================

  // _iqk_txclk_setting (:1282-1285)
  void iqk_txclk_setting(std::uint8_t path) {
    wm32(R_CFIR_SYS + (static_cast<std::uint32_t>(path) << 8), kMaskDword, 0xCE000A08u);
  }

  // _iqk_txk_setting (:1230-1280)
  void iqk_txk_setting(std::uint8_t path) {
    const std::uint32_t p8 = static_cast<std::uint32_t>(path) << 8;
    ws32(R_P0_NRBW + (static_cast<std::uint32_t>(path) << 13), B_P0_NRBW_DBG);
    wm32(R_ANAPAR_PW15, B_ANAPAR_PW15, 0x1F);
    delay_us(1);
    wm32(R_ANAPAR_PW15, B_ANAPAR_PW15, 0x13);
    wm32(R_ANAPAR, B_ANAPAR_15, 0x0001);
    delay_us(1);
    wm32(R_ANAPAR, B_ANAPAR_15, 0x0041);
    delay_us(1);
    wm32(R_ADC_FIFO, B_ADC_FIFO_RXK, 0x0303);
    wm32(R_ADC_FIFO, B_ADC_FIFO_RXK, 0x0000);
    if (cur_band == 0) { // RTW89_BAND_2G
      rfw(path, RR_XALNA2, RR_XALNA2_SW, 0x00);
      rfw(path, RR_RCKD, RR_RCKD_POW, 0x3F);
      rfw(path, RR_TXG1, RR_TXG1_ATT2, 0x0);
      rfw(path, RR_TXG1, RR_TXG1_ATT1, 0x1);
      rfw(path, RR_TXG2, RR_TXG2_ATT0, 0x1);
      rfw(path, RR_TXGA, RR_TXGA_LOK_EN, 0x0);
      rfw(path, RR_LUTWE, RR_LUTWE_LOK, 0x1);
      rfw(path, RR_LUTDBG, RR_LUTDBG_LOK, 0x0);
      rfw(path, RR_LUTWA, RR_LUTWA_MASK, 0x000);
      rfw(path, RR_RSV2, kRfRegMask, 0x80200);
      rfw(path, RR_DTXLOK, kRfRegMask, 0x80200);
      rfw(path, RR_MOD, kRfRegMask, 0x403E0u | stats.iqk.syn1to2);
      delay_us(1);
    } else if (cur_band == 1) { // RTW89_BAND_5G
      rfw(path, RR_XGLNA2, RR_XGLNA2_SW, 0x00);
      rfw(path, RR_RCKD, RR_RCKD_POW, 0x3F);
      rfw(path, RR_BIASA, RR_BIASA_A, 0x7);
      rfw(path, RR_TXGA, RR_TXGA_LOK_EN, 0x0);
      rfw(path, RR_LUTWE, RR_LUTWE_LOK, 0x1);
      rfw(path, RR_LUTDBG, RR_LUTDBG_LOK, 0x0);
      rfw(path, RR_LUTWA, RR_LUTWA_MASK, 0x100);
      rfw(path, RR_RSV2, kRfRegMask, 0x80200);
      rfw(path, RR_DTXLOK, kRfRegMask, 0x80200);
      rfw(path, RR_LUTWD0, kRfRegMask, 0x1);
      rfw(path, RR_LUTWD0, kRfRegMask, 0x0);
      rfw(path, RR_MOD, kRfRegMask, 0x403E0u | stats.iqk.syn1to2);
      delay_us(1);
    }
    (void)p8;
  }

  // _lok_res_table (:1153-1165)
  void lok_res_table(std::uint8_t path, std::uint8_t ibias) {
    rfw(path, RR_LUTWE, kRfRegMask, 0x2);
    if (cur_band == 0)
      rfw(path, RR_LUTWA, kRfRegMask, 0x0);
    else
      rfw(path, RR_LUTWA, kRfRegMask, 0x1);
    rfw(path, RR_LUTWD0, kRfRegMask, ibias);
    rfw(path, RR_LUTWE, kRfRegMask, 0x0);
  }

  // _lok_finetune_check (:1167-1185): FIELD_GET(RR_TXMO_COI/COQ, tmp)
  bool lok_finetune_check(std::uint8_t path) {
    std::uint32_t tmp = 0;
    rfrf(path, RR_TXMO, tmp);
    const std::uint32_t core_i = (tmp & RR_TXMO_COI) >> std::countr_zero(RR_TXMO_COI);
    const std::uint32_t core_q = (tmp & RR_TXMO_COQ) >> std::countr_zero(RR_TXMO_COQ);
    const bool is_fail = core_i < 0x2 || core_i > 0x1D || core_q < 0x2 || core_q > 0x1D;
    log_msg("[IQK][FineLOK] S" + std::to_string(path) + " TXMO=" + hex20(tmp) +
            " core_i=" + std::to_string(core_i) + " core_q=" + std::to_string(core_q) +
            (is_fail ? " [out of range]" : " [ok]"));
    return is_fail;
  }

  // _iqk_check_cal (:783-800).  Upstream always returns false (the return value
  // only means "calibration sequence could not be issued"); the poll result is
  // logged.  Timeout widened from 8200 us for user-mode IOCTL latency.
  bool iqk_check_cal(std::uint8_t path, std::uint8_t ktype, std::string& error) {
    bool timed_out = false;
    if (!poll_bb_field_eq(0xBFF8u, kMaskByte0, 0x55u, 1, kIqkPollTimeoutUs, timed_out, error))
      return false;
    if (timed_out) {
      note_timeout("[IQK] S" + std::to_string(path) + " IQK timeout: BB 0xbff8 byte0 != 0x55 within " +
                   std::to_string(kIqkPollTimeoutUs) + " us (ktype=" + std::to_string(ktype) + ")");
    }
    wc32(R_NCTL_N1, kMaskByte0);
    std::uint32_t tmp = 0;
    rdm32(R_NCTL_RPT, kMaskDword, tmp);
    log_msg("[IQK]S" + std::to_string(path) + ", ret=" + std::to_string(timed_out ? kETimedOut : 0) +
            ", type=" + std::to_string(ktype) + ", 0x8008(NCTL_RPT)=" + hex32(tmp));
    return false;
  }

  // _iqk_one_shot (:802-890).  iqk_xym_en/fft_en/sram_en/cfir_en are false for
  // this port (normal bring-up), so the *_dbcc0 debug dump helpers are omitted.
  bool iqk_one_shot(std::uint8_t path, std::uint8_t ktype, std::string& error) {
    const std::uint32_t addr_rfc_ctl = path == kPathA ? 0x5864u : 0x7864u;
    std::uint32_t iqk_cmd = 0;
    switch (ktype) {
      case kIqkIdTxagc:
        iqk_cmd = 0x008u | (1u << (4 + path)) | (static_cast<std::uint32_t>(path) << 1);
        break;
      case kIqkIdFlokCoarse:
        ws32(addr_rfc_ctl, 0x20000000u);
        wm32(R_IQK_DIF4, B_IQK_DIF4_TXT, 0x009);
        iqk_cmd = 0x108u | (1u << (4 + path));
        break;
      case kIqkIdFlokFine:
        ws32(addr_rfc_ctl, 0x20000000u);
        wm32(R_IQK_DIF4, B_IQK_DIF4_TXT, 0x009);
        iqk_cmd = 0x208u | (1u << (4 + path));
        break;
      case kIqkIdTxk:
        wc32(addr_rfc_ctl, 0x20000000u);
        wm32(R_IQK_DIF4, B_IQK_DIF4_TXT, 0x025);
        iqk_cmd = 0x008u | (1u << (path + 4)) |
                  (((0x8u + stats.iqk.iqk_bw[path]) & 0xFu) << 8);
        break;
      case kIqkIdRxagc:
        iqk_cmd = 0x508u | (1u << (4 + path)) | (static_cast<std::uint32_t>(path) << 1);
        break;
      case kIqkIdRxk:
        ws32(addr_rfc_ctl, 0x20000000u);
        wm32(R_IQK_DIF4, B_IQK_DIF4_RXT, 0x011);
        iqk_cmd = 0x008u | (1u << (path + 4)) |
                  (((0xBu + stats.iqk.iqk_bw[path]) & 0xFu) << 8);
        break;
      case kIqkIdNbtxk:
        wc32(addr_rfc_ctl, 0x20000000u);
        wm32(R_IQK_DIF4, B_IQK_DIF4_TXT, 0x025);
        iqk_cmd = 0x308u | (1u << (4 + path));
        break;
      case kIqkIdNbrxk:
        ws32(addr_rfc_ctl, 0x20000000u);
        wm32(R_IQK_DIF4, B_IQK_DIF4_RXT, 0x011);
        iqk_cmd = 0x608u | (1u << (4 + path));
        break;
      default:
        return false;
    }
    wm32(R_NCTL_CFG, kMaskDword, iqk_cmd + 1);
    ws32(R_DPK_CTL, B_DPK_CTL_EN);
    delay_us(1);
    const bool fail = iqk_check_cal(path, ktype, error);
    wc32(addr_rfc_ctl, 0x20000000u);
    return fail;
  }

  // _rxk_group_sel (:892-955)
  bool iqk_rxk_group_sel(std::uint8_t path, std::string& error) {
    static constexpr std::uint32_t rxgn_a[4] = {0x18C, 0x1A0, 0x28C, 0x2A0};
    static constexpr std::uint32_t attc2_a[4] = {0x0, 0x0, 0x07, 0x30};
    static constexpr std::uint32_t attc1_a[4] = {0x7, 0x5, 0x1, 0x1};
    static constexpr std::uint32_t rxgn_g[4] = {0x1CC, 0x1E0, 0x2CC, 0x2E0};
    static constexpr std::uint32_t attc2_g[4] = {0x0, 0x15, 0x3, 0x1A};
    static constexpr std::uint32_t attc1_g[4] = {0x1, 0x0, 0x1, 0x0};
    const std::uint32_t p8 = static_cast<std::uint32_t>(path) << 8;
    bool fail = false;
    for (std::uint32_t gp = 0; gp < 4; ++gp) {
      if (cur_band == 0) {
        rfw(path, RR_MOD, RR_MOD_M_RXG, rxgn_g[gp]);
        rfw(path, RR_RXBB, RR_RXBB_C2G, attc2_g[gp]);
        rfw(path, RR_RXBB, RR_RXBB_C1G, attc1_g[gp]);
      } else if (cur_band == 1) {
        rfw(path, RR_MOD, RR_MOD_M_RXG, rxgn_a[gp]);
        rfw(path, RR_RXA2, RR_RXA2_C2, attc2_a[gp]);
        rfw(path, RR_RXA2, RR_RXA2_C1, attc1_a[gp]);
      }
      ws32(R_IQK_CFG, B_IQK_CFG_SET);
      std::uint32_t rf0 = 0;
      rfrf(path, RR_MOD, rf0);
      wm32(R_IQK_DIF2, B_IQK_DIF2_RXPI, rf0 | stats.iqk.syn1to2);
      wm32(R_IQK_COM, kMaskDword, 0x40010100u);
      wc32(R_IQK_RES + p8, B_IQK_RES_RXCFIR);
      ws32(R_CFIR_LUT + p8, B_CFIR_LUT_SEL);
      wc32(R_CFIR_LUT + p8, B_CFIR_LUT_G3);
      wm32(R_CFIR_LUT + p8, B_CFIR_LUT_GP, gp);
      wm32(R_IOQ_IQK_DPK, B_IOQ_IQK_DPK_EN, 0x1);
      wc32(R_NCTL_N1, B_NCTL_N1_CIP);
      fail = iqk_one_shot(path, kIqkIdRxk, error);
      wm32(R_IQKINF, 1u << (16 + gp + path * 4), fail ? 1u : 0u);
    }
    if (cur_band == 0) {
      rfw(path, RR_RXK, RR_RXK_SEL2G, 0x0);
      rfw(path, RR_RXKPLL, RR_RXKPLL_POW, 0x0);
    } else if (cur_band == 1) {
      rfw(path, RR_RXK, RR_RXK_SEL5G, 0x0);
      rfw(path, RR_RXKPLL, RR_RXKPLL_POW, 0x0);
      rfw(path, RR_WLSEL, RR_WLSEL_AG, 0x0);
    }
    stats.iqk.nb_rxcfir[path] = 0x40000000u;
    wm32(R_IQK_RES + p8, B_IQK_RES_RXCFIR, 0x5);
    stats.iqk.is_wb_rxiqk[path] = true;
    return false;
  }

  // _iqk_nbrxk (:957-1020)
  bool iqk_nbrxk(std::uint8_t path, std::string& error) {
    const std::uint32_t p8 = static_cast<std::uint32_t>(path) << 8;
    if (cur_band == 0) {
      rfw(path, RR_MOD, RR_MOD_M_RXG, 0x1E0);
      rfw(path, RR_RXBB, RR_RXBB_C2G, 0x15);
      rfw(path, RR_RXBB, RR_RXBB_C1G, 0x0);
    } else if (cur_band == 1) {
      rfw(path, RR_MOD, RR_MOD_M_RXG, 0x1A0);
      rfw(path, RR_RXA2, RR_RXA2_C2, 0x00);
      rfw(path, RR_RXA2, RR_RXA2_C1, 0x5);
    }
    ws32(R_IQK_CFG, B_IQK_CFG_SET);
    std::uint32_t rf0 = 0;
    rfrf(path, RR_MOD, rf0);
    wm32(R_IQK_DIF2, B_IQK_DIF2_RXPI, rf0 | stats.iqk.syn1to2);
    wm32(R_IQK_COM, kMaskDword, 0x40010100u);
    wc32(R_IQK_RES + p8, B_IQK_RES_RXCFIR);
    ws32(R_CFIR_LUT + p8, B_CFIR_LUT_SEL);
    wc32(R_CFIR_LUT + p8, B_CFIR_LUT_G3);
    wm32(R_CFIR_LUT + p8, B_CFIR_LUT_GP, 0u);
    ws32(R_IOQ_IQK_DPK, B_IOQ_IQK_DPK_EN);
    wc32(R_NCTL_N1, B_NCTL_N1_CIP);
    const bool fail = iqk_one_shot(path, kIqkIdNbrxk, error);
    if (cur_band == 0) {
      rfw(path, RR_RXK, RR_RXK_SEL2G, 0x0);
      rfw(path, RR_RXKPLL, RR_RXKPLL_POW, 0x0);
    } else if (cur_band == 1) {
      rfw(path, RR_RXK, RR_RXK_SEL5G, 0x0);
      rfw(path, RR_RXKPLL, RR_RXKPLL_POW, 0x0);
      rfw(path, RR_WLSEL, RR_WLSEL_AG, 0x0);
    }
    if (!fail) {
      std::uint32_t tmp = 0;
      rdm32(R_RXIQC + p8, kMaskDword, tmp);
      stats.iqk.nb_rxcfir[path] = tmp | 0x2u;
    } else {
      stats.iqk.nb_rxcfir[path] = 0x40000002u;
    }
    return fail;
  }

  // _iqk_rxclk_setting (:1022-1044).  Only 80 MHz differs from 20/40 MHz.
  void iqk_rxclk_setting(std::uint8_t path) {
    const std::uint32_t p8 = static_cast<std::uint32_t>(path) << 8;
    const std::uint32_t p13 = static_cast<std::uint32_t>(path) << 13;
    if (stats.iqk.iqk_bw[path] == 2) { // RTW89_CHANNEL_WIDTH_80
      wm32(R_CFIR_SYS + p8, kMaskDword, 0x4D000A08u);
      wm32(R_P0_RXCK + p13, B_P0_RXCK_VAL, 0x2);
      ws32(R_P0_RXCK + p13, B_P0_RXCK_ON);
      ws32(R_UPD_CLK_ADC, B_UPD_CLK_ADC_ON);
      wm32(R_UPD_CLK_ADC, B_UPD_CLK_ADC_VAL, 0x1);
    } else {
      wm32(R_CFIR_SYS + p8, kMaskDword, 0x44000A08u);
      wm32(R_P0_RXCK + p13, B_P0_RXCK_VAL, 0x1);
      ws32(R_P0_RXCK + p13, B_P0_RXCK_ON);
      ws32(R_UPD_CLK_ADC, B_UPD_CLK_ADC_ON);
      wc32(R_UPD_CLK_ADC, B_UPD_CLK_ADC_VAL);
    }
  }

  // _txk_group_sel (:1046-1103)
  bool iqk_txk_group_sel(std::uint8_t path, std::string& error) {
    static constexpr std::uint32_t a_txgain[4] = {0xE466, 0x646D, 0xE4E2, 0x64ED};
    static constexpr std::uint32_t g_txgain[4] = {0x60E8, 0x60F0, 0x61E8, 0x61ED};
    static constexpr std::uint32_t a_itqt[4] = {0x12, 0x12, 0x12, 0x1B};
    static constexpr std::uint32_t g_itqt[4] = {0x09, 0x12, 0x12, 0x12};
    static constexpr std::uint32_t g_attsmxr[4] = {0x0, 0x1, 0x1, 0x1};
    const std::uint32_t p8 = static_cast<std::uint32_t>(path) << 8;
    bool fail = false;
    for (std::uint32_t gp = 0; gp < 4; ++gp) {
      if (cur_band == 0) {
        wm32(R_RFGAIN_BND + p8, B_RFGAIN_BND, 0x08);
        rfw(path, RR_GAINTX, RR_GAINTX_ALL, g_txgain[gp]);
        rfw(path, RR_TXG1, RR_TXG1_ATT1, g_attsmxr[gp]);
        rfw(path, RR_TXG2, RR_TXG2_ATT0, g_attsmxr[gp]);
        wm32(R_KIP_IQP + p8, kMaskDword, g_itqt[gp]);
      } else if (cur_band == 1) {
        wm32(R_RFGAIN_BND + p8, B_RFGAIN_BND, 0x04);
        rfw(path, RR_GAINTX, RR_GAINTX_ALL, a_txgain[gp]);
        wm32(R_KIP_IQP + p8, kMaskDword, a_itqt[gp]);
      }
      wc32(R_IQK_RES + p8, B_IQK_RES_TXCFIR);
      ws32(R_CFIR_LUT + p8, B_CFIR_LUT_SEL);
      ws32(R_CFIR_LUT + p8, B_CFIR_LUT_G3);
      wm32(R_CFIR_LUT + p8, B_CFIR_LUT_GP, gp);
      wc32(R_NCTL_N1, B_NCTL_N1_CIP);
      fail = iqk_one_shot(path, kIqkIdTxk, error);
      wm32(R_IQKINF, 1u << (8 + gp + path * 4), fail ? 1u : 0u);
    }
    stats.iqk.nb_txcfir[path] = 0x40000000u;
    wm32(R_IQK_RES + p8, B_IQK_RES_TXCFIR, 0x5);
    stats.iqk.is_wb_txiqk[path] = true;
    std::uint32_t tmp = 0;
    rdm32(R_TXIQC + p8, kMaskDword, tmp);
    log_msg("[IQK]S" + std::to_string(path) + " TXIQC = " + hex32(tmp));
    return false;
  }

  // _iqk_nbtxk (:1105-1151)
  bool iqk_nbtxk(std::uint8_t path, std::string& error) {
    const std::uint32_t p8 = static_cast<std::uint32_t>(path) << 8;
    if (cur_band == 0) {
      wm32(R_RFGAIN_BND + p8, B_RFGAIN_BND, 0x08);
      rfw(path, RR_GAINTX, RR_GAINTX_ALL, 0x61E8);
      rfw(path, RR_TXG1, RR_TXG1_ATT1, 0x1);
      rfw(path, RR_TXG2, RR_TXG2_ATT0, 0x1);
    } else if (cur_band == 1) {
      wm32(R_RFGAIN_BND + p8, B_RFGAIN_BND, 0x04);
      rfw(path, RR_GAINTX, RR_GAINTX_ALL, 0x64E2);
    }
    wc32(R_IQK_RES + p8, B_IQK_RES_TXCFIR);
    ws32(R_CFIR_LUT + p8, B_CFIR_LUT_SEL);
    ws32(R_CFIR_LUT + p8, B_CFIR_LUT_G3);
    wm32(R_CFIR_LUT + p8, B_CFIR_LUT_GP, 0x2);
    wm32(R_KIP_IQP + p8, kMaskDword, 0x12);
    wc32(R_NCTL_N1, B_NCTL_N1_CIP);
    const bool fail = iqk_one_shot(path, kIqkIdNbtxk, error);
    std::uint32_t tmp = 0;
    if (!fail) {
      rdm32(R_TXIQC + p8, kMaskDword, tmp);
      stats.iqk.nb_txcfir[path] = tmp | 0x2u;
    } else {
      stats.iqk.nb_txcfir[path] = 0x40000002u;
    }
    rdm32(R_TXIQC + p8, kMaskDword, tmp);
    log_msg("[IQK]S" + std::to_string(path) + " NBTXIQC = " + hex32(tmp));
    return fail;
  }

  // _iqk_lok (:1187-1228)
  bool iqk_lok(std::uint8_t path, std::string& error) {
    const std::uint32_t p8 = static_cast<std::uint32_t>(path) << 8;
    std::uint32_t itqt = 0x12;
    if (cur_band == 0) {
      rfw(path, RR_GAINTX, RR_GAINTX_ALL, 0xE5E0);
      itqt = 0x09;
    } else if (cur_band == 1) {
      rfw(path, RR_GAINTX, RR_GAINTX_ALL, 0xE4E0);
      itqt = 0x12;
    }
    ws32(R_IQK_CFG, B_IQK_CFG_SET);
    std::uint32_t rf0 = 0;
    rfrf(path, RR_MOD, rf0);
    wm32(R_IQK_DIF1, B_IQK_DIF1_TXPI, rf0 | stats.iqk.syn1to2);
    wc32(R_IQK_RES + p8, B_IQK_RES_TXCFIR);
    wm32(R_CFIR_LUT + p8, B_CFIR_LUT_SEL, 0x1);
    wm32(R_CFIR_LUT + p8, B_CFIR_LUT_G3, 0x1);
    wm32(R_CFIR_LUT + p8, B_CFIR_LUT_GP, 0x0);
    ws32(R_IOQ_IQK_DPK, B_IOQ_IQK_DPK_EN);
    wc32(R_NCTL_N1, B_NCTL_N1_CIP);
    wm32(R_KIP_IQP + p8, kMaskDword, itqt);
    bool tmp = iqk_one_shot(path, kIqkIdFlokCoarse, error);
    stats.iqk.lok_cor_fail[0][path] = tmp;
    delay_us(10); // fsleep(10) = 10 us
    wm32(R_KIP_IQP + p8, kMaskDword, itqt);
    tmp = iqk_one_shot(path, kIqkIdFlokFine, error);
    stats.iqk.lok_fin_fail[0][path] = tmp;
    return lok_finetune_check(path);
  }

  // _iqk_rxk_setting (:744-781)
  void iqk_rxk_setting(std::uint8_t path) {
    const std::uint32_t p13 = static_cast<std::uint32_t>(path) << 13;
    ws32(R_P0_NRBW + p13, B_P0_NRBW_DBG);
    wm32(R_ANAPAR_PW15, B_ANAPAR_PW15, 0x3);
    wm32(R_ANAPAR, B_ANAPAR_15, 0xA041);
    delay_us(1);
    wm32(R_ANAPAR_PW15, B_ANAPAR_PW15_H2, 0x3);
    wm32(R_ANAPAR, B_ANAPAR_FLTRST, 0x0);
    delay_us(1);
    wm32(R_ANAPAR, B_ANAPAR_FLTRST, 0x1);
    wm32(R_ANAPAR_PW15, B_ANAPAR_PW15_H2, 0x0);
    delay_us(1);
    wm32(R_ADC_FIFO, B_ADC_FIFO_RXK, 0x0303);
    wm32(R_ADC_FIFO, B_ADC_FIFO_RXK, 0x0000);
    if (cur_band == 0) {
      rfw(path, RR_MOD, RR_MOD_MASK, RR_MOD_V_RXK2);
      rfw(path, RR_RXK, RR_RXK_SEL2G, 0x1);
    } else if (cur_band == 1) {
      rfw(path, RR_MOD, RR_MOD_MASK, RR_MOD_V_RXK2);
      rfw(path, RR_WLSEL, RR_WLSEL_AG, 0x5);
      rfw(path, RR_RXK, RR_RXK_SEL5G, 0x1);
    }
    std::uint32_t tmp = 0;
    rfrf(path, RR_CFGCH, tmp);
    rfw(path, RR_RSV4, kRfRegMask, tmp);
    rfw(path, RR_RXKPLL, RR_RXKPLL_OFF, 0x13);
    rfw(path, RR_RXKPLL, RR_RXKPLL_POW, 0x0);
    rfw(path, RR_RXKPLL, RR_RXKPLL_POW, 0x1);
    delay_us(128); // fsleep(128) = 128 us
  }

  // _iqk_info_iqk (:1287-1328)
  void iqk_info_iqk(std::uint8_t path) {
    Rtw8852aRfkIqkInfo& q = stats.iqk;
    const std::uint32_t p8 = static_cast<std::uint32_t>(path) << 8;
    wm32(R_IQKINF, 1u << (path * 4 + 0), q.lok_cor_fail[0][path] ? 1u : 0u);
    wm32(R_IQKINF, 1u << (path * 4 + 1), q.lok_fin_fail[0][path] ? 1u : 0u);
    wm32(R_IQKINF, 1u << (path * 4 + 2), q.iqk_tx_fail[0][path] ? 1u : 0u);
    wm32(R_IQKINF, 1u << (path * 4 + 3), q.iqk_rx_fail[0][path] ? 1u : 0u);
    std::uint32_t tmp = 0;
    rdm32(R_IQK_RES + p8, kMaskDword, tmp);
    q.bp_iqkenable[path] = tmp;
    rdm32(R_TXIQC + p8, kMaskDword, tmp);
    q.bp_txkresult[path] = tmp;
    rdm32(R_RXIQC + p8, kMaskDword, tmp);
    q.bp_rxkresult[path] = tmp;
    log_msg("[IQK]S" + std::to_string(path) + " lok_cor_fail=" +
            std::to_string(q.lok_cor_fail[0][path]) + " lok_fin_fail=" +
            std::to_string(q.lok_fin_fail[0][path]) + " tx_fail=" +
            std::to_string(q.iqk_tx_fail[0][path]) + " rx_fail=" +
            std::to_string(q.iqk_rx_fail[0][path]) + " R_IQK_RES=" + hex32(q.bp_iqkenable[path]) +
            " R_TXIQC=" + hex32(q.bp_txkresult[path]) + " R_RXIQC=" +
            hex32(q.bp_rxkresult[path]));
    wm32(R_IQKINF2, B_IQKINF2_KCNT, static_cast<std::uint8_t>(q.iqk_times));
    rdm32(R_IQKINF, 0x0000000Fu << (path * 4), tmp);
    if (tmp != 0) ++q.iqk_fail_cnt;
    wm32(R_IQKINF2, 0x00FF0000u << (path * 4), q.iqk_fail_cnt);
  }

  // _iqk_get_ch_info (:1367-1426).  chan->{band_type,band_width,channel} are
  // taken from the channel currently programmed into the hardware (read_chan_info).
  void iqk_get_ch_info(std::uint8_t path) {
    Rtw8852aRfkIqkInfo& q = stats.iqk;
    std::uint32_t reg_rf18 = 0;
    rfrf(path, RR_CFGCH, reg_rf18);
    std::uint32_t reg_35c = 0;
    rdm32(0x35C, 0x00000C00u, reg_35c);
    q.iqk_band[path] = cur_band;
    q.iqk_bw[path] = cur_bw;
    q.iqk_ch[path] = cur_ch;
    q.syn1to2 = (reg_35c == 0x01) ? 0x1u : 0x0u;
    log_msg("[IQK]S" + std::to_string(path) + " cfg_ch(RF18)=" + hex20(reg_rf18) +
            " band=" + std::to_string(q.iqk_band[path]) + " bw=" +
            std::to_string(q.iqk_bw[path]) + " ch=" + std::to_string(q.iqk_ch[path]) +
            " syn1to2=" + std::to_string(q.syn1to2) + " 0x35c[11:10]=" + std::to_string(reg_35c));
    wm32(R_IQKINF, B_IQKINF_VER, 0x2A); // RTW8852A_IQK_VER
    wm32(R_IQKCH, 0x000Fu << (path * 16), q.iqk_band[path]);
    wm32(R_IQKCH, 0x00F0u << (path * 16), q.iqk_bw[path]);
    wm32(R_IQKCH, 0xFF00u << (path * 16), q.iqk_ch[path]);
    wm32(R_IQKINF2, 0x000000FFu, 0xD); // RTW8852A_NCTL_VER
  }

  // _iqk_preset (:1482-1505)
  void iqk_preset(std::uint8_t path) {
    const std::uint32_t p8 = static_cast<std::uint32_t>(path) << 8;
    const std::uint32_t idx = stats.iqk.iqk_table_idx[path];
    wm32(R_COEF_SEL + p8, B_COEF_SEL_IQC, idx);
    wm32(R_CFIR_LUT + p8, B_CFIR_LUT_G2, idx);
    rfw(path, RR_RSV1, RR_RSV1_RST, 0x0);
    wm32(R_NCTL_RPT, kMaskDword, 0x00000080u);
    wc32(R_NCTL_RW, kMaskDword);
    wm32(R_KIP_SYSCFG, kMaskDword, 0x81FF010Au);
    wm32(R_KPATH_CFG, kMaskDword, 0x00200000u);
    wm32(R_MDPK_RX_DCK, kMaskDword, 0x80000000u);
    wc32(R_LOAD_COEF + p8, kMaskDword);
  }

  // _iqk_restore (:1434-1460)
  void iqk_restore(std::uint8_t path) {
    const std::uint32_t p8 = static_cast<std::uint32_t>(path) << 8;
    wm32(R_TXIQC + p8, kMaskDword, stats.iqk.nb_txcfir[path]);
    wm32(R_RXIQC + p8, kMaskDword, stats.iqk.nb_rxcfir[path]);
    wc32(R_NCTL_RPT, kMaskDword);
    wc32(R_MDPK_RX_DCK, kMaskDword);
    wm32(R_KIP_SYSCFG, kMaskDword, 0x80000000u);
    wc32(R_KPATH_CFG, kMaskDword);
    wc32(R_GAPK, B_GAPK_ADR);
    wm32(R_CFIR_SYS + p8, kMaskDword, 0x10010000u);
    wc32(R_KIP + p8, B_KIP_RFGAIN);
    wm32(R_CFIR_MAP + p8, kMaskDword, 0xE4E4E4E4u);
    wc32(R_CFIR_LUT + p8, B_CFIR_LUT_SEL);
    wc32(R_KIP_IQP + p8, B_KIP_IQP_IQSW);
    wm32(R_LOAD_COEF + p8, kMaskDword, 0x00000002u);
    rfw(path, RR_LUTWE, RR_LUTWE_LOK, 0x0);
    rfw(path, RR_RCKD, RR_RCKD_POW, 0x0);
    rfw(path, RR_LUTWE, RR_LUTWE_LOK, 0x0);
    rfw(path, RR_MOD, RR_MOD_MASK, RR_MOD_V_RX);
    rfw(path, RR_TXRSV, RR_TXRSV_GAPK, 0x0);
    rfw(path, RR_BIAS, RR_BIAS_GAPK, 0x0);
    rfw(path, RR_RSV1, RR_RSV1_RST, 0x1);
  }

  // _iqk_macbb_setting (:1507-1527) / _iqk_afebb_restore (:1462-1480), non-dbcc.
  void iqk_macbb_setting() {
    if (!io_ok) return;
    std::string e;
    if (!parse_table(kT_rtw8852a_rfk_iqk_set_defs_nondbcc_path01, e)) {
      io_fail("iqk_macbb_setting: " + e);
    }
  }
  void iqk_afebb_restore() {
    if (!io_ok) return;
    std::string e;
    if (!parse_table(kT_rtw8852a_rfk_iqk_restore_defs_nondbcc_path01, e)) {
      io_fail("iqk_afebb_restore: " + e);
    }
  }

  // _iqk_by_path (:1330-1365)
  void iqk_by_path(std::uint8_t path, std::string& error) {
    Rtw8852aRfkIqkInfo& q = stats.iqk;
    iqk_txclk_setting(path);
    bool lok_is_fail = false;
    std::uint8_t ibias = 0x1;
    for (int i = 0; i < 3 && io_ok; ++i) {
      lok_res_table(path, ibias++);
      iqk_txk_setting(path);
      lok_is_fail = iqk_lok(path, error);
      if (!io_ok) return;
      if (!lok_is_fail) break;
    }
    if (!io_ok) return;
    if (q.is_nbiqk)
      q.iqk_tx_fail[0][path] = iqk_nbtxk(path, error);
    else
      q.iqk_tx_fail[0][path] = iqk_txk_group_sel(path, error);
    if (!io_ok) return;
    iqk_rxclk_setting(path);
    iqk_rxk_setting(path);
    if (q.is_nbiqk || cur_band == 0)
      q.iqk_rx_fail[0][path] = iqk_nbrxk(path, error);
    else
      q.iqk_rx_fail[0][path] = iqk_rxk_group_sel(path, error);
    if (!io_ok) return;
    iqk_info_iqk(path);
  }

  // _doiqk (:1623-1651)
  void iqk_doiqk(std::uint8_t path, std::string& error) {
    static constexpr std::uint32_t bb_bak_regs[3] = {0x2344, 0x58F0, 0x78F0};
    static constexpr std::uint32_t rf_bak_regs[8] = {0xEF, 0xDE, 0x0, 0x1E, 0x2, 0x85, 0x90, 0x5};
    static constexpr std::uint32_t kIqkVersion = 0x2A;
    // NO-OP: rtw89_btc_ntfy_wl_rfk(..., BTC_WRFKT_IQK, ONESHOT_START)
    ++stats.iqk.iqk_times;
    stats.iqk.version = kIqkVersion;
    log_msg("[IQK]==========IQK start S" + std::to_string(path) + " times=" +
            std::to_string(stats.iqk.iqk_times) + "==========");
    iqk_get_ch_info(path);
    if (!io_ok) return;
    // _rfk_backup_bb_reg (:24-37) / _rfk_backup_rf_reg (:39-52)
    std::uint32_t bb_bak[3] = {0, 0, 0};
    std::uint32_t rf_bak[8] = {0};
    for (int i = 0; i < 3; ++i) rdm32(bb_bak_regs[i], kMaskDword, bb_bak[i]);
    for (int i = 0; i < 8; ++i) rfrf(path, rf_bak_regs[i], rf_bak[i]);
    if (!io_ok) return;
    iqk_macbb_setting();
    if (!io_ok) return;
    iqk_preset(path);
    iqk_by_path(path, error);
    if (!io_ok) return;
    iqk_restore(path);
    iqk_afebb_restore();
    if (!io_ok) return;
    // _rfk_restore_bb_reg (:54-66) / _rfk_restore_rf_reg (:68-81)
    for (int i = 0; i < 3; ++i) wm32(bb_bak_regs[i], kMaskDword, bb_bak[i]);
    for (int i = 0; i < 8; ++i) rfw(path, rf_bak_regs[i], kRfRegMask, rf_bak[i]);
    // NO-OP: rtw89_btc_ntfy_wl_rfk(..., BTC_WRFKT_IQK, ONESHOT_STOP)
    log_msg("[IQK]S" + std::to_string(path) + " done: tx_fail=" +
            std::to_string(stats.iqk.iqk_tx_fail[0][path]) + " rx_fail=" +
            std::to_string(stats.iqk.iqk_rx_fail[0][path]) + " nb_txcfir=" +
            hex32(stats.iqk.nb_txcfir[path]) + " nb_rxcfir=" + hex32(stats.iqk.nb_rxcfir[path]));
  }

  // rtw8852a_iqk (rtw8852a_rfk.c:3641-3653), single-PHY non-dbcc path.
  bool iqk(std::string& error) {
    Rtw8852aRfkIqkInfo& q = stats.iqk;
    io_ok = true;
    io_error.clear();
    // NO-OP: btc notify START, rtw89_chip_stop_sch_tx(phy0, ALL)
    if (!wait_rx_mode(kRfAb, error)) {
      error = "rtw8852a_iqk: _wait_rx_mode: " + error;
      return false;
    }
    // _iqk_init (:1592-1621)
    wc32(R_IQKINF, kMaskDword);
    if (!q.is_iqk_init) {
      q.is_iqk_init = true;
      q.is_nbiqk = false;
      q.iqk_fft_en = false;
      q.iqk_sram_en = false;
      q.iqk_cfir_en = false;
      q.iqk_xym_en = false;
      q.iqk_times = 0;
      for (int ch = 0; ch < 2; ++ch) {
        for (std::uint8_t p = 0; p < 2; ++p) {
          q.lok_cor_fail[ch][p] = false;
          q.lok_fin_fail[ch][p] = false;
          q.iqk_tx_fail[ch][p] = false;
          q.iqk_rx_fail[ch][p] = false;
          q.iqk_mcc_ch[ch][p] = 0;
          q.iqk_table_idx[p] = 0;
        }
      }
    }
    if (!io_ok) {
      error = "rtw8852a_iqk: _iqk_init: " + io_error;
      return false;
    }
    // rtwdev->dbcc_en is false on this single-PHY port: _iqk() -> _doiqk(A/B).
    for (std::uint8_t path = 0; path < 2 && io_ok; ++path) {
      iqk_doiqk(path, error);
    }
    if (!io_ok) {
      error = "rtw8852a_iqk: " + io_error;
      io_ok = true;
      return false;
    }
    // NO-OP: rtw89_chip_resume_sch_tx(phy0, tx_en), btc notify STOP
    stats.channel_iqk_done = true;
    return true;
  }

  // =======================================================================
  // TSSI: rtw8852a_tssi (rtw8852a_rfk.c:3700-3729) with helpers :2846-3165 and
  // :3358-3420.  Needs the factory TSSI calibration in tssi_calib
  // (Rtw8852aRfkTssiCalib); run only when tssi_calib.valid is true.
  // Not ported from _tssi_pre_tx (:3535-3615): the 15 ms PMAC TX measurement
  // needs rtw89_phy_read_txpwr_limit() and the rtw8852a_bb_* PMAC helpers,
  // neither of which exists in this tree.  _tssi_high_power() therefore takes
  // the conservative "tracking off" branch (see there).
  // =======================================================================
  void ptable(const Rtw8852aRfkTable& t) {
    if (!io_ok) return;
    std::string e;
    if (!parse_table(t, e)) io_fail(std::string("RFK table ") + t.name + ": " + e);
  }
  void ptable_if(bool cond, const Rtw8852aRfkTable& a, const Rtw8852aRfkTable& b) {
    ptable(cond ? a : b);
  }

  // _tssi_rf_setting (:2846-2857)
  void tssi_rf_setting(std::uint8_t path) {
    if (cur_band == 0)
      rfw(path, RR_TXPOW, RR_TXPOW_TXG, 0x1);
    else
      rfw(path, RR_TXPOW, RR_TXPOW_TXA, 0x1);
  }
  // _tssi_set_sys (:2857-2868)
  void tssi_set_sys() {
    ptable(kT_rtw8852a_tssi_sys_defs);
    ptable_if(cur_band == 0, kT_rtw8852a_tssi_sys_defs_2g, kT_rtw8852a_tssi_sys_defs_5g);
  }
  // _tssi_ini_txpwr_ctrl_bb (:2868-2882)
  void tssi_ini_txpwr_ctrl_bb(std::uint8_t path) {
    ptable_if(path == kPathA, kT_rtw8852a_tssi_txpwr_ctrl_bb_defs_a,
              kT_rtw8852a_tssi_txpwr_ctrl_bb_defs_b);
    ptable_if(cur_band == 0, kT_rtw8852a_tssi_txpwr_ctrl_bb_defs_2g,
              kT_rtw8852a_tssi_txpwr_ctrl_bb_defs_5g);
  }
  // _tssi_ini_txpwr_ctrl_bb_he_tb (:2882-2891)
  void tssi_ini_txpwr_ctrl_bb_he_tb(std::uint8_t path) {
    ptable_if(path == kPathA, kT_rtw8852a_tssi_txpwr_ctrl_bb_he_tb_defs_a,
              kT_rtw8852a_tssi_txpwr_ctrl_bb_he_tb_defs_b);
  }
  // _tssi_set_dck (:2891-2899)
  void tssi_set_dck(std::uint8_t path) {
    ptable_if(path == kPathA, kT_rtw8852a_tssi_dck_defs_a, kT_rtw8852a_tssi_dck_defs_b);
  }
  // _tssi_set_tmeter_tbl (:2899-3060).  trk = rtw89_8852a_trk_cfg (static
  // fallback used by Linux when fw.elm_info.txpwr_trk is NULL):
  // _txpwr_track_delta_swingidx_{2ga,2gb}_{p,n} / {5ga,5gb}_{p,n}
  // (rtw8852a_table.c:43313-43370), DELTA_SWINGIDX_SIZE = 30.
  void tssi_set_tmeter_tbl(std::uint8_t path) {
    static constexpr int kDeltaSize = 30;
    static constexpr std::int8_t kDelta_2gb_n[30] = {0, 1, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 5, 6, 6, 6, 6, 7, 7};
    static constexpr std::int8_t kDelta_2gb_p[30] = {0, 0, 1, 1, 1, 1, 1, 1, 1, 1, 1, 2, 2, 2, 2, 2, 2, 2, 2, 2, 2, 3, 3, 3, 3, 3, 3, 3, 3, 3};
    static constexpr std::int8_t kDelta_2ga_n[30] = {0, 1, 1, 1, 1, 1, 1, 2, 2, 2, 2, 2, 2, 3, 3, 3, 3, 3, 3, 4, 4, 4, 4, 4, 4, 5, 5, 5, 5, 5};
    static constexpr std::int8_t kDelta_2ga_p[30] = {0, 1, 1, 1, 2, 2, 2, 3, 3, 3, 4, 4, 4, 5, 5, 5, 6, 6, 6, 7, 7, 7, 8, 8, 8, 9, 9, 9, 10, 10};
    static constexpr std::int8_t kDelta_5gb_n[3][30] = {
        {0, 1, 1, 2, 2, 2, 3, 3, 3, 4, 4, 5, 5, 5, 6, 6, 7, 7, 7, 8, 8, 9, 9, 9, 10, 10, 10, 11, 11, 11},
        {0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 6, 6, 6, 6, 7, 7, 7, 7, 8, 8},
        {0, 1, 1, 1, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 5, 5, 5, 6, 6, 6, 6, 7, 7, 7, 8, 8, 8, 9, 9, 9},
    };
    static constexpr std::int8_t kDelta_5gb_p[3][30] = {
        {0, 1, 1, 1, 2, 2, 3, 3, 3, 4, 4, 4, 5, 5, 6, 6, 6, 7, 7, 7, 8, 8, 8, 9, 9, 10, 10, 10, 11, 11},
        {0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 6, 6, 6, 6, 7, 7, 7, 7, 8, 8},
        {0, 1, 1, 1, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 5, 5, 5, 6, 6, 6, 6, 7, 7, 7, 8, 8, 8, 9, 9, 9},
    };
    static constexpr std::int8_t kDelta_5ga_n[3][30] = {
        {0, 1, 1, 2, 2, 2, 3, 3, 3, 4, 4, 5, 5, 5, 6, 6, 7, 7, 7, 8, 8, 9, 9, 9, 10, 10, 10, 11, 11, 11},
        {0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 6, 6, 6, 6, 7, 7, 7, 7, 8, 8},
        {0, 1, 1, 1, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 5, 5, 5, 6, 6, 6, 6, 7, 7, 7, 8, 8, 8, 9, 9, 9},
    };
    static constexpr std::int8_t kDelta_5ga_p[3][30] = {
        {0, 1, 1, 1, 2, 2, 3, 3, 3, 4, 4, 4, 5, 5, 6, 6, 6, 7, 7, 7, 8, 8, 8, 9, 9, 10, 10, 10, 11, 11},
        {0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 6, 6, 6, 6, 7, 7, 7, 7, 8, 8},
        {0, 1, 1, 1, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 5, 5, 5, 6, 6, 6, 6, 7, 7, 7, 8, 8, 8, 9, 9, 9},
    };

    const std::int8_t* thm_up_a = nullptr;
    const std::int8_t* thm_down_a = nullptr;
    const std::int8_t* thm_up_b = nullptr;
    const std::int8_t* thm_down_b = nullptr;
    switch (cur_subband) {
      default:
      case 0: // RTW89_CH_2G
        thm_up_a = kDelta_2ga_p;
        thm_down_a = kDelta_2ga_n;
        thm_up_b = kDelta_2gb_p;
        thm_down_b = kDelta_2gb_n;
        break;
      case 1: // RTW89_CH_5G_BAND_1
        thm_up_a = kDelta_5ga_p[0];
        thm_down_a = kDelta_5ga_n[0];
        thm_up_b = kDelta_5gb_p[0];
        thm_down_b = kDelta_5gb_n[0];
        break;
      case 3: // RTW89_CH_5G_BAND_3
        thm_up_a = kDelta_5ga_p[1];
        thm_down_a = kDelta_5ga_n[1];
        thm_up_b = kDelta_5gb_p[1];
        thm_down_b = kDelta_5gb_n[1];
        break;
      case 4: // RTW89_CH_5G_BAND_4
        thm_up_a = kDelta_5ga_p[2];
        thm_down_a = kDelta_5ga_n[2];
        thm_up_b = kDelta_5gb_p[2];
        thm_down_b = kDelta_5gb_n[2];
        break;
    }
    const std::uint8_t thermal = tssi_calib.thermal[path];
    std::int8_t thm_ofst[64] = {0};
    log_msg("[TSSI] S" + std::to_string(path) + " ch=" + std::to_string(cur_ch) +
            " thermal=" + hex32(thermal));
    if (path == kPathA) {
      wm32(R_P0_TMETER, B_P0_TMETER_DIS, 0x0);
      wm32(R_P0_TMETER, B_P0_TMETER_TRK, 0x1);
      if (thermal == 0xFF) {
        wm32(R_P0_TMETER, B_P0_TMETER, 32);
        wm32(R_P0_RFCTM, B_P0_RFCTM_VAL, 32);
        for (std::uint32_t i = 0; i < 64; i += 4) wr32(R_P0_TSSI_BASE + i, 0x0);
      } else {
        wm32(R_P0_TMETER, B_P0_TMETER, thermal);
        wm32(R_P0_RFCTM, B_P0_RFCTM_VAL, thermal);
        int idx = 0;
        for (int j = 0; j < 32; ++j)
          thm_ofst[j] = idx < kDeltaSize ? static_cast<std::int8_t>(-thm_down_a[idx++])
                                         : static_cast<std::int8_t>(-thm_down_a[kDeltaSize - 1]);
        idx = 1;
        for (int j = 63; j >= 32; --j)
          thm_ofst[j] = idx < kDeltaSize ? thm_up_a[idx++] : thm_up_a[kDeltaSize - 1];
        for (std::uint32_t i = 0; i < 64; i += 4) {
          std::uint32_t tmp = 0;
          for (std::uint32_t k = 0; k < 4; ++k)
            tmp |= static_cast<std::uint32_t>(static_cast<std::uint8_t>(thm_ofst[i + k])) << (8 * k);
          wr32(R_P0_TSSI_BASE + i, tmp);
        }
      }
      wm32(R_P0_RFCTM, R_P0_RFCTM_RDY, 0x1);
      wm32(R_P0_RFCTM, R_P0_RFCTM_RDY, 0x0);
    } else {
      wm32(R_P1_TMETER, B_P1_TMETER_DIS, 0x0);
      wm32(R_P1_TMETER, B_P1_TMETER_TRK, 0x1);
      if (thermal == 0xFF) {
        wm32(R_P1_TMETER, B_P1_TMETER, 32);
        wm32(R_P1_RFCTM, B_P1_RFCTM_VAL, 32);
        for (std::uint32_t i = 0; i < 64; i += 4) wr32(R_TSSI_THOF + i, 0x0);
      } else {
        wm32(R_P1_TMETER, B_P1_TMETER, thermal);
        wm32(R_P1_RFCTM, B_P1_RFCTM_VAL, thermal);
        int idx = 0;
        for (int j = 0; j < 32; ++j)
          thm_ofst[j] = idx < kDeltaSize ? static_cast<std::int8_t>(-thm_down_b[idx++])
                                         : static_cast<std::int8_t>(-thm_down_b[kDeltaSize - 1]);
        idx = 1;
        for (int j = 63; j >= 32; --j)
          thm_ofst[j] = idx < kDeltaSize ? thm_up_b[idx++] : thm_up_b[kDeltaSize - 1];
        for (std::uint32_t i = 0; i < 64; i += 4) {
          std::uint32_t tmp = 0;
          for (std::uint32_t k = 0; k < 4; ++k)
            tmp |= static_cast<std::uint32_t>(static_cast<std::uint8_t>(thm_ofst[i + k])) << (8 * k);
          wr32(R_TSSI_THOF + i, tmp);
        }
      }
      wm32(R_P1_RFCTM, R_P1_RFCTM_RDY, 0x1);
      wm32(R_P1_RFCTM, R_P1_RFCTM_RDY, 0x0);
    }
  }
  // _tssi_set_dac_gain_tbl (:3060-3068)
  void tssi_set_dac_gain_tbl(std::uint8_t path) {
    ptable_if(path == kPathA, kT_rtw8852a_tssi_dac_gain_tbl_defs_a, kT_rtw8852a_tssi_dac_gain_tbl_defs_b);
  }
  // _tssi_slope_cal_org (:3068-3076)
  void tssi_slope_cal_org(std::uint8_t path) {
    ptable_if(path == kPathA, kT_rtw8852a_tssi_slope_cal_org_defs_a, kT_rtw8852a_tssi_slope_cal_org_defs_b);
  }
  // _tssi_set_rf_gap_tbl (:3076-3084)
  void tssi_set_rf_gap_tbl(std::uint8_t path) {
    ptable_if(path == kPathA, kT_rtw8852a_tssi_rf_gap_tbl_defs_a, kT_rtw8852a_tssi_rf_gap_tbl_defs_b);
  }
  // _tssi_set_slope (:3084-3092)
  void tssi_set_slope(std::uint8_t path) {
    ptable_if(path == kPathA, kT_rtw8852a_tssi_slope_defs_a, kT_rtw8852a_tssi_slope_defs_b);
  }
  // _tssi_set_track (:3092-3100)
  void tssi_set_track(std::uint8_t path) {
    ptable_if(path == kPathA, kT_rtw8852a_tssi_track_defs_a, kT_rtw8852a_tssi_track_defs_b);
  }
  // _tssi_set_txagc_offset_mv_avg (:3100-3109)
  void tssi_set_txagc_offset_mv_avg(std::uint8_t path) {
    ptable_if(path == kPathA, kT_rtw8852a_tssi_txagc_ofst_mv_avg_defs_a,
              kT_rtw8852a_tssi_txagc_ofst_mv_avg_defs_b);
  }
  // _tssi_pak (:3109-3139): keyed by subband.
  void tssi_pak(std::uint8_t path) {
    switch (cur_subband) {
      default:
      case 0:
        ptable_if(path == kPathA, kT_rtw8852a_tssi_pak_defs_a_2g, kT_rtw8852a_tssi_pak_defs_b_2g);
        break;
      case 1:
        ptable_if(path == kPathA, kT_rtw8852a_tssi_pak_defs_a_5g_1, kT_rtw8852a_tssi_pak_defs_b_5g_1);
        break;
      case 3:
        ptable_if(path == kPathA, kT_rtw8852a_tssi_pak_defs_a_5g_3, kT_rtw8852a_tssi_pak_defs_b_5g_3);
        break;
      case 4:
        ptable_if(path == kPathA, kT_rtw8852a_tssi_pak_defs_a_5g_4, kT_rtw8852a_tssi_pak_defs_b_5g_4);
        break;
    }
  }
  // _tssi_enable (:3139-3158).  Linux stores ewma_thermal_read() as
  // base_thermal; the EWMA helper is not available here, so the current
  // R_TSSI_THER reading is stored instead (only used by _tssi_track, not ported).
  void tssi_enable() {
    for (std::uint8_t i = 0; i < 2; ++i) {
      tssi_set_track(i);
      tssi_set_txagc_offset_mv_avg(i);
      ptable_if(i == kPathA, kT_rtw8852a_tssi_enable_defs_a, kT_rtw8852a_tssi_enable_defs_b);
      std::uint32_t th = 0;
      rdm32(R_TSSI_THER + (static_cast<std::uint32_t>(i) << 13), B_TSSI_THER, th);
      stats.tssi.base_thermal[i] = static_cast<std::uint8_t>(th);
      stats.tssi.is_tssi_mode[i] = true;
      is_tssi_mode[i] = true;
    }
  }
  // _tssi_disable (:3158-3166)
  void tssi_disable() {
    ptable(kT_rtw8852a_tssi_disable_defs);
    is_tssi_mode[0] = false;
    is_tssi_mode[1] = false;
    stats.tssi.is_tssi_mode[0] = false;
    stats.tssi.is_tssi_mode[1] = false;
  }
  // _tssi_get_cck_group (:3166-3185)
  static std::uint32_t tssi_get_cck_group(std::uint8_t ch) {
    if (ch >= 1 && ch <= 2) return 0;
    if (ch >= 3 && ch <= 5) return 1;
    if (ch >= 6 && ch <= 8) return 2;
    if (ch >= 9 && ch <= 11) return 3;
    if (ch >= 12 && ch <= 13) return 4;
    if (ch == 14) return 5;
    return 0;
  }
  // _tssi_get_ofdm_group (:3192-3240)
  static std::uint32_t tssi_get_ofdm_group(std::uint8_t ch) {
    constexpr std::uint32_t kExtra = 0x80000000u;
    if (ch >= 1 && ch <= 2) return 0;
    if (ch >= 3 && ch <= 5) return 1;
    if (ch >= 6 && ch <= 8) return 2;
    if (ch >= 9 && ch <= 11) return 3;
    if (ch >= 12 && ch <= 14) return 4;
    if (ch >= 36 && ch <= 40) return 5;
    if (ch >= 41 && ch <= 43) return kExtra | 5u;
    if (ch >= 44 && ch <= 48) return 6;
    if (ch >= 49 && ch <= 51) return kExtra | 6u;
    if (ch >= 52 && ch <= 56) return 7;
    if (ch >= 57 && ch <= 59) return kExtra | 7u;
    if (ch >= 60 && ch <= 64) return 8;
    if (ch >= 100 && ch <= 104) return 9;
    if (ch >= 105 && ch <= 107) return kExtra | 9u;
    if (ch >= 108 && ch <= 112) return 10;
    if (ch >= 113 && ch <= 115) return kExtra | 10u;
    if (ch >= 116 && ch <= 120) return 11;
    if (ch >= 121 && ch <= 123) return kExtra | 11u;
    if (ch >= 124 && ch <= 128) return 12;
    if (ch >= 129 && ch <= 131) return kExtra | 12u;
    if (ch >= 132 && ch <= 136) return 13;
    if (ch >= 137 && ch <= 139) return kExtra | 13u;
    if (ch >= 140 && ch <= 144) return 14;
    if (ch >= 149 && ch <= 153) return 15;
    if (ch >= 154 && ch <= 156) return kExtra | 15u;
    if (ch >= 157 && ch <= 161) return 16;
    if (ch >= 162 && ch <= 164) return kExtra | 16u;
    if (ch >= 165 && ch <= 169) return 17;
    if (ch >= 170 && ch <= 172) return kExtra | 17u;
    if (ch >= 173 && ch <= 177) return 18;
    return 0;
  }
  // _tssi_get_trim_group (:3260-3284)
  static std::uint32_t tssi_get_trim_group(std::uint8_t ch) {
    if (ch >= 1 && ch <= 8) return 0;
    if (ch >= 9 && ch <= 14) return 1;
    if (ch >= 36 && ch <= 48) return 2;
    if (ch >= 52 && ch <= 64) return 3;
    if (ch >= 100 && ch <= 112) return 4;
    if (ch >= 116 && ch <= 128) return 5;
    if (ch >= 132 && ch <= 144) return 6;
    if (ch >= 149 && ch <= 177) return 7;
    return 0;
  }
  // _tssi_get_ofdm_de (:3284-3320)
  std::int8_t tssi_get_ofdm_de(std::uint8_t path) const {
    const std::uint32_t gidx = tssi_get_ofdm_group(cur_ch);
    if (gidx & 0x80000000u) {
      const std::uint32_t a = gidx & ~0x80000000u;
      const std::int8_t de1 = tssi_calib.tssi_mcs[path][a];
      const std::int8_t de2 = tssi_calib.tssi_mcs[path][a + 1];
      return static_cast<std::int8_t>((static_cast<int>(de1) + static_cast<int>(de2)) / 2);
    }
    return tssi_calib.tssi_mcs[path][gidx];
  }
  // _tssi_get_ofdm_trim_de (:3320-3358)
  std::int8_t tssi_get_ofdm_trim_de(std::uint8_t path) const {
    return tssi_calib.tssi_trim[path][tssi_get_trim_group(cur_ch)];
  }
  // _tssi_set_efuse_to_de (:3358-3420)
  void tssi_set_efuse_to_de() {
    static constexpr std::uint32_t kDeMask = 0x003FF000u;
    static constexpr std::uint32_t r_cck_long[2] = {0x5858, 0x7858};
    static constexpr std::uint32_t r_cck_short[2] = {0x5860, 0x7860};
    static constexpr std::uint32_t r_mcs_20m[2] = {0x5838, 0x7838};
    static constexpr std::uint32_t r_mcs_40m[2] = {0x5840, 0x7840};
    static constexpr std::uint32_t r_mcs_80m[2] = {0x5848, 0x7848};
    static constexpr std::uint32_t r_mcs_80m_80m[2] = {0x5850, 0x7850};
    static constexpr std::uint32_t r_mcs_5m[2] = {0x5828, 0x7828};
    static constexpr std::uint32_t r_mcs_10m[2] = {0x5830, 0x7830};
    log_msg("[TSSI][TRIM] setting DE for ch=" + std::to_string(cur_ch));
    for (std::uint8_t i = 0; i < 2; ++i) {
      const std::uint32_t gidx = tssi_get_cck_group(cur_ch);
      const std::int8_t trim_de = tssi_get_ofdm_trim_de(i);
      const std::int32_t cck_val = static_cast<std::int32_t>(tssi_calib.tssi_cck[i][gidx]) + trim_de;
      wm32(r_cck_long[i], kDeMask, static_cast<std::uint32_t>(cck_val));
      wm32(r_cck_short[i], kDeMask, static_cast<std::uint32_t>(cck_val));
      std::uint32_t cck_rb = 0;
      rdm32(r_cck_long[i], kDeMask, cck_rb);
      const std::int8_t ofdm_de = tssi_get_ofdm_de(i);
      const std::int8_t trim_mcs = tssi_get_ofdm_trim_de(i);
      const std::int32_t mcs_val = static_cast<std::int32_t>(ofdm_de) + trim_mcs;
      wm32(r_mcs_20m[i], kDeMask, static_cast<std::uint32_t>(mcs_val));
      wm32(r_mcs_40m[i], kDeMask, static_cast<std::uint32_t>(mcs_val));
      wm32(r_mcs_80m[i], kDeMask, static_cast<std::uint32_t>(mcs_val));
      wm32(r_mcs_80m_80m[i], kDeMask, static_cast<std::uint32_t>(mcs_val));
      wm32(r_mcs_5m[i], kDeMask, static_cast<std::uint32_t>(mcs_val));
      wm32(r_mcs_10m[i], kDeMask, static_cast<std::uint32_t>(mcs_val));
      std::uint32_t mcs_rb = 0;
      rdm32(r_mcs_20m[i], kDeMask, mcs_rb);
      log_msg("[TSSI][TRIM] S" + std::to_string(i) + " cck[g" + std::to_string(gidx) + "]=" +
              hex32(static_cast<std::uint8_t>(tssi_calib.tssi_cck[i][gidx])) + " trim=" +
              std::to_string(trim_de) + " -> DE=" + hex32(static_cast<std::uint32_t>(cck_val)) + " read[21:12]=" +
              hex32(cck_rb) + "; mcs de=" + std::to_string(ofdm_de) + " trim=" +
              std::to_string(trim_mcs) + " -> DE=" + hex32(static_cast<std::uint32_t>(mcs_val)) + " read=" + hex32(mcs_rb));
    }
  }
  // _tssi_high_power (:3488-3524).  Linux reads rtw89_phy_read_txpwr_limit()
  // and enables thermal tracking only when xdbm > 18 dBm on 2G.  The txpwr
  // limit tables are not visible from the RFK module, so take the conservative
  // branch (tracking disabled, tssi_tracking_defs applied, extra_ofst = 0).
  void tssi_high_power() {
    log_msg("[TSSI] high_power: txpwr limit table unavailable -> conservative "
            "non-tracking branch (rtw8852a_tssi_tracking_defs)");
    ptable(kT_rtw8852a_tssi_tracking_defs);
    stats.tssi.extra_ofst[0] = 0;
    stats.tssi.extra_ofst[1] = 0;
    stats.tssi.tssi_tracking_check[0] = false;
    stats.tssi.tssi_tracking_check[1] = false;
  }
  // rtw8852a_tssi (:3700-3729)
  bool tssi(std::string& error) {
    io_begin();
    log_msg("[TSSI] rtw8852a_tssi: phy=0 ch=" + std::to_string(cur_ch) + " band=" +
            std::to_string(cur_band) + " subband=" + std::to_string(cur_subband));
    tssi_disable();
    for (std::uint8_t i = 0; i < 2 && io_ok; ++i) {
      tssi_rf_setting(i);
      tssi_set_sys();
      tssi_ini_txpwr_ctrl_bb(i);
      tssi_ini_txpwr_ctrl_bb_he_tb(i);
      tssi_set_dck(i);
      tssi_set_tmeter_tbl(i);
      tssi_set_dac_gain_tbl(i);
      tssi_slope_cal_org(i);
      tssi_set_rf_gap_tbl(i);
      tssi_set_slope(i);
      tssi_pak(i);
    }
    tssi_enable();
    tssi_set_efuse_to_de();
    tssi_high_power();
    // NOT PORTED: _tssi_pre_tx(phy0) -- PMAC 15 ms TX measurement used to obtain
    // default_txagc_offset[path] and the TSSI counter baseline.  It requires
    // rtw89_phy_read_txpwr_limit() and the rtw8852a_bb_set_plcp_tx/pmac helpers.
    if (!io_ok) {
      error = "rtw8852a_tssi: " + io_error;
      io_ok = true;
      return false;
    }
    stats.tssi.tssi_done = true;
    stats.channel_tssi_done = true;
    log_msg("[TSSI] rtw8852a_tssi complete: is_tssi_mode A/B=" +
            std::to_string(stats.tssi.is_tssi_mode[0]) + "/" +
            std::to_string(stats.tssi.is_tssi_mode[1]) + " base_thermal A/B=" +
            std::to_string(stats.tssi.base_thermal[0]) + "/" +
            std::to_string(stats.tssi.base_thermal[1]) + " tracking=off");
    return true;
  }

  // =======================================================================
  // DPK: rtw8852a_dpk (rtw8852a_rfk.c:3677-3693) -> _dpk (:2712-2725) with
  // helpers :1788-2711.  Single-PHY 8852A, _kpath = RF_AB, gain = 1.
  // _dpk_track / rtw8852a_dpk_track are NOT ported (runtime thermal tracking;
  // informational for calibration results).
  // =======================================================================
  static constexpr std::uint32_t kMaskByte3 = 0xFF000000u;
  static constexpr std::uint32_t kMaskHword = 0xFFFF0000u;
  static constexpr std::uint32_t kMaskLword = 0x0000FFFFu;
  static constexpr std::uint32_t kDpkPollTimeoutUs = 100000; // Linux: 20000 us

  static std::int32_t sign_extend32(std::uint32_t value, int index) {
    const std::uint32_t u = value ^ (1u << index);
    return static_cast<std::int32_t>(u - (1u << index));
  }
  static std::uint32_t dpk_abs32(std::int32_t v) {
    return static_cast<std::uint32_t>(v < 0 ? -v : v);
  }
  // enum rtw8852a_dpk_id (rtw8852a_rfk.c:1764-1771)
  enum DpkId : std::uint8_t {
    kDpkIdLbkRxiqk = 0x06,
    kDpkIdSync = 0x10,
    kDpkIdMdpkIdl = 0x11,
    kDpkIdMdpkMpa = 0x12,
    kDpkIdGainLoss = 0x13,
    kDpkIdGainCal = 0x14,
  };
  static const char* dpk_id_name(std::uint8_t id) {
    switch (id) {
      case kDpkIdLbkRxiqk: return "LBK_RXIQK";
      case kDpkIdSync: return "SYNC";
      case kDpkIdMdpkIdl: return "MDPK_IDL";
      case kDpkIdMdpkMpa: return "MDPK_MPA";
      case kDpkIdGainLoss: return "GAIN_LOSS";
      default: return "PWR_CAL";
    }
  }

  // _dpk_one_shot (:1819-1858)
  std::uint8_t dpk_one_shot(std::uint8_t path, std::uint8_t id, std::string& error) {
    const std::uint16_t dpk_cmd =
        static_cast<std::uint16_t>((static_cast<std::uint32_t>(id) << 8) |
                                   (0x19u + (static_cast<std::uint32_t>(path) << 4)));
    // NO-OP: rtw89_btc_ntfy_wl_rfk(..., BTC_WRFKT_DPK, BTC_WRFK_ONESHOT_START)
    wm32(R_NCTL_CFG, kMaskDword, dpk_cmd);
    ws32(R_DPK_CTL, B_DPK_CTL_EN);
    bool timed_out = false;
    if (!poll_bb_field_eq(0xBFF8u, kMaskByte0, 0x55u, 10, kDpkPollTimeoutUs, timed_out, error)) {
      io_fail(error);
      return 1;
    }
    wc32(R_NCTL_N1, kMaskByte0);
    // NO-OP: rtw89_btc_ntfy_wl_rfk(..., BTC_WRFKT_DPK, BTC_WRFK_ONESHOT_STOP)
    if (timed_out) {
      note_timeout(std::string("[DPK] one-shot ") + dpk_id_name(id) + " S" +
                   std::to_string(path) + " timeout: BB 0xbff8 byte0 != 0x55 within " +
                   std::to_string(kDpkPollTimeoutUs) + " us (cmd=" + hex32(dpk_cmd) + ")");
      log_msg(std::string("[DPK] one-shot ") + dpk_id_name(id) + " over timeout => ret=1");
      return 1;
    }
    log_msg(std::string("[DPK] one-shot ") + dpk_id_name(id) + " S" + std::to_string(path) +
            " cmd=" + hex32(dpk_cmd) + " ret=0");
    return 0;
  }

  // _dpk_rx_dck (:1860-1867)
  void dpk_rx_dck(std::uint8_t path) {
    rfw(path, RR_RXBB2, RR_EN_TIA_IDA, 0x3);
    std::string e;
    if (!set_rx_dck(path, false, e)) io_fail("dpk_rx_dck: " + e);
  }

  // _dpk_information (:1869-1891)
  void dpk_information(std::uint8_t path) {
    Rtw8852aRfkDpkInfo& d = stats.dpk;
    const std::uint8_t kidx = d.cur_idx[path];
    d.bp[path][kidx].band = cur_band;
    d.bp[path][kidx].ch = cur_ch;
    d.bp[path][kidx].bw = cur_bw;
    log_msg("[DPK] S" + std::to_string(path) + "[" + std::to_string(kidx) + "]: band=" +
            std::to_string(cur_band) + " ch=" + std::to_string(cur_ch) + " bw=" +
            std::to_string(cur_bw) + " TSSI=" + std::to_string(is_tssi_mode[path]));
  }

  // _dpk_bb_afe_setting (:1893-1922) / _dpk_bb_afe_restore (:1924-1943)
  void dpk_bb_afe_setting() {
    ptable(kT_rtw8852a_rfk_dpk_bb_afe_s_defs_ab);
    log_msg("[DPK] Set BB/AFE for PHY0 (kpath=RF_AB)");
  }
  void dpk_bb_afe_restore() {
    ptable(kT_rtw8852a_rfk_dpk_bb_afe_r_defs_ab);
    log_msg("[DPK] Restore BB/AFE for PHY0 (kpath=RF_AB)");
  }

  // _dpk_tssi_pause (:1945-1953)
  void dpk_tssi_pause(std::uint8_t path, bool is_pause) {
    wm32(R_P0_TSSI_TRK + (static_cast<std::uint32_t>(path) << 13), B_P0_TSSI_TRK_EN,
         is_pause ? 0x1 : 0x0);
    log_msg("[DPK] S" + std::to_string(path) + " TSSI " + (is_pause ? "pause" : "resume"));
  }

  // _dpk_kip_setting (:1955-1971)
  void dpk_kip_setting(std::uint8_t path, std::uint8_t kidx) {
    const std::uint32_t p8 = static_cast<std::uint32_t>(path) << 8;
    wm32(R_NCTL_RPT, kMaskDword, 0x00000080u);
    wm32(R_KIP_CLK, kMaskDword, 0x00093F3Fu);
    wm32(R_KIP_SYSCFG, kMaskDword, 0x807F030Au);
    wm32(R_CFIR_SYS + p8, kMaskDword, 0xCE000A08u);
    wm32(R_DPK_CFG, B_DPK_CFG_IDX, 0x2);
    wm32(R_NCTL_CFG, B_NCTL_CFG_SPAGE, path);
    wm32(R_DPD_CH0 + p8 + (static_cast<std::uint32_t>(kidx) << 2), kMaskDword, 0x003F2E2Eu);
    wm32(R_DPD_CH0A + p8 + (static_cast<std::uint32_t>(kidx) << 2), kMaskDword, 0x005B5B5Bu);
  }
  // _dpk_kip_restore (:1973-1987)
  void dpk_kip_restore(std::uint8_t path) {
    const std::uint32_t p8 = static_cast<std::uint32_t>(path) << 8;
    wc32(R_NCTL_RPT, kMaskDword);
    wm32(R_KIP_SYSCFG, kMaskDword, 0x80000000u);
    wm32(R_CFIR_SYS + p8, kMaskDword, 0x10010000u);
    wc32(R_KIP_CLK, kMaskDword);
    if (options.chip_cv > 1) wm32(R_DPD_COM + p8, 1u << 15, 0x1);
  }

  // _dpk_lbk_rxiqk (:1989-2031)
  void dpk_lbk_rxiqk(std::uint8_t path, std::string& error) {
    const std::uint8_t cur_rxbb =
        static_cast<std::uint8_t>(rfr_field(path, RR_MOD, RR_MOD_M_RXBB));
    ptable(kT_rtw8852a_rfk_dpk_lbk_rxiqk_defs_f);
    rfw(path, RR_MOD, RR_MOD_MASK, 0xC);
    rfw(path, RR_RXK, RR_RXK_PLLEN, 0x1);
    rfw(path, RR_RXPOW, RR_RXPOW_IQK, 0x2);
    std::uint32_t cfgch = 0;
    rfrf(path, RR_CFGCH, cfgch);
    rfw(path, RR_RSV4, kRfRegMask, cfgch);
    rfw(path, RR_RXKPLL, RR_RXKPLL_OFF, 0x13);
    rfw(path, RR_RXKPLL, RR_RXKPLL_POW, 0x0);
    rfw(path, RR_RXKPLL, RR_RXKPLL_POW, 0x1);
    delay_us(70); // fsleep(70) = 70 us
    rfw(path, RR_RXIQGEN, RR_RXIQGEN_ATTL, 0x1F);
    if (cur_rxbb <= 0xA)
      rfw(path, RR_RXIQGEN, RR_RXIQGEN_ATTH, 0x3);
    else if (cur_rxbb <= 0x10 && cur_rxbb >= 0xB)
      rfw(path, RR_RXIQGEN, RR_RXIQGEN_ATTH, 0x1);
    else
      rfw(path, RR_RXIQGEN, RR_RXIQGEN_ATTH, 0x0);
    wm32(R_IQK_DIF4, B_IQK_DIF4_RXT, 0x11);
    dpk_one_shot(path, kDpkIdLbkRxiqk, error);
    std::uint32_t rxiqc = 0;
    rdm32(R_RXIQC, kMaskDword, rxiqc);
    log_msg("[DPK] S" + std::to_string(path) + " LBK RXIQC = " + hex32(rxiqc));
    rfw(path, RR_RXK, RR_RXK_PLLEN, 0x0);
    rfw(path, RR_RXPOW, RR_RXPOW_IQK, 0x0);
    rfw(path, RR_RXKPLL, RR_RXKPLL_POW, 0x0);
    rfw(path, RR_MOD, RR_MOD_MASK, RR_MOD_V_DPK);
    ptable(kT_rtw8852a_rfk_dpk_lbk_rxiqk_defs_r);
  }

  // _dpk_get_thermal (:2033-2043).  Linux stores ewma_thermal_read(); the EWMA
  // helper is unavailable, so the instantaneous R_TSSI_THER field is stored
  // (only consumed by the non-ported _dpk_track).
  void dpk_get_thermal(std::uint8_t kidx, std::uint8_t path) {
    std::uint32_t th = 0;
    rdm32(R_TSSI_THER + (static_cast<std::uint32_t>(path) << 13), B_TSSI_THER, th);
    stats.dpk.bp[path][kidx].ther_dpk = static_cast<std::uint8_t>(th);
    log_msg("[DPK] thermal@DPK = " + hex32(th));
  }

  // _dpk_set_tx_pwr (:2045-2053)
  std::uint8_t dpk_set_tx_pwr(std::uint8_t path) {
    constexpr std::uint8_t txagc_ori = 0x38;
    rfw(path, RR_MODOPT, kRfRegMask, txagc_ori);
    return txagc_ori;
  }

  // _dpk_rf_setting (:2055-2080)
  void dpk_rf_setting(std::uint8_t path, std::uint8_t kidx) {
    const Rtw8852aRfkDpkInfo& d = stats.dpk;
    if (d.bp[path][kidx].band == 0) { // RTW89_BAND_2G
      rfw(path, RR_MOD, RR_MOD_DPK, 0x280B);
      rfw(path, RR_RXBB, RR_RXBB_ATTC, 0x0);
      rfw(path, RR_RXBB, RR_RXBB_ATTR, 0x4);
      rfw(path, RR_MIXER, RR_MIXER_GN, 0x0);
    } else {
      rfw(path, RR_MOD, RR_MOD_DPK, 0x282E);
      rfw(path, RR_BIASA2, RR_BIASA2_LB, 0x7);
      rfw(path, RR_TXATANK, RR_TXATANK_LBSW, 0x3);
      rfw(path, RR_RXA, RR_RXA_DPK, 0x3);
    }
    rfw(path, RR_RCKD, RR_RCKD_BW, 0x1);
    rfw(path, RR_BTC, RR_BTC_TXBB, d.bp[path][kidx].bw + 1);
    rfw(path, RR_BTC, RR_BTC_RXBB, 0x0);
    std::uint32_t m = 0, mo = 0, b = 0;
    rfrf(path, RR_MOD, m); rfrf(path, RR_MODOPT, mo); rfrf(path, RR_BTC, b);
    log_msg("[DPK] RF 0x0/0x1/0x1a = " + hex20(m) + "/ " + hex20(mo) + "/ " + hex20(b));
  }

  // _dpk_manual_txcfir (:2082-2112)
  void dpk_manual_txcfir(std::uint8_t path, bool is_manual) {
    const std::uint32_t p8 = static_cast<std::uint32_t>(path) << 8;
    if (is_manual) {
      wm32(R_KIP + p8, B_KIP_RFGAIN, 0x1);
      const std::uint8_t tmp_pad = static_cast<std::uint8_t>(rfr_field(path, RR_GAINTX, RR_GAINTX_PAD));
      wm32(R_RFGAIN + p8, B_RFGAIN_PAD, tmp_pad);
      const std::uint8_t tmp_txbb = static_cast<std::uint8_t>(rfr_field(path, RR_GAINTX, RR_GAINTX_BB));
      wm32(R_RFGAIN + p8, B_RFGAIN_TXBB, tmp_txbb);
      wm32(R_LOAD_COEF + p8, B_LOAD_COEF_CFIR, 0x1);
      wc32(R_LOAD_COEF + p8, B_LOAD_COEF_CFIR);
      wm32(R_LOAD_COEF + p8, 1u << 1, 0x1);
      log_msg("[DPK] PAD_man / TXBB_man = " + hex32(tmp_pad) + " / " + hex32(tmp_txbb));
    } else {
      wc32(R_KIP + p8, B_KIP_RFGAIN);
    }
  }

  // _dpk_bypass_rxcfir (:2114-2134)
  void dpk_bypass_rxcfir(std::uint8_t path, bool is_bypass) {
    const std::uint32_t p8 = static_cast<std::uint32_t>(path) << 8;
    if (is_bypass) {
      wm32(R_RXIQC + p8, B_RXIQC_BYPASS2, 0x1);
      wm32(R_RXIQC + p8, B_RXIQC_BYPASS, 0x1);
    } else {
      wc32(R_RXIQC + p8, B_RXIQC_BYPASS2);
      wc32(R_RXIQC + p8, B_RXIQC_BYPASS);
    }
    std::uint32_t v = 0;
    rdm32(R_RXIQC + p8, kMaskDword, v);
    log_msg(std::string("[DPK] ") + (is_bypass ? "Bypass" : "restore") + " RXIQC 0x8" +
            (path == 0 ? "1" : "2") + "3c = " + hex32(v));
  }

  // _dpk_tpg_sel (:2136-2151)
  void dpk_tpg_sel(std::uint8_t path, std::uint8_t kidx) {
    const std::uint8_t bw = stats.dpk.bp[path][kidx].bw;
    if (bw == 2) // RTW89_CHANNEL_WIDTH_80
      wc32(R_TPG_MOD, B_TPG_MOD_F);
    else if (bw == 1) // 40M
      wm32(R_TPG_MOD, B_TPG_MOD_F, 0x2);
    else
      wm32(R_TPG_MOD, B_TPG_MOD_F, 0x1);
  }

  // _dpk_table_select (:2153-2163)
  void dpk_table_select(std::uint8_t path, std::uint8_t kidx, std::uint8_t gain) {
    const std::uint8_t val = static_cast<std::uint8_t>(0x80 + kidx * 0x20 + gain * 0x10);
    wm32(R_DPD_CH0 + (static_cast<std::uint32_t>(path) << 8), kMaskByte3, val);
  }

  // _dpk_sync_check (:2165-2206): returns true = fail.
  bool dpk_sync_check(std::uint8_t path) {
    constexpr std::uint32_t kSyncThDcI = 200, kSyncThDcQ = 200, kSyncThCorr = 170;
    Rtw8852aRfkDpkInfo& d = stats.dpk;
    wc32(R_KIP_RPT1, B_KIP_RPT1_SEL);
    std::uint32_t corr_idx = 0, corr_val = 0;
    rdm32(R_RPT_COM, B_PRT_COM_CORI, corr_idx);
    rdm32(R_RPT_COM, B_PRT_COM_CORV, corr_val);
    d.corr_idx[path][0] = static_cast<std::uint8_t>(corr_idx);
    d.corr_val[path][0] = static_cast<std::uint8_t>(corr_val);
    wm32(R_KIP_RPT1, B_KIP_RPT1_SEL, 0x9);
    std::uint32_t dci = 0, dcq = 0;
    rdm32(R_RPT_COM, B_PRT_COM_DCI, dci);
    rdm32(R_RPT_COM, B_PRT_COM_DCQ, dcq);
    const std::uint32_t dc_i = dpk_abs32(sign_extend32(dci, 11));
    const std::uint32_t dc_q = dpk_abs32(sign_extend32(dcq, 11));
    d.dc_i[path][0] = static_cast<std::uint16_t>(dc_i);
    d.dc_q[path][0] = static_cast<std::uint16_t>(dc_q);
    log_msg("[DPK] S" + std::to_string(path) + " Corr_idx/Corr_val=" + std::to_string(corr_idx) +
            "/" + std::to_string(corr_val) + " DC I/Q=" + std::to_string(dc_i) + "/" +
            std::to_string(dc_q));
    return dc_i > kSyncThDcI || dc_q > kSyncThDcQ || corr_val < kSyncThCorr;
  }

  // _dpk_sync (:2208-2215)
  bool dpk_sync(std::uint8_t path, std::uint8_t kidx, std::string& error) {
    dpk_tpg_sel(path, kidx);
    dpk_one_shot(path, kDpkIdSync, error);
    if (!io_ok) return true;
    return dpk_sync_check(path);
  }

  // _dpk_dgain_read (:2217-2231)
  std::uint16_t dpk_dgain_read() {
    wc32(R_KIP_RPT1, B_KIP_RPT1_SEL);
    std::uint32_t synerr = 0, dci = 0;
    rdm32(R_RPT_COM, B_PRT_COM_SYNERR, synerr);
    (void)synerr;
    rdm32(R_RPT_COM, B_PRT_COM_DCI, dci);
    log_msg("[DPK] DGain = " + hex32(dci));
    return static_cast<std::uint16_t>(dci);
  }

  // _dpk_dgain_mapping (:2233-2255)
  static std::int8_t dpk_dgain_mapping(std::uint16_t dgain) {
    if (dgain >= 0x783) return 0x6;
    if (dgain <= 0x782 && dgain >= 0x551) return 0x3;
    if (dgain <= 0x550 && dgain >= 0x3C4) return 0x0;
    if (dgain <= 0x3C3 && dgain >= 0x2AA) return -3;
    if (dgain <= 0x2A9 && dgain >= 0x1E3) return -6;
    if (dgain <= 0x1E2 && dgain >= 0x156) return -9;
    if (dgain <= 0x155) return -12;
    return 0x0;
  }

  // _dpk_gainloss_read (:2257-2262)
  std::uint8_t dpk_gainloss_read() {
    wm32(R_KIP_RPT1, B_KIP_RPT1_SEL, 0x6);
    wm32(R_DPK_CFG2, B_DPK_CFG2_ST, 0x1);
    std::uint32_t gl = 0;
    rdm32(R_RPT_COM, B_PRT_COM_GL, gl);
    return static_cast<std::uint8_t>(gl);
  }
  // _dpk_gainloss (:2264-2274)
  void dpk_gainloss(std::uint8_t path, std::uint8_t kidx, std::string& error) {
    dpk_table_select(path, kidx, 1);
    dpk_one_shot(path, kDpkIdGainLoss, error);
  }

  // _dpk_set_offset (:2276-2304)
  std::uint8_t dpk_set_offset(std::uint8_t path, std::int8_t gain_offset) {
    constexpr int kLower = 0x2E, kUpper = 0x3F;
    std::uint32_t v = 0;
    rfrf(path, RR_MODOPT, v);
    std::uint8_t txagc = static_cast<std::uint8_t>(v);
    const int diff = static_cast<int>(txagc) - static_cast<int>(gain_offset);
    if (diff < kLower) txagc = static_cast<std::uint8_t>(kLower);
    else if (diff > kUpper) txagc = static_cast<std::uint8_t>(kUpper);
    else txagc = static_cast<std::uint8_t>(diff);
    rfw(path, RR_MODOPT, kRfRegMask, txagc);
    log_msg("[DPK] tmp_txagc (GL=" + std::to_string(static_cast<int>(gain_offset)) + ") = 0x" +
            hex32(txagc));
    return txagc;
  }

  // _dpk_pas_read (:2306-2342)
  std::uint8_t dpk_pas_read(bool is_check) {
    std::uint32_t val1_i = 0, val1_q = 0, val2_i = 0, val2_q = 0;
    ptable(kT_rtw8852a_rfk_dpk_pas_read_defs);
    if (is_check) {
      wm32(R_DPK_CFG3, kMaskByte3, 0x00);
      rdm32(R_RPT_COM, kMaskHword, val1_i);
      val1_i = dpk_abs32(sign_extend32(val1_i, 11));
      rdm32(R_RPT_COM, kMaskLword, val1_q);
      val1_q = dpk_abs32(sign_extend32(val1_q, 11));
      wm32(R_DPK_CFG3, kMaskByte3, 0x1F);
      rdm32(R_RPT_COM, kMaskHword, val2_i);
      val2_i = dpk_abs32(sign_extend32(val2_i, 11));
      rdm32(R_RPT_COM, kMaskLword, val2_q);
      val2_q = dpk_abs32(sign_extend32(val2_q, 11));
      const std::uint32_t n1 = val1_i * val1_i + val1_q * val1_q;
      const std::uint32_t n2 = val2_i * val2_i + val2_q * val2_q;
      log_msg("[DPK] PAS_delta = " + hex32(n2 == 0 ? 0u : n1 / n2));
    } else {
      for (std::uint32_t i = 0; i < 32; ++i) {
        wm32(R_DPK_CFG3, kMaskByte3, i);
        std::uint32_t rpt = 0;
        rdm32(R_RPT_COM, kMaskDword, rpt);
        log_msg("[DPK] PAS_Read[" + std::to_string(i) + "]=" + hex32(rpt));
      }
    }
    const std::uint32_t n1 = val1_i * val1_i + val1_q * val1_q;
    const std::uint32_t n2 = val2_i * val2_i + val2_q * val2_q;
    return n1 >= (n2 * 8u / 5u) ? 1 : 0;
  }

  // _dpk_agc (:2344-2469)
  std::uint8_t dpk_agc(std::uint8_t path, std::uint8_t kidx, std::uint8_t init_txagc,
                       bool loss_only, std::string& error) {
    constexpr std::uint8_t kTxagcLower = 0x2E, kTxagcUpper = 0x3F, kTxagcInval = 0xFF;
    constexpr int kAgcAdjLmt = 6;
    constexpr std::uint16_t kDgainUpper = 1922, kDgainLower = 342;
    constexpr int kRxbbUpper = 0x1F, kRxbbLower = 0;
    constexpr std::uint8_t kGlCrit = 7;
    enum Step {
      kSyncDgain = 0, kGainAdj, kGainLossIdx, kGlGtCriterion, kGlLtCriterion, kSetTxGain
    };
    std::uint8_t tmp_txagc = init_txagc, tmp_rxbb = 0, tmp_gl_idx = 0;
    std::uint8_t agc_cnt = 0;
    bool limited_rxbb = false;
    std::int8_t offset = 0;
    std::uint16_t dgain = 0;
    std::uint8_t step = kSyncDgain;
    bool goout = false;
    log_msg("[DPK] AGC start S" + std::to_string(path) + "[" + std::to_string(kidx) +
            "] txagc=" + hex32(tmp_txagc));
    do {
      switch (step) {
        case kSyncDgain: {
          if (dpk_sync(path, kidx, error)) {
            tmp_txagc = kTxagcInval;
            goout = true;
            break;
          }
          if (!io_ok) return tmp_txagc;
          dgain = dpk_dgain_read();
          if (loss_only || limited_rxbb) step = kGainLossIdx;
          else step = kGainAdj;
          break;
        }
        case kGainAdj: {
          tmp_rxbb = static_cast<std::uint8_t>(rfr_field(path, RR_MOD, RR_MOD_M_RXBB));
          offset = dpk_dgain_mapping(dgain);
          const int next = static_cast<int>(tmp_rxbb) + static_cast<int>(offset);
          if (next > kRxbbUpper) {
            tmp_rxbb = static_cast<std::uint8_t>(kRxbbUpper);
            limited_rxbb = true;
          } else if (next < kRxbbLower) {
            tmp_rxbb = static_cast<std::uint8_t>(kRxbbLower);
            limited_rxbb = true;
          } else {
            tmp_rxbb = static_cast<std::uint8_t>(next);
          }
          rfw(path, RR_MOD, RR_MOD_M_RXBB, tmp_rxbb);
          log_msg("[DPK] Adjust RXBB (" + std::to_string(static_cast<int>(offset)) + ") = 0x" +
                  hex32(tmp_rxbb));
          if (offset != 0 || agc_cnt == 0) {
            if (cur_bw < 2) // band_width < RTW89_CHANNEL_WIDTH_80
              dpk_bypass_rxcfir(path, true);
            else
              dpk_lbk_rxiqk(path, error);
          }
          if (dgain > kDgainUpper || dgain < kDgainLower) step = kSyncDgain;
          else step = kGainLossIdx;
          ++agc_cnt;
          break;
        }
        case kGainLossIdx: {
          dpk_gainloss(path, kidx, error);
          tmp_gl_idx = dpk_gainloss_read();
          if ((tmp_gl_idx == 0 && dpk_pas_read(true)) || tmp_gl_idx > kGlCrit)
            step = kGlGtCriterion;
          else if (tmp_gl_idx == 0)
            step = kGlLtCriterion;
          else
            step = kSetTxGain;
          break;
        }
        case kGlGtCriterion: {
          if (tmp_txagc == kTxagcLower) {
            goout = true;
            log_msg("[DPK] Txagc@lower bound!!");
          } else {
            tmp_txagc = dpk_set_offset(path, 3);
          }
          step = kGainLossIdx;
          ++agc_cnt;
          break;
        }
        case kGlLtCriterion: {
          if (tmp_txagc == kTxagcUpper) {
            goout = true;
            log_msg("[DPK] Txagc@upper bound!!");
          } else {
            tmp_txagc = dpk_set_offset(path, -2);
          }
          step = kGainLossIdx;
          ++agc_cnt;
          break;
        }
        case kSetTxGain: {
          tmp_txagc = dpk_set_offset(path, static_cast<std::int8_t>(tmp_gl_idx));
          goout = true;
          ++agc_cnt;
          break;
        }
        default:
          goout = true;
          break;
      }
    } while (!goout && agc_cnt < kAgcAdjLmt && io_ok);
    log_msg("[DPK] Txagc / RXBB for DPK = " + hex32(tmp_txagc) + " / " + hex32(tmp_rxbb));
    return tmp_txagc;
  }

  // _dpk_set_mdpd_para (:2471-2497)
  void dpk_set_mdpd_para(std::uint8_t order) {
    switch (order) {
      case 0:
        wm32(R_LDL_NORM, B_LDL_NORM_OP, order);
        wm32(R_LDL_NORM, B_LDL_NORM_PN, 0x3);
        wm32(R_MDPK_SYNC, B_MDPK_SYNC_MAN, 0x1);
        break;
      case 1:
      case 2:
        wm32(R_LDL_NORM, B_LDL_NORM_OP, order);
        wc32(R_LDL_NORM, B_LDL_NORM_PN);
        wc32(R_MDPK_SYNC, B_MDPK_SYNC_MAN);
        break;
      default:
        log_msg("[DPK] Wrong MDPD order!!(" + hex32(order) + ")");
        break;
    }
  }

  // _dpk_idl_mpa (:2499-2506)
  void dpk_idl_mpa(std::uint8_t path, std::uint8_t kidx, std::string& error) {
    dpk_set_mdpd_para(0x0);
    dpk_table_select(path, kidx, 1);
    dpk_one_shot(path, kDpkIdMdpkIdl, error);
  }

  // _dpk_fill_result (:2508-2541)
  void dpk_fill_result(std::uint8_t path, std::uint8_t kidx, std::uint8_t gain, std::uint8_t txagc) {
    Rtw8852aRfkDpkInfo& d = stats.dpk;
    const std::uint16_t pwsf = 0x78;
    const std::uint8_t gs = 0x5B;
    const std::uint32_t p8 = static_cast<std::uint32_t>(path) << 8;
    wm32(R_COEF_SEL + p8, B_COEF_SEL_MDPD, kidx);
    d.bp[path][kidx].txagc_dpk = txagc;
    wm32(R_TXAGC_RFK + p8, 0x3Fu << ((gain << 3) + (kidx << 4)), txagc);
    d.bp[path][kidx].pwsf = pwsf;
    wm32(R_DPD_BND + p8 + (static_cast<std::uint32_t>(kidx) << 2), 0x1FFu << (gain << 4), pwsf);
    wm32(R_LOAD_COEF + p8, B_LOAD_COEF_MDPD, 0x1);
    wc32(R_LOAD_COEF + p8, B_LOAD_COEF_MDPD);
    d.bp[path][kidx].gs = gs;
    wm32(R_DPD_CH0A + p8 + (static_cast<std::uint32_t>(kidx) << 2), kMaskDword, 0x065B5B5Bu);
    wc32(R_DPD_V1 + p8, kMaskDword);
    wc32(R_MDPK_SYNC, B_MDPK_SYNC_SEL);
    log_msg("[DPK] Fill txagc/pwsf/gs = " + hex32(txagc) + "/" + hex32(pwsf) + "/" + hex32(gs));
  }

  // _dpk_reload_check (:2543-2568)
  bool dpk_reload_check(std::uint8_t path) {
    Rtw8852aRfkDpkInfo& d = stats.dpk;
    bool is_reload = false;
    for (std::uint8_t idx = 0; idx < 2; ++idx) {
      if (cur_band != d.bp[path][idx].band || cur_ch != d.bp[path][idx].ch) continue;
      wm32(R_COEF_SEL + (static_cast<std::uint32_t>(path) << 8), B_COEF_SEL_MDPD, idx);
      d.cur_idx[path] = idx;
      is_reload = true;
    }
    return is_reload;
  }

  // _dpk_main (:2570-2608)
  bool dpk_main(std::uint8_t path, std::uint8_t gain, std::string& error) {
    Rtw8852aRfkDpkInfo& d = stats.dpk;
    const std::uint8_t kidx = d.cur_idx[path];
    bool is_fail = false;
    log_msg("[DPK] ========= S" + std::to_string(path) + "[" + std::to_string(kidx) +
            "] DPK Start =========");
    rfw(path, RR_RSV1, RR_RSV1_RST, 0x0); // _rf_direct_cntrl(path, false)
    std::uint8_t txagc = dpk_set_tx_pwr(path);
    dpk_rf_setting(path, kidx);
    dpk_rx_dck(path);
    if (!io_ok) return true;
    dpk_kip_setting(path, kidx);
    dpk_manual_txcfir(path, true);
    txagc = dpk_agc(path, kidx, txagc, false, error);
    if (!io_ok) return true;
    if (txagc == 0xFF) is_fail = true;
    dpk_get_thermal(kidx, path);
    dpk_idl_mpa(path, kidx, error);
    rfw(path, RR_MOD, RR_MOD_MASK, RR_MOD_V_RX);
    dpk_fill_result(path, kidx, gain, txagc);
    dpk_manual_txcfir(path, false);
    d.bp[path][kidx].path_ok = is_fail ? 0 : 1;
    log_msg("[DPK] S" + std::to_string(path) + "[" + std::to_string(kidx) + "] DPK " +
            (is_fail ? "Check" : "Success"));
    return is_fail;
  }

  // _dpk_onoff (:2727-2740)
  void dpk_onoff(std::uint8_t path, bool off) {
    Rtw8852aRfkDpkInfo& d = stats.dpk;
    const std::uint8_t kidx = d.cur_idx[path];
    const std::uint8_t val = (d.is_dpk_enable && !off && d.bp[path][kidx].path_ok) ? 1 : 0;
    wm32(R_DPD_CH0A + (static_cast<std::uint32_t>(path) << 8) + (static_cast<std::uint32_t>(kidx) << 2),
         kMaskByte3, static_cast<std::uint32_t>(0x6 | val));
    log_msg("[DPK] S" + std::to_string(path) + "[" + std::to_string(kidx) + "] DPK " +
            ((d.is_dpk_enable && !off) ? "enable" : "disable") + " !!!");
  }

  // _dpk_cal_select (:2610-2679)
  void dpk_cal_select(bool force, std::string& error) {
    (void)force;
    Rtw8852aRfkDpkInfo& d = stats.dpk;
    static constexpr std::uint32_t bb_bak_regs[3] = {0x2344, 0x58F0, 0x78F0};
    static constexpr std::uint32_t rf_bak_regs[8] = {0xEF, 0xDE, 0x0, 0x1E, 0x2, 0x85, 0x90, 0x5};
    const std::uint32_t kip_reg[2] = {R_RXIQC, R_IQK_RES};
    std::uint32_t backup_bb_val[3] = {0, 0, 0};
    std::uint32_t backup_rf_val[2][8] = {{0}};
    std::uint32_t kip_bkup[2][2] = {{0}};
    bool reloaded[2] = {false, false};
    constexpr std::uint32_t kpath = kRfAb; // RF_AB
    if (d.is_dpk_reload_en) {
      for (std::uint8_t path = 0; path < 2; ++path) {
        if (!(kpath & (1u << path))) continue;
        reloaded[path] = dpk_reload_check(path);
        if (!reloaded[path] && d.bp[path][0].ch != 0)
          d.cur_idx[path] = static_cast<std::uint8_t>(!d.cur_idx[path]);
        else
          dpk_onoff(path, false);
      }
    } else {
      for (std::uint8_t path = 0; path < 2; ++path) d.cur_idx[path] = 0;
    }
    if (reloaded[0] && reloaded[1]) return;
    for (int i = 0; i < 3; ++i) rdm32(bb_bak_regs[i], kMaskDword, backup_bb_val[i]);
    for (std::uint8_t path = 0; path < 2; ++path) {
      if (!(kpath & (1u << path)) || reloaded[path]) continue;
      if (is_tssi_mode[path]) dpk_tssi_pause(path, true);
      for (int i = 0; i < 2; ++i) rdm32(kip_reg[i] + (static_cast<std::uint32_t>(path) << 8), kMaskDword, kip_bkup[path][i]);
      for (int i = 0; i < 8; ++i) rfrf(path, rf_bak_regs[i], backup_rf_val[path][i]);
      dpk_information(path);
    }
    if (!io_ok) return;
    dpk_bb_afe_setting();
    for (std::uint8_t path = 0; path < 2 && io_ok; ++path) {
      if (!(kpath & (1u << path)) || reloaded[path]) continue;
      const bool is_fail = dpk_main(path, 1, error);
      if (!io_ok) return;
      dpk_onoff(path, is_fail);
    }
    if (!io_ok) return;
    dpk_bb_afe_restore();
    for (int i = 0; i < 3; ++i) wm32(bb_bak_regs[i], kMaskDword, backup_bb_val[i]);
    for (std::uint8_t path = 0; path < 2; ++path) {
      if (!(kpath & (1u << path)) || reloaded[path]) continue;
      dpk_kip_restore(path);
      for (int i = 0; i < 2; ++i)
        wm32(kip_reg[i] + (static_cast<std::uint32_t>(path) << 8), kMaskDword, kip_bkup[path][i]);
      for (int i = 0; i < 8; ++i) rfw(path, rf_bak_regs[i], kRfRegMask, backup_rf_val[path][i]);
      if (is_tssi_mode[path]) dpk_tssi_pause(path, false);
    }
  }

  // _dpk_bypass_check (:2681-2698)
  bool dpk_bypass_check() const {
    if (options.fem_epa_2g && cur_band == 0) {
      log_msg("[DPK] Skip DPK due to 2G_ext_PA exist!!");
      return true;
    }
    if (options.fem_epa_5g && cur_band == 1) {
      log_msg("[DPK] Skip DPK due to 5G_ext_PA exist!!");
      return true;
    }
    return false;
  }
  // _dpk_force_bypass (:2700-2710)
  void dpk_force_bypass() {
    for (std::uint8_t path = 0; path < 2; ++path) dpk_onoff(path, true);
  }

  // rtw8852a_dpk (:3677-3693): btc notify START, stop_sch_tx, _wait_rx_mode,
  // is_dpk_enable=true, is_dpk_reload_en=false, _dpk(force=false), resume, btc STOP.
  bool dpk(std::string& error) {
    Rtw8852aRfkDpkInfo& d = stats.dpk;
    io_begin();
    log_msg("[DPK] ****** DPK Start (Ver: 0x10, RF_para: 34) ******");
    // NO-OP: btc notify START, rtw89_chip_stop_sch_tx(phy0, ALL)
    if (!wait_rx_mode(kRfAb, error)) {
      error = "rtw8852a_dpk: _wait_rx_mode: " + error;
      io_ok = true;
      return false;
    }
    d.is_dpk_enable = true;
    d.is_dpk_reload_en = false;
    if (dpk_bypass_check())
      dpk_force_bypass();
    else
      dpk_cal_select(false, error);
    if (!io_ok) {
      error = "rtw8852a_dpk: " + io_error;
      io_ok = true;
      return false;
    }
    // NO-OP: rtw89_chip_resume_sch_tx(phy0, tx_en), btc notify STOP
    d.done = true;
    stats.channel_dpk_done = true;
    log_msg("[DPK] ****** DPK finish (is_dpk_enable=1, cur_idx A/B=" +
            std::to_string(d.cur_idx[0]) + "/" + std::to_string(d.cur_idx[1]) +
            ", path_ok A/B=" + std::to_string(d.bp[0][d.cur_idx[0]].path_ok) + "/" +
            std::to_string(d.bp[1][d.cur_idx[1]].path_ok) +
            ", txagc_dpk A/B=" + hex32(d.bp[0][d.cur_idx[0]].txagc_dpk) + "/" +
            hex32(d.bp[1][d.cur_idx[1]].txagc_dpk) +
            ", pwsf A/B=" + hex32(d.bp[0][d.cur_idx[0]].pwsf) + "/" +
            hex32(d.bp[1][d.cur_idx[1]].pwsf) + ") ******");
    return true;
  }

  // ---- public stages ------------------------------------------------------
  bool run_init(std::string& error) {
    timeouts.clear();
    // rtw8852a_rfk_init (rtw8852a.c:1486-1494)
    is_tssi_mode[0] = false;
    is_tssi_mode[1] = false;
    if (options.init_rck) {
      if (!rck(error)) {
        error = "rtw8852a_rfk_init: rtw8852a_rck: " + error;
        log_msg("ERROR: " + error);
        return false;
      }
    } else {
      log_msg("init: rck skipped by option");
    }
    if (options.init_dack) {
      if (!dac_cal(error)) {
        error = "rtw8852a_rfk_init: rtw8852a_dack(_dac_cal): " + error;
        log_msg("ERROR: " + error);
        return false;
      }
    } else {
      log_msg("init: dack skipped by option");
    }
    if (options.init_rx_dck) {
      if (!rx_dck(true, error)) {
        error = "rtw8852a_rfk_init: rtw8852a_rx_dck(true): " + error;
        log_msg("ERROR: " + error);
        return false;
      }
    } else {
      log_msg("init: rx_dck skipped by option");
    }
    if (!finish_timeouts("rtw8852a_rfk_init", error)) {
      log_msg("ERROR: " + error);
      return false;
    }
    log_msg("init complete: rck=" + std::string(stats.rck_done ? "yes" : "no") +
            " dack=" + std::string(stats.dack.dack_done ? "yes" : "no") +
            " rx_dck_runs=" + std::to_string(stats.rx_dck_runs) +
            " poll_timeouts=" + std::to_string(stats.poll_timeouts) +
            " bb_rw=" + std::to_string(stats.bb_reads) + "/" + std::to_string(stats.bb_writes) +
            " rf_rw=" + std::to_string(stats.rf_reads) + "/" + std::to_string(stats.rf_writes));
    return true;
  }

  // Derive the current channel context from the hardware.  rfk_channel() has
  // no rtw89_chan argument; after phy->set_channel() the tuned channel lives in
  // RF RR_CFGCH on path A (rtw8852a_ch_setting/bw_setting, rtw8852a.c:964-1160):
  //   bits[7:0]  channel
  //   bits[16], bit[8] set for central_ch > 14 (5G) -> CFGCH_BAND1/BAND0
  //   bits[11:10] 0b11=20M, 0b10=40M, 0b01=80M
  // Only 2.4G/5G 20/40/80M can be represented; Rtw8852aPhy::set_channel today
  // accepts 20 MHz only, so in practice band=2G, bw=20M.
  bool read_chan_info(std::string& error) {
    std::uint32_t cfg = 0;
    std::string e;
    if (!rf_read(kPathA, RR_CFGCH, kRfRegMask, cfg, e)) {
      error = "derive channel context from RF RR_CFGCH: " + e;
      return false;
    }
    cur_ch = static_cast<std::uint8_t>(cfg & 0xFFu);
    cur_band = (cfg & 0x00010100u) != 0 ? 1 : 0; // RR_CFGCH_BAND1|BAND0 -> 5G
    const std::uint32_t bwbits = (cfg >> 10) & 0x3u;
    cur_bw = bwbits == 2 ? 1 : (bwbits == 1 ? 2 : 0);
    // enum rtw89_subband: RTW89_CH_2G=0; 5G band1=1 (ch 36-64), band3=3
    // (ch 100-144), band4=4 (ch 149-177).
    if (cur_band == 0) cur_subband = 0;
    else if (cur_ch <= 64) cur_subband = 1;
    else if (cur_ch <= 144) cur_subband = 3;
    else cur_subband = 4;
    log_msg("channel: RF RR_CFGCH pathA=" + hex20(cfg) + " -> band=" +
            std::string(cur_band == 0 ? "2G" : (cur_band == 1 ? "5G" : "?")) + " bw=" +
            std::string(cur_bw == 0 ? "20M" : (cur_bw == 1 ? "40M" : "80M")) + " ch=" +
            std::to_string(cur_ch));
    return true;
  }

  bool run_channel(std::string& error) {
    timeouts.clear();
    ++stats.channel_calls;
    // rtw8852a_rfk_channel (rtw8852a.c:1496-1512):
    //   rx_dck(phy0, true) -> iqk(phy0) -> tssi(phy0) -> dpk(phy0)
    log_msg("channel: rtw8852a_rfk_channel sequence starting (rx_dck -> iqk -> tssi -> dpk)");
    if (options.channel_rx_dck) {
      if (!rx_dck(true, error)) {
        error = "rtw8852a_rfk_channel: rtw8852a_rx_dck(true): " + error;
        log_msg("ERROR: " + error);
        return false;
      }
      stats.channel_rx_dck_done = true;
    } else {
      log_msg("channel: rx_dck skipped by option");
    }
    // rtw8852a_iqk (rtw8852a_rfk.c:3641-3653)
    if (options.channel_iqk) {
      if (!read_chan_info(error)) {
        error = "rtw8852a_rfk_channel: " + error;
        log_msg("ERROR: " + error);
        return false;
      }
      if (!iqk(error)) {
        error = "rtw8852a_rfk_channel: " + error;
        log_msg("ERROR: " + error);
        return false;
      }
      stats.channel_iqk_done = true;
      log_msg("channel: rtw8852a_iqk complete (times=" +
              std::to_string(stats.iqk.iqk_times) + " tx_fail A/B=" +
              std::to_string(stats.iqk.iqk_tx_fail[0][0]) + "/" +
              std::to_string(stats.iqk.iqk_tx_fail[0][1]) + " rx_fail A/B=" +
              std::to_string(stats.iqk.iqk_rx_fail[0][0]) + "/" +
              std::to_string(stats.iqk.iqk_rx_fail[0][1]) + ")");
    } else {
      log_msg("channel: iqk skipped by option");
    }
    // rtw8852a_tssi (rtw8852a_rfk.c:3700-3729): needs the factory TSSI
    // calibration; skipped (with a warning) when it was not supplied.
    if (options.channel_tssi) {
      if (tssi_calib.valid) {
        if (!tssi(error)) {
          error = "rtw8852a_rfk_channel: " + error;
          log_msg("ERROR: " + error);
          return false;
        }
        log_msg("channel: rtw8852a_tssi complete (TSSI enabled, tmeter/de/slope/pak programmed)");
      } else {
        log_msg("WARNING: channel: rtw8852a_tssi skipped: no TSSI factory calibration supplied "
                "(call rtw8852a_rfk_channel(..., state) or set_tssi_calib())");
      }
    } else {
      log_msg("channel: tssi skipped by option");
    }
    // rtw8852a_dpk (rtw8852a_rfk.c:3677-3693): PA digital predistortion.  Runs
    // after TSSI (is_tssi_mode true -> DPK pauses/resumes TSSI per path).
    if (options.channel_dpk) {
      if (!dpk(error)) {
        error = "rtw8852a_rfk_channel: " + error;
        log_msg("ERROR: " + error);
        return false;
      }
      log_msg("channel: rtw8852a_dpk complete");
    } else {
      log_msg("channel: dpk skipped by option");
    }
    if (!finish_timeouts("rtw8852a_rfk_channel", error)) {
      log_msg("ERROR: " + error);
      return false;
    }
    log_msg("channel complete: rx_dck_runs=" + std::to_string(stats.rx_dck_runs) +
            " iqk_times=" + std::to_string(stats.iqk.iqk_times) +
            " tssi_done=" + std::string(stats.tssi.tssi_done ? "yes" : "no") +
            " tssi_mode=" + std::to_string(stats.tssi.is_tssi_mode[0]) + "/" +
            std::to_string(stats.tssi.is_tssi_mode[1]) +
            " dpk_done=" + std::string(stats.dpk.done ? "yes" : "no") +
            " poll_timeouts=" + std::to_string(stats.poll_timeouts));
    return true;
  }
};

// ---------------------------------------------------------------------------
// Rtw8852aRfk public surface
// ---------------------------------------------------------------------------
Rtw8852aRfk::Rtw8852aRfk(Rtw8852aPhy& phy, RegProxy& proxy, Logger log)
    : impl_(std::make_unique<Impl>(phy, proxy, std::move(log))) {}
Rtw8852aRfk::~Rtw8852aRfk() = default;

void Rtw8852aRfk::set_options(const Rtw8852aRfkOptions& options) {
  impl_->options = options;
}
const Rtw8852aRfkOptions& Rtw8852aRfk::options() const { return impl_->options; }
void Rtw8852aRfk::set_tssi_calib(const Rtw8852aRfkTssiCalib& calib) {
  impl_->tssi_calib = calib;
}
const Rtw8852aRfkTssiCalib& Rtw8852aRfk::tssi_calib() const { return impl_->tssi_calib; }

bool Rtw8852aRfk::init(std::string& error) {
  error.clear();
  return impl_->run_init(error);
}
bool Rtw8852aRfk::channel(std::string& error) {
  error.clear();
  return impl_->run_channel(error);
}
const Rtw8852aRfkStats& Rtw8852aRfk::stats() const { return impl_->stats; }

std::string Rtw8852aRfk::describe_status() const {
  const Rtw8852aRfkStats& s = impl_->stats;
  const Rtw8852aRfkDackInfo& d = s.dack;
  std::string out;
  auto add = [&](const std::string& line) { out += line; out += '\n'; };
  add("rtw8852a-rfk: partial host RFK (RCK + DACK + RX DCK); IQK/TSSI/DPK/TSSI-scan not ported");
  add("  ops: bb_reads=" + std::to_string(s.bb_reads) + " bb_writes=" + std::to_string(s.bb_writes) +
      " rf_reads=" + std::to_string(s.rf_reads) + " rf_writes=" + std::to_string(s.rf_writes) +
      " table_runs=" + std::to_string(s.table_executions) + " table_defs=" +
      std::to_string(s.table_defs) + " delay_us=" + std::to_string(s.delay_us));
  add("  timeouts=" + std::to_string(s.poll_timeouts) + " rck_done=" + (s.rck_done ? "yes" : "no") +
      " rck_timeout A=" + (s.rck_timeout[0] ? "yes" : "no") + " B=" + (s.rck_timeout[1] ? "yes" : "no"));
  add("  dack_done=" + std::string(d.dack_done ? "yes" : "no") + " dack_cnt=" +
      std::to_string(d.dack_cnt) + " addck_timeout A=" + (d.addck_timeout[0] ? "yes" : "no") +
      " B=" + (d.addck_timeout[1] ? "yes" : "no") + " msbk_timeout A=" +
      (d.msbk_timeout[0] ? "yes" : "no") + " B=" + (d.msbk_timeout[1] ? "yes" : "no") +
      " dadck_timeout A=" + (d.dadck_timeout[0] ? "yes" : "no") + " B=" +
      (d.dadck_timeout[1] ? "yes" : "no"));
  for (int p = 0; p < 2; ++p) {
    char buf[160]{};
    std::snprintf(buf, sizeof(buf),
                  "  dack S%d: addck I=%u Q=%u dadck I=%u Q=%u biask I=%u Q=%u msbk I=%02x.. Q=%02x..",
                  p, static_cast<unsigned>(d.addck_d[p][0]), static_cast<unsigned>(d.addck_d[p][1]),
                  static_cast<unsigned>(d.dadck_d[p][0]), static_cast<unsigned>(d.dadck_d[p][1]),
                  static_cast<unsigned>(d.biask_d[p][0]), static_cast<unsigned>(d.biask_d[p][1]),
                  static_cast<unsigned>(d.msbk_d[p][0][0]), static_cast<unsigned>(d.msbk_d[p][1][0]));
    add(buf);
  }
  add("  rx_dck_runs=" + std::to_string(s.rx_dck_runs) + " wait_rx_timeouts=" +
      std::to_string(s.rx_dck_wait_rx_timeouts) + " channel_calls=" +
      std::to_string(s.channel_calls) + " channel_rx_dck_done=" +
      (s.channel_rx_dck_done ? "yes" : "no"));
  add("  iqk_done=" + std::string(s.channel_iqk_done ? "yes" : "no") + " iqk_times=" +
      std::to_string(s.iqk.iqk_times) + " tssi_done=" +
      std::string(s.tssi.tssi_done ? "yes" : "no") + " channel_tssi_done=" +
      std::string(s.channel_tssi_done ? "yes" : "no") + " dpk_done=" +
      std::string(s.dpk.done ? "yes" : "no") + " channel_dpk_done=" +
      std::string(s.channel_dpk_done ? "yes" : "no"));
  add("  dpk: cur_idx A/B=" + std::to_string(s.dpk.cur_idx[0]) + "/" +
      std::to_string(s.dpk.cur_idx[1]) + " path_ok A/B=" +
      std::to_string(s.dpk.bp[0][s.dpk.cur_idx[0]].path_ok) + "/" +
      std::to_string(s.dpk.bp[1][s.dpk.cur_idx[1]].path_ok) + " txagc_dpk A/B=0x" +
      hex32(s.dpk.bp[0][s.dpk.cur_idx[0]].txagc_dpk) + "/0x" +
      hex32(s.dpk.bp[1][s.dpk.cur_idx[1]].txagc_dpk) + " pwsf A/B=0x" +
      hex32(s.dpk.bp[0][s.dpk.cur_idx[0]].pwsf) + "/0x" +
      hex32(s.dpk.bp[1][s.dpk.cur_idx[1]].pwsf) + " dc_i A/B=" +
      std::to_string(s.dpk.dc_i[0][0]) + "/" + std::to_string(s.dpk.dc_i[1][0]) +
      " dc_q A/B=" + std::to_string(s.dpk.dc_q[0][0]) + "/" + std::to_string(s.dpk.dc_q[1][0]));
  return out;
}

// ---------------------------------------------------------------------------
// Free functions
// ---------------------------------------------------------------------------
bool rtw8852a_rfk_init(Rtw8852aPhy& phy, RegProxy& proxy, const Logger& log,
                       std::string& error) {
  Rtw8852aRfk rfk(phy, proxy, log);
  return rfk.init(error);
}

bool rtw8852a_rfk_channel(Rtw8852aPhy& phy, RegProxy& proxy, const Logger& log,
                          std::string& error) {
  Rtw8852aRfk rfk(phy, proxy, log);
  return rfk.channel(error);
}

Rtw8852aRfkTssiCalib rtw8852a_rfk_tssi_calib_from_efuse(const EfuseFields& efuse,
                                                        const PhycapFields& phycap) {
  Rtw8852aRfkTssiCalib c;
  c.valid = true;
  for (std::size_t p = 0; p < 2; ++p) {
    for (std::size_t i = 0; i < 6; ++i) c.tssi_cck[p][i] = static_cast<std::int8_t>(efuse.tssi[p].cck[i]);
    for (std::size_t i = 0; i < 19; ++i) c.tssi_mcs[p][i] = static_cast<std::int8_t>(efuse.tssi[p].mcs[i]);
    for (std::size_t i = 0; i < 8; ++i) c.tssi_trim[p][i] = static_cast<std::int8_t>(phycap.tssi_trim[p][i]);
    c.thermal[p] = efuse.thermal[p];
  }
  return c;
}

bool rtw8852a_rfk_channel(Rtw8852aPhy& phy, RegProxy& proxy, const Logger& log,
                          std::string& error, const Rtw8852aRfkTssiCalib& tssi_calib) {
  Rtw8852aRfk rfk(phy, proxy, log);
  rfk.set_tssi_calib(tssi_calib);
  return rfk.channel(error);
}

bool rtw8852a_rfk_channel(Rtw8852aPhy& phy, RegProxy& proxy, const Logger& log,
                          std::string& error, const EarlyState& state) {
  return rtw8852a_rfk_channel(phy, proxy, log, error,
                              rtw8852a_rfk_tssi_calib_from_efuse(state.efuse, state.phycap_fields));
}

bool rtw8852a_rfk_channel_rx_only(Rtw8852aPhy& phy, RegProxy& proxy,
                                  const Logger& log, std::string& error) {
  Rtw8852aRfk rfk(phy, proxy, log);
  Rtw8852aRfkOptions options = rfk.options();
  options.channel_rx_dck = true;
  options.channel_iqk = false;
  options.channel_tssi = false;
  options.channel_dpk = false;
  rfk.set_options(options);
  return rfk.channel(error);
}

// ---------------------------------------------------------------------------
// Table access + offline selftest
// ---------------------------------------------------------------------------
std::span<const Rtw8852aRfkTable> rtw8852a_rfk_tables() {
  return std::span<const Rtw8852aRfkTable>(rfk::kAllRfkTables, rfk::kAllRfkTablesCount);
}

const Rtw8852aRfkTable* rtw8852a_rfk_find_table(std::string_view name) {
  for (const auto& table : rtw8852a_rfk_tables()) {
    if (table.name != nullptr && name == table.name) return &table;
  }
  return nullptr;
}

bool rtw8852a_rfk_selftest(std::string& error) {
  error.clear();
  auto fail = [&](const std::string& why) {
    error = "rtw8852a_rfk_selftest: " + why;
    return false;
  };
  const auto tables = rtw8852a_rfk_tables();
  std::uint32_t total = 0;
  std::uint32_t n_wrf = 0, n_wm = 0, n_ws = 0, n_wc = 0, n_delay = 0;
  for (std::size_t ti = 0; ti < tables.size(); ++ti) {
    const Rtw8852aRfkTable& t = tables[ti];
    if (t.name == nullptr || t.defs == nullptr || t.size == 0)
      return fail("table #" + std::to_string(ti) + " is empty");
    for (std::size_t tj = 0; tj < tables.size(); ++tj) {
      if (tj != ti && std::string_view(tables[tj].name) == t.name)
        return fail("duplicate table name " + std::string(t.name));
    }
    for (std::uint32_t i = 0; i < t.size; ++i) {
      const Rtw8852aRfkDef& d = t.defs[i];
      ++total;
      const std::string where = std::string(t.name) + "[" + std::to_string(i) + "]";
      switch (d.flag) {
        case kWrf: {
          ++n_wrf;
          if (d.path > 1) return fail(where + " WRF path out of range");
          if ((d.addr & ~0xFFu) != 0) return fail(where + " WRF addr is not 8-bit");
          if (d.mask == 0 || (d.mask & ~kRfRegMask) != 0)
            return fail(where + " WRF mask invalid");
          const unsigned shift = static_cast<unsigned>(std::countr_zero(d.mask));
          if (((d.data << shift) & ~d.mask) != 0) return fail(where + " WRF data outside mask");
          break;
        }
        case kWm: {
          ++n_wm;
          if ((d.addr & 3u) != 0) return fail(where + " WM addr unaligned");
          if (d.addr >= kPhyCrBase) return fail(where + " WM addr already has cr_base");
          if (d.mask == 0) return fail(where + " WM mask zero");
          const unsigned shift = static_cast<unsigned>(std::countr_zero(d.mask));
          if (((d.data << shift) & ~d.mask) != 0) return fail(where + " WM data outside mask");
          break;
        }
        case kWs:
        case kWc: {
          if (d.flag == kWs) ++n_ws; else ++n_wc;
          if ((d.addr & 3u) != 0) return fail(where + " WS/WC addr unaligned");
          if (d.addr >= kPhyCrBase) return fail(where + " WS/WC addr already has cr_base");
          if (d.mask == 0) return fail(where + " WS/WC mask zero");
          if (d.data != 0) return fail(where + " WS/WC carries data");
          break;
        }
        case kDelay: {
          ++n_delay;
          if (d.addr != 0 || d.mask != 0 || d.path != 0) return fail(where + " DELAY has stray fields");
          if (d.data == 0 || d.data > 1000) return fail(where + " DELAY out of range");
          break;
        }
        default:
          return fail(where + " unknown flag " + std::to_string(static_cast<unsigned>(d.flag)));
      }
    }
  }
  if (tables.size() != 74) return fail("expected 74 tables, got " + std::to_string(tables.size()));
  if (total != 1232) return fail("expected 1232 defs, got " + std::to_string(total));
  if (rfk::kAllRfkTablesCount != tables.size() || rfk::kAllRfkDefsCount != total)
    return fail("generated counters disagree with the table walk");
  if (n_wm != 1002 || n_ws != 116 || n_wc != 98 || n_wrf != 6 || n_delay != 10)
    return fail("flag histogram differs from upstream: WM=" + std::to_string(n_wm) +
                " WS=" + std::to_string(n_ws) + " WC=" + std::to_string(n_wc) +
                " WRF=" + std::to_string(n_wrf) + " DELAY=" + std::to_string(n_delay));

  // Per-table counts for every table used by RCK/DACK/RXDCK (and their order).
  struct Expect { const char* name; std::uint32_t size; };
  constexpr Expect kExpect[] = {
      {"rtw8852a_rfk_afe_init_defs", 8},
      {"rtw8852a_rfk_dack_reload_defs_a", 6},
      {"rtw8852a_rfk_dack_reload_defs_b", 6},
      {"rtw8852a_rfk_check_addc_defs_a", 6},
      {"rtw8852a_rfk_check_addc_defs_b", 6},
      {"rtw8852a_rfk_addck_reset_defs_a", 10},
      {"rtw8852a_rfk_addck_trigger_defs_a", 5},
      {"rtw8852a_rfk_addck_restore_defs_a", 5},
      {"rtw8852a_rfk_addck_reset_defs_b", 8},
      {"rtw8852a_rfk_addck_trigger_defs_b", 5},
      {"rtw8852a_rfk_addck_restore_defs_b", 5},
      {"rtw8852a_rfk_check_dadc_defs_f_a", 7},
      {"rtw8852a_rfk_check_dadc_defs_f_b", 7},
      {"rtw8852a_rfk_check_dadc_defs_r_a", 4},
      {"rtw8852a_rfk_check_dadc_defs_r_b", 4},
      {"rtw8852a_rfk_dack_defs_f_a", 20},
      {"rtw8852a_rfk_dack_defs_m_a", 4},
      {"rtw8852a_rfk_dack_defs_r_a", 5},
      {"rtw8852a_rfk_dack_defs_f_b", 20},
      {"rtw8852a_rfk_dack_defs_m_b", 4},
      {"rtw8852a_rfk_dack_defs_r_b", 5},
      // IQK non-dbcc register tables
      {"rtw8852a_rfk_iqk_set_defs_nondbcc_path01", 34},
      {"rtw8852a_rfk_iqk_restore_defs_nondbcc_path01", 20},
      // TSSI tables used by rtw8852a_tssi()
      {"rtw8852a_tssi_sys_defs", 30},
      {"rtw8852a_tssi_enable_defs_a", 7},
      {"rtw8852a_tssi_enable_defs_b", 7},
      {"rtw8852a_tssi_disable_defs", 4},
      // DPK tables used by _dpk_bb_afe_* / _dpk_lbk_rxiqk / _dpk_pas_read
      {"rtw8852a_rfk_dpk_bb_afe_sf_defs_a", 15},
      {"rtw8852a_rfk_dpk_bb_afe_sr_defs_a", 9},
      {"rtw8852a_rfk_dpk_bb_afe_sf_defs_b", 15},
      {"rtw8852a_rfk_dpk_bb_afe_sr_defs_b", 9},
      {"rtw8852a_rfk_dpk_bb_afe_s_defs_ab", 32},
      {"rtw8852a_rfk_dpk_bb_afe_r_defs_a", 14},
      {"rtw8852a_rfk_dpk_bb_afe_r_defs_b", 14},
      {"rtw8852a_rfk_dpk_bb_afe_r_defs_ab", 19},
      {"rtw8852a_rfk_dpk_lbk_rxiqk_defs_f", 7},
      {"rtw8852a_rfk_dpk_lbk_rxiqk_defs_r", 9},
      {"rtw8852a_rfk_dpk_pas_read_defs", 3},
  };
  for (const auto& e : kExpect) {
    const Rtw8852aRfkTable* t = rtw8852a_rfk_find_table(e.name);
    if (t == nullptr) return fail(std::string("missing table ") + e.name);
    if (t->size != e.size)
      return fail(std::string(e.name) + " has " + std::to_string(t->size) + " defs, expected " +
                  std::to_string(e.size));
  }

  // Spot values from upstream (guards against a shifted parse).
  auto def_at = [&](const char* name, std::uint32_t i) -> const Rtw8852aRfkDef* {
    const Rtw8852aRfkTable* t = rtw8852a_rfk_find_table(name);
    return (t != nullptr && i < t->size) ? &t->defs[i] : nullptr;
  };
  {
    const Rtw8852aRfkDef* d = def_at("rtw8852a_rfk_afe_init_defs", 0);
    if (!d || d->flag != kWc || d->addr != 0x12EC || d->mask != 0x00008000u)
      return fail("afe_init_defs[0] mismatch (expect WC 0x12ec 0x8000)");
    d = def_at("rtw8852a_rfk_afe_init_defs", 1);
    if (!d || d->flag != kWs || d->addr != 0x12EC || d->mask != 0x00008000u)
      return fail("afe_init_defs[1] mismatch (expect WS 0x12ec 0x8000)");
    d = def_at("rtw8852a_rfk_dack_defs_f_a", 19);
    if (!d || d->flag != kDelay || d->data != 1)
      return fail("dack_defs_f_a[19] mismatch (expect DELAY 1)");
    d = def_at("rtw8852a_rfk_addck_trigger_defs_a", 3);
    if (!d || d->flag != kDelay || d->data != 1)
      return fail("addck_trigger_defs_a[3] mismatch (expect DELAY 1)");
    d = def_at("rtw8852a_rfk_check_dadc_defs_f_a", 6);
    if (!d || d->flag != kWrf || d->path != 0 || d->addr != 0x8F || d->mask != 0x02000u ||
        d->data != 1)
      return fail("check_dadc_defs_f_a[6] mismatch (expect WRF 0 0x8f 0x2000 1)");
    d = def_at("rtw8852a_rfk_dack_defs_r_b", 4);
    if (!d || d->flag != kWs || d->addr != 0x32A0 || d->mask != 0x00007000u)
      return fail("dack_defs_r_b[4] mismatch (expect WS 0x32a0 0x7000)");
  }

  // Register constants used by the ported functions (reg.h).
  using namespace rfk::reg;
  if (R_S0_RXDC2 != 0x12D8u || R_S1_RXDC2 != 0x32D8u || R_S0_ADDCK != 0x1E00u ||
      R_DBG32_D != 0x1730u || R_ANAPAR != 0x032Cu || R_P0_RXCK != 0x12A0u ||
      R_P0_NRBW != 0x12B8u || R_S0_DACKI != 0x5E00u || R_S1_DACKQ != 0x7E50u)
    return fail("BB register address constants disagree with reg.h");
  if (B_S0_RXDC2_SEL != 0x00000300u || B_S0_RXDC2_Q2 != 0x0000000Fu ||
      B_S0_RXDC2_MEN != 0x00000030u || B_S0_RXDC_I != 0x03FF0000u ||
      B_S0_RXDC_Q != 0xFC000000u || B_P0_RXCK_ON != 0x00080000u ||
      B_ANAPAR_ADCCLK != 0x40000000u || B_ANAPAR_FLTRST != 0x00400000u ||
      B_ANAPAR_CRXBB != 0x00070000u)
    return fail("BB field masks disagree with reg.h");
  if (RR_MOD != 0x00u || RR_MOD_MASK != 0x000F0000u || RR_MOD_V_RX != 0x3u ||
      RR_RSV1 != 0x05u || RR_RCKC != 0x1Bu || RR_RCKC_CA != 0x00007C00u ||
      RR_RCKO != 0x1Du || RR_RCKO_OFF != 0x00003E00u || RR_RFC != 0xF0u ||
      RR_RFC_CKEN != 0x2u || RR_DCK != 0x92u || RR_DCK_FINE != 0x2u ||
      RR_DCK_LV != 0x1u || RR_DCK1 != 0x93u || RR_DCK1_SEL != 0x8u ||
      RR_DCK2 != 0x94u || RR_DCK2_CYCLE != 0xFCu)
    return fail("RF constants disagree with reg.h");

  // Lookup helper must find the first and last upstream table.
  if (rtw8852a_rfk_find_table("rtw8852a_tssi_sys_defs") == nullptr ||
      rtw8852a_rfk_find_table("rtw8852a_rfk_iqk_restore_defs_dbcc_path1") == nullptr ||
      rtw8852a_rfk_find_table("no_such_table") != nullptr)
    return fail("table lookup helper failed");
  return true;
}

} // namespace rtw89::ax
