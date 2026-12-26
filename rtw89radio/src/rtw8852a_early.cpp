// SPDX-License-Identifier: GPL-2.0-only
// RTL8852A (AX) early bring-up implementation; see rtw8852a_early.h for the
// API contract and the upstream reference lines (research/linux-8852a/linux).
#include "rtw8852a_early.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <iomanip>
#include <map>
#include <sstream>
#include <thread>
#include <utility>
#include <vector>

namespace rtw89::ax {
namespace {

// ---------------------------------------------------------------------------
// Small formatting helpers (shared by logs, errors and the selftest report).
// ---------------------------------------------------------------------------
std::string hex_u32(uint32_t value, int min_width = 0) {
    std::ostringstream out;
    out << "0x" << std::hex << std::setfill('0');
    if (min_width > 0) out << std::setw(min_width);
    out << value;
    return out.str();
}

std::string hex_bytes(std::span<const uint8_t> bytes) {
    static constexpr char kDigits[] = "0123456789abcdef";
    std::string out;
    out.reserve(bytes.size() * 2);
    for (const uint8_t byte : bytes) {
        out.push_back(kDigits[(byte >> 4) & 0x0F]);
        out.push_back(kDigits[byte & 0x0F]);
    }
    return out;
}

} // namespace

// ===========================================================================
// Power sequence interpreter (mac.c:1249-1341)
// ===========================================================================
namespace detail {

void sleep_micros(uint64_t microseconds) {
    std::this_thread::sleep_for(std::chrono::microseconds(microseconds));
}

struct PowerRunStats {
    int writes = 0;
    int polls = 0;
    int delays = 0;
    int skipped = 0;
};

// `failed()` only exists on the real RegProxy (sticky IO error flag); the
// offline fake register file has no notion of failure.
bool proxy_failed(RegProxy& proxy) { return proxy.failed(); }
template <class Proxy>
bool proxy_failed(Proxy&) {
    return false;
}

// Generic form of rtw89_mac_sub_pwr_seq.  Proxy needs read8(uint32_t)->uint8_t
// and write8(uint32_t, uint8_t)->bool; RegProxy and the selftest's FakeProxy
// both qualify.  `delay` receives microseconds so tests stay instantaneous.
template <class Proxy>
bool run_power_sequence_impl(Proxy& proxy, std::span<const PowerCfg> seq, uint8_t cv,
                             uint8_t intf_msk, const std::function<void(uint64_t)>& delay,
                             const Logger& log, std::string& error, PowerRunStats* stats = nullptr) {
    // mac.c:1332: BIT(rtwdev->hal.cv) tested against cfg->cv_msk.
    const uint32_t cv_bit = cv < 32 ? (1u << cv) : 0u;
    for (const PowerCfg& cfg : seq) {
        // mac.c:1277: loop stops at PWR_CMD_END.
        if (cfg.cmd == reg::PWR_CMD_END) return true;

        // mac.c:1279-1281: skip entries for other interfaces / CVs.
        if ((cfg.intf_msk & intf_msk) == 0 ||
            (static_cast<uint32_t>(cfg.cv_msk) & cv_bit) == 0) {
            if (stats) ++stats->skipped;
            continue;
        }

        switch (cfg.cmd) {
        case reg::PWR_CMD_WRITE: {
            // mac.c:1284-1296: 8-bit read-modify-write at the raw byte address.
            uint32_t addr = cfg.addr;
            if (cfg.base == reg::PWR_BASE_SDIO) addr |= reg::SDIO_LOCAL_BASE_ADDR;
            const uint8_t old = proxy.read8(addr);
            if (proxy_failed(proxy)) {
                error = "power sequence: read8(" + hex_u32(addr) + ") failed";
                return false;
            }
            const uint8_t next = static_cast<uint8_t>((old & ~cfg.msk) | (cfg.val & cfg.msk));
            if (!proxy.write8(addr, next)) {
                error = "power sequence: write8(" + hex_u32(addr) + ", " + hex_u32(next, 2) + ") failed";
                return false;
            }
            if (stats) ++stats->writes;
            break;
        }
        case reg::PWR_CMD_POLL: {
            // mac.c:1249-1268 pwr_cmd_poll: read_poll_timeout(rtw89_read8, val,
            // !((val ^ cfg->val) & cfg->msk), 1000, 1000 * PWR_POLL_CNT, false).
            // Modelled as: immediate first read, then at most PWR_POLL_CNT
            // (2000) reads 1 ms apart => 2 s budget on timeout.
            uint32_t addr = cfg.addr;
            // Upstream compares cfg->base against PWR_INTF_MSK_SDIO (== 1 ==
            // PWR_BASE_USB) here; kept literally.  No POLL entry in the 8852A
            // tables has base != PWR_BASE_MAC, so this never fires for them.
            if (cfg.base == reg::PWR_INTF_MSK_SDIO) addr |= reg::SDIO_LOCAL_BASE_ADDR;
            bool matched = false;
            uint8_t poll_val = 0;
            for (int attempt = 0; attempt < reg::PWR_POLL_CNT; ++attempt) {
                poll_val = proxy.read8(addr);
                if (proxy_failed(proxy)) {
                    error = "power sequence: poll read8(" + hex_u32(addr) + ") failed";
                    return false;
                }
                if (((poll_val ^ cfg.val) & cfg.msk) == 0) {
                    matched = true;
                    break;
                }
                delay(reg::PWR_POLL_SLEEP_US);
            }
            if (!matched) {
                // mac.c:1264-1268 warning text, then -EBUSY.
                std::ostringstream out;
                out << "[ERR] Polling timeout; [ERR] addr: " << hex_u32(addr) << ", " << hex_u32(cfg.addr)
                    << "; [ERR] val: " << hex_u32(poll_val, 2) << ", " << hex_u32(cfg.val, 2)
                    << " (msk " << hex_u32(cfg.msk, 2) << ")";
                error = out.str();
                if (log) log("rtw8852a: " + error);
                return false;
            }
            if (stats) ++stats->polls;
            break;
        }
        case reg::PWR_CMD_DELAY: {
            // mac.c:1300-1303: val == PWR_DELAY_US -> udelay(addr), else
            // fsleep(addr * 1000) (ms).
            if (cfg.val == reg::PWR_DELAY_US) {
                delay(cfg.addr);
            } else {
                delay(static_cast<uint64_t>(cfg.addr) * 1000u);
            }
            if (stats) ++stats->delays;
            break;
        }
        default:
            // mac.c:1305-1306: -EINVAL.
            error = "power sequence: unsupported command " + std::to_string(cfg.cmd) +
                    " at " + hex_u32(cfg.addr);
            return false;
        }
    }
    return true; // a table that runs out without END simply finishes (upstream for-loop)
}

} // namespace detail

bool run_power_sequence(RegProxy& proxy, std::span<const PowerCfg> seq, uint8_t cv, uint8_t intf_msk,
                        std::string& error, const Logger& log) {
    return detail::run_power_sequence_impl(proxy, seq, cv, intf_msk, detail::sleep_micros, log, error);
}

// ===========================================================================
// Chip version (core.c:7243-7260)
// ===========================================================================
const char* cv_name(uint8_t cv) noexcept {
    switch (cv) {
    case reg::CHIP_CAV: return "CAV";
    case reg::CHIP_CBV: return "CBV";
    case reg::CHIP_CCV: return "CCV";
    default: return "CV?";
    }
}

bool read_chip_ver(RegProxy& proxy, EarlyState& state, std::string& error, const Logger& log) {
    // cv = rtw89_read32_mask(rtwdev, R_AX_SYS_CFG1, B_AX_CHIP_VER_MASK)
    const uint32_t cfg1 = proxy.read32(reg::R_AX_SYS_CFG1);
    if (proxy.failed()) {
        error = "RTL8852A: R_AX_SYS_CFG1 read failed";
        return false;
    }
    uint8_t cv = static_cast<uint8_t>((cfg1 & reg::B_AX_CHIP_VER_MASK) >> 12);
    const uint32_t raw_cv = cv;
    if (cv <= reg::CHIP_CBV) {
        // RTL8852A only (core.c:7253-7259): early boards do not strap CV, so
        // a dead GPIO0_7_FUNC_SEL readback means CAV and anything else CBV.
        const uint32_t gpio = proxy.read32(reg::R_AX_GPIO0_7_FUNC_SEL);
        if (proxy.failed()) {
            error = "RTL8852A: R_AX_GPIO0_7_FUNC_SEL read failed";
            return false;
        }
        cv = gpio == reg::RTW89_R32_DEAD ? reg::CHIP_CAV : reg::CHIP_CBV;
        if (log) {
            log("rtw8852a: SYS_CFG1=" + hex_u32(cfg1, 8) + " CV field " + std::to_string(raw_cv) +
                " <= CBV; GPIO0_7_FUNC_SEL=" + hex_u32(gpio, 8) + " -> " + cv_name(cv));
        }
    }
    state.cv = cv;
    state.chip_ver_read = true;
    if (log) {
        log(std::string("rtw8852a: chip version ") + cv_name(cv) + " (" + std::to_string(cv) +
            "), SYS_CFG1=" + hex_u32(cfg1, 8));
    }
    return true;
}

// ===========================================================================
// Power on / off
// ===========================================================================
namespace {

// mac.c:1506-1519 rtw89_mac_update_scoreboard.  RTL8852A has a single
// scoreboard: chip_info.btc_sb = {{{R_AX_SCOREBOARD, R_AX_SCOREBOARD},}}
// (rtw8852a.c:2504) and the value byte is written at reg + 3.
bool update_scoreboard(RegProxy& proxy, uint8_t notify) {
    return proxy.write8(reg::R_AX_SCOREBOARD + 3u, notify);
}

// One rtw89_mac_power_switch(true) pass: reset_pwr_state_ax -> pwron table ->
// efuse_read_fw_secure -> scoreboard TP notify.
bool power_on_once(RegProxy& proxy, EarlyState& state, std::string& error, const Logger& log) {
    // mac.c:1547-1549 -> rtw89_mac_reset_pwr_state_ax (mac.c:4110-4131).
    const uint32_t ic_pwr = proxy.read32(reg::R_AX_IC_PWR_STATE);
    if (proxy.failed()) {
        error = "RTL8852A: R_AX_IC_PWR_STATE read failed";
        return false;
    }
    const uint32_t mac_state = (ic_pwr & reg::B_AX_WLMAC_PWR_STE_MASK) >> 8;
    if (mac_state == reg::MAC_AX_MAC_ON) {
        // "-EBUSY": rtw89_mac_pwr_on() then power-cycles once.
        error = "MAC has already powered on (R_AX_IC_PWR_STATE=" + hex_u32(ic_pwr, 8) + "): EBUSY";
        return false;
    }

    // mac.c:1553: cfg_func is NULL for 8852A -> rtw89_mac_pwr_seq(pwron).
    if (!run_power_sequence(proxy, rtw8852a_pwron, state.cv, reg::PWR_INTF_MSK_PCIE, error, log))
        return false;

    // mac.c:1559-1560: efuse_read_ecv / efuse_read_thermal_k /
    // efuse_read_pwr_data are NULL for AX (mac.c:7606-7608).  The only hook is
    // mac->efuse_read_fw_secure = rtw89_efuse_read_fw_secure_ax (efuse.c:484),
    // which reads physical eFuse 0x5EC..0x5ED; its return value is ignored.
    std::array<uint8_t, 2> selector{};
    std::string selector_error;
    if (read_physical_efuse(proxy, reg::EFUSE_EXTERNALPN_ADDR_AX, selector, selector_error, log)) {
        state.secure = parse_secure_selector(selector[0], selector[1]);
        state.secure_selector_read = true;
        if (log) {
            log("rtw8852a: secure selector 0x5EC=" + hex_bytes(selector) + " secure_boot=" +
                (state.secure.secure_boot ? "yes" : "no") + " mss v0=" +
                (state.secure.can_mss_v0 ? "yes" : "no") + " v1=" +
                (state.secure.can_mss_v1 ? "yes" : "no"));
        }
    } else if (log) {
        log("rtw8852a: secure selector read failed (ignored, as mac.c:1560 does): " + selector_error);
    }

    // mac.c:1565-1569: set POWERON/DMAC_FUNC/CMAC0_FUNC, then
    // rtw89_mac_update_scoreboard(MAC_AX_NOTIFY_TP_MAJOR).  clr_aon_intr is
    // NULL for AX (mac.c:7566).
    if (!update_scoreboard(proxy, reg::MAC_AX_NOTIFY_TP_MAJOR)) {
        error = "RTL8852A: scoreboard write (MAC_AX_NOTIFY_TP_MAJOR) failed";
        return false;
    }
    return true;
}

// One rtw89_mac_power_switch(false) pass: pwroff table -> scoreboard PWR notify.
bool power_off_once(RegProxy& proxy, EarlyState& state, std::string& error, const Logger& log) {
    // mac.c:1534-1540 + 1553: 8852A has no pwr_off_func -> rtw89_mac_pwr_seq(pwroff).
    if (!run_power_sequence(proxy, rtw8852a_pwroff, state.cv, reg::PWR_INTF_MSK_PCIE, error, log))
        return false;
    // mac.c:1574-1580: clear flags, then scoreboard PWR major notify.
    if (!update_scoreboard(proxy, reg::MAC_AX_NOTIFY_PWR_MAJOR)) {
        error = "RTL8852A: scoreboard write (MAC_AX_NOTIFY_PWR_MAJOR) failed";
        return false;
    }
    return true;
}

} // namespace

bool power_on(RegProxy& proxy, EarlyState& state, std::string& error, const Logger& log) {
    if (!state.chip_ver_read) {
        std::string ver_error;
        if (!read_chip_ver(proxy, state, ver_error, log)) {
            error = ver_error;
            return false;
        }
    }

    // mac.c:1588-1601 rtw89_mac_pwr_on: try once; on any failure run
    // rtw89_mac_power_switch(false) and retry exactly once.
    std::string first_error;
    if (!power_on_once(proxy, state, first_error, log)) {
        if (log) log("rtw8852a: power-on attempt failed (" + first_error + "); power-cycling and retrying once");
        std::string off_error;
        if (!power_off_once(proxy, state, off_error, log) && log)
            log("rtw8852a: power-off before retry reported: " + off_error);
        std::string second_error;
        if (!power_on_once(proxy, state, second_error, log)) {
            state.powered = false;
            error = "power-on failed twice; first: " + first_error + "; retry: " + second_error;
            return false;
        }
    }
    state.powered = true;
    return true;
}

bool power_off(RegProxy& proxy, EarlyState& state, std::string& error, const Logger& log) {
    // mac.c:1603-1608 rtw89_mac_pwr_off: rtw89_mac_set_vcore_reset() is a
    // no-op here because thermal_prot_vlv == 0 (mac.h:1483-1493), then
    // rtw89_mac_power_switch(false).
    std::string inner;
    if (!power_off_once(proxy, state, inner, log)) {
        error = "power-off failed: " + inner;
        return false;
    }
    state.powered = false;
    return true;
}

// ===========================================================================
// eFuse hardware readback (AX / 8852A: DDV, no pwr-cut dance, no blocks)
// ===========================================================================
namespace {

// efuse.c:42-66 rtw89_switch_efuse_bank(RTW89_EFUSE_BANK_WIFI).
// R_AX_EFUSE_CTRL_1[9:8] = bank (0 = WiFi); read back and verify.
bool switch_efuse_bank_wifi(RegProxy& proxy) {
    uint32_t ctrl = proxy.read32(reg::R_AX_EFUSE_CTRL_1);
    if (proxy.failed()) return false;
    if (((ctrl & reg::B_AX_EF_CELL_SEL_MASK) >> 8) == reg::RTW89_EFUSE_BANK_WIFI) return true;
    // rtw89_write32_mask(..., B_AX_EF_CELL_SEL_MASK, RTW89_EFUSE_BANK_WIFI)
    ctrl = (ctrl & ~reg::B_AX_EF_CELL_SEL_MASK) |
           ((reg::RTW89_EFUSE_BANK_WIFI << 8) & reg::B_AX_EF_CELL_SEL_MASK);
    if (!proxy.write32(reg::R_AX_EFUSE_CTRL_1, ctrl)) return false;
    ctrl = proxy.read32(reg::R_AX_EFUSE_CTRL_1);
    if (proxy.failed()) return false;
    return ((ctrl & reg::B_AX_EF_CELL_SEL_MASK) >> 8) == reg::RTW89_EFUSE_BANK_WIFI;
}

} // namespace

bool read_physical_efuse(RegProxy& proxy, uint32_t addr, std::span<uint8_t> out, std::string& error,
                         const Logger& log) {
    // B_AX_EF_ADDR_MASK is an 11-bit field at [26:16]: 0..2047.
    if (out.empty()) return true;
    const uint64_t end = static_cast<uint64_t>(addr) + static_cast<uint64_t>(out.size());
    if (end > 2048u) {
        error = "physical eFuse range " + hex_u32(addr) + "+" + std::to_string(out.size()) +
                " exceeds the 11-bit B_AX_EF_ADDR_MASK window";
        return false;
    }

    // efuse.c:211-235 rtw89_dump_physical_efuse_map: 5 retries of the whole
    // dump.  8852A takes the DDV path (efuse.c:113-137); the pwr-cut enable/
    // disable helpers and rtw89_cnv_efuse_state_ax are no-ops for RTL8852A.
    std::string last_error;
    for (size_t retry = 0; retry < kEfuseReadRetries; ++retry) {
        if (!switch_efuse_bank_wifi(proxy)) {
            last_error = "switch_efuse_bank(WIFI) failed (R_AX_EFUSE_CTRL_1 read-back mismatch or IO error)";
        } else {
            bool ok = true;
            for (size_t i = 0; i < out.size(); ++i) {
                const uint32_t a = addr + static_cast<uint32_t>(i);
                // efuse_ctl = u32_encode_bits(addr, B_AX_EF_ADDR_MASK); write32(R_AX_EFUSE_CTRL, efuse_ctl & ~B_AX_EF_RDY)
                const uint32_t efuse_ctl = (a << 16) & reg::B_AX_EF_ADDR_MASK;
                if (!proxy.write32(reg::R_AX_EFUSE_CTRL, efuse_ctl & ~reg::B_AX_EF_RDY)) {
                    last_error = "write32(R_AX_EFUSE_CTRL) failed at address " + hex_u32(a, 4);
                    ok = false;
                    break;
                }
                // read_poll_timeout_atomic(read32(R_AX_EFUSE_CTRL), ctl & B_AX_EF_RDY, 1us, 1000000us, true)
                // sleep_before_first is true upstream (one 1 us sleep before the first
                // poll); a zero-wait first read is equivalent for a ready status bit.
                const auto deadline = std::chrono::steady_clock::now() + std::chrono::microseconds(kEfuseReadyTimeoutUs);
                uint32_t status = 0;
                bool ready = false;
                for (;;) {
                    status = proxy.read32(reg::R_AX_EFUSE_CTRL);
                    if (proxy.failed()) {
                        last_error = "read32(R_AX_EFUSE_CTRL) failed at address " + hex_u32(a, 4);
                        ok = false;
                        break;
                    }
                    if ((status & reg::B_AX_EF_RDY) != 0) {
                        ready = true;
                        break;
                    }
                    if (std::chrono::steady_clock::now() >= deadline) break;
                    std::this_thread::sleep_for(std::chrono::microseconds(1));
                }
                if (!ok) break;
                if (!ready) {
                    last_error = "B_AX_EF_RDY timeout at address " + hex_u32(a, 4) +
                                 " (R_AX_EFUSE_CTRL=" + hex_u32(status, 8) + ")";
                    ok = false;
                    break;
                }
                // *map++ = (u8)(efuse_ctl & 0xff)
                out[i] = static_cast<uint8_t>(status & 0xffu);
            }
            if (ok) return true;
        }
        // efuse.c:228-230: "efuse dump (dav=0) failed, retrying (%d)"
        if (log) log("rtw8852a: efuse dump failed, retrying (" + std::to_string(retry) + "): " + last_error);
    }
    error = "eFuse physical read at " + hex_u32(addr) + " (" + std::to_string(out.size()) +
            " bytes) failed after " + std::to_string(kEfuseReadRetries) + " attempts: " + last_error;
    return false;
}

bool read_efuse(RegProxy& proxy, EarlyState& state, std::string& error, const Logger& log) {
    // efuse.c:294-298: autoload status; a clear bit only triggers a warning
    // upstream and parsing continues.
    const uint16_t wl_efuse_ctrl = proxy.read16(reg::R_AX_SYS_WL_EFUSE_CTRL);
    if (proxy.failed()) {
        error = "RTL8852A: R_AX_SYS_WL_EFUSE_CTRL read failed";
        return false;
    }
    state.efuse_valid = (wl_efuse_ctrl & reg::B_AX_AUTOLOAD_SUS) != 0;
    if (!state.efuse_valid && log) {
        log("rtw8852a: eFuse autoload status clear in R_AX_SYS_WL_EFUSE_CTRL=" + hex_u32(wl_efuse_ctrl, 4) +
            " (upstream only warns)");
    }

    // efuse.c:316-323: physical map, 1216 bytes from offset 0.
    std::string inner;
    if (!read_physical_efuse(proxy, 0, state.physical, inner, log)) {
        error = "physical eFuse map: " + inner;
        state.efuse_loaded = false;
        return false;
    }

    // efuse.c:327-336: logical expansion (fills state.logical with 0xFF first).
    if (!expand_logical_efuse(state.physical, state.logical, &inner)) {
        error = "logical eFuse map: " + inner;
        state.efuse_loaded = false;
        return false;
    }

    // rtw8852a_read_efuse (rtw8852a.c:703-730) + tssi helper (:672-701).
    if (!parse_efuse_fields(state.logical, state.efuse, &inner)) {
        error = "eFuse field parse: " + inner;
        state.efuse_loaded = false;
        return false;
    }

    // efuse.c:350-381 rtw89_parse_phycap_map_ax: physical 0x580, 128 bytes.
    if (!read_physical_efuse(proxy, static_cast<uint32_t>(kPhycapAddress), state.phycap, inner, log)) {
        error = "phycap map: " + inner;
        state.efuse_loaded = false;
        return false;
    }
    if (!parse_phycap(state.phycap, state.phycap_fields, &inner)) {
        error = "phycap parse: " + inner;
        state.efuse_loaded = false;
        return false;
    }

    // The secure selector was normally read by power_on(); fetch it here when
    // read_efuse() is called stand-alone.
    if (!state.secure_selector_read) {
        std::array<uint8_t, 2> selector{};
        std::string selector_error;
        if (read_physical_efuse(proxy, reg::EFUSE_EXTERNALPN_ADDR_AX, selector, selector_error, log)) {
            state.secure = parse_secure_selector(selector[0], selector[1]);
            state.secure_selector_read = true;
        } else if (log) {
            log("rtw8852a: secure selector read failed: " + selector_error);
        }
    }

    state.efuse_loaded = true;
    if (log) log("rtw8852a: " + format_efuse_fields(state.efuse) + "; " + format_phycap(state.phycap_fields));
    return true;
}

bool probe_chip(RegProxy& proxy, EarlyState& state, std::string& error, const Logger& log) {
    // Mirrors the early part of rtw89_chip_info_setup (core.c:7495-7557):
    // read CV, power on, eFuse info, then rtw89_mac_pwr_off() at `out`.
    std::string inner;
    if (!read_chip_ver(proxy, state, inner, log)) {
        error = inner;
        return false;
    }
    if (!power_on(proxy, state, inner, log)) {
        error = inner;
        return false;
    }
    bool ok = true;
    if (!read_efuse(proxy, state, inner, log)) {
        error = inner;
        ok = false;
    }
    std::string off_error;
    if (!power_off(proxy, state, off_error, log)) {
        error = ok ? off_error : error + "; " + off_error;
        ok = false;
    }
    return ok;
}

// ===========================================================================
// Pure eFuse parsing
// ===========================================================================
bool expand_logical_efuse(std::span<const uint8_t> physical, std::span<uint8_t> logical,
                          std::string* error) {
    const auto fail = [error](const std::string& message) {
        if (error) *error = message;
        return false;
    };
    if (physical.size() != kPhysicalEfuseSize) {
        return fail("physical eFuse map must be " + std::to_string(kPhysicalEfuseSize) + " bytes, got " +
                    std::to_string(physical.size()));
    }
    if (logical.size() != kLogicalEfuseSize) {
        return fail("logical eFuse map must be " + std::to_string(kLogicalEfuseSize) + " bytes, got " +
                    std::to_string(logical.size()));
    }
    // efuse.c:322-323: log_map is filled with 0xff before expansion.
    std::fill(logical.begin(), logical.end(), static_cast<uint8_t>(0xFF));

    const uint32_t physical_size = static_cast<uint32_t>(kPhysicalEfuseSize);
    const uint32_t logical_size = static_cast<uint32_t>(kLogicalEfuseSize);
    const uint32_t sec_ctrl_size = static_cast<uint32_t>(kSecCtrlEfuseSize);
    uint32_t phy_idx = sec_ctrl_size;

    // efuse.c:254-276, condition-for-condition.
    while (phy_idx < physical_size - sec_ctrl_size) {
        const uint8_t hdr1 = physical[phy_idx];
        const uint8_t hdr2 = physical[phy_idx + 1];
        if (hdr1 == 0xFF || hdr2 == 0xFF) break; // invalid_efuse_header

        // get_efuse_blk_idx(hdr1, hdr2) / word_en = hdr2 & 0xf
        const uint8_t blk_idx = static_cast<uint8_t>(((hdr2 & 0xF0u) >> 4) | ((hdr1 & 0x0Fu) << 4));
        const uint8_t word_en = static_cast<uint8_t>(hdr2 & 0x0Fu);
        phy_idx += 2;

        for (uint32_t i = 0; i < 4; ++i) {
            if ((word_en & (1u << i)) != 0) continue; // invalid_efuse_content
            const uint32_t log_idx = static_cast<uint32_t>(blk_idx) * 8u + i * 2u;
            if (phy_idx + 1 > physical_size - sec_ctrl_size - 1 || log_idx + 1 > logical_size) {
                return fail("logical eFuse header block " + hex_u32(blk_idx, 2) + " word " +
                            std::to_string(i) + " at physical " + hex_u32(phy_idx - 2) +
                            " points outside the map");
            }
            logical[log_idx] = physical[phy_idx];
            logical[log_idx + 1] = physical[phy_idx + 1];
            phy_idx += 2;
        }
    }
    return true;
}

bool parse_efuse_fields(std::span<const uint8_t> logical, EfuseFields& out, std::string* error) {
    if (logical.size() < kEfuseFieldsExtent) {
        if (error) {
            *error = "logical eFuse map too short for fields: need at least " +
                     std::to_string(kEfuseFieldsExtent) + " bytes, got " + std::to_string(logical.size());
        }
        return false;
    }
    out = EfuseFields{};
    out.channel_plan = logical[efuse_off::kChannelPlan];
    out.xtal_k = logical[efuse_off::kXtalK];
    out.iqk_lck = logical[efuse_off::kIqkLck];
    out.eeprom_version = logical[efuse_off::kEepromVersion];
    out.customer_id = logical[efuse_off::kCustomerId];
    out.tx_bb_swing_2g = logical[efuse_off::kTxBbSwing2g];
    out.tx_bb_swing_5g = logical[efuse_off::kTxBbSwing5g];
    out.tx_cali_pwr_trk_mode = logical[efuse_off::kTxCaliPwrTrkMode];
    out.trx_path_selection = logical[efuse_off::kTrxPathSelection];
    out.rfe_type = logical[efuse_off::kRfeType];
    out.country_code = {logical[efuse_off::kCountryCode], logical[efuse_off::kCountryCode + 1]};
    out.thermal = {logical[efuse_off::kPathATherm], logical[efuse_off::kPathBTherm]};
    std::memcpy(out.mac.data(), logical.data() + efuse_off::kMacPcie, out.mac.size());
    std::memcpy(out.mac_usb.data(), logical.data() + efuse_off::kMacUsb, out.mac_usb.size());

    // rtw8852a_efuse_parsing_tssi (rtw8852a.c:672-701): per-path cck[6],
    // bw40[5] -> tssi_mcs[0..4], bw40_1s[14] -> tssi_mcs[5..18].
    const size_t bases[kRfPathNum] = {efuse_off::kPathATssi, efuse_off::kPathBTssi};
    for (size_t path = 0; path < kRfPathNum; ++path) {
        const size_t base = bases[path];
        TssiOffset& t = out.tssi[path];
        for (size_t i = 0; i < t.cck.size(); ++i)
            t.cck[i] = logical[base + efuse_off::kTssiCck + i];
        for (size_t i = 0; i < t.bw40_2g.size(); ++i) {
            t.bw40_2g[i] = logical[base + efuse_off::kTssiBw40 + i];
            t.mcs[i] = t.bw40_2g[i];
        }
        for (size_t i = 0; i < t.bw40_1s_5g.size(); ++i) {
            t.bw40_1s_5g[i] = logical[base + efuse_off::kTssiBw40OneS5g + i];
            t.mcs[t.bw40_2g.size() + i] = t.bw40_1s_5g[i];
        }
    }
    return true;
}

bool parse_efuse_map(std::span<const uint8_t> physical, ParsedEfuse& out, std::string* error) {
    out = ParsedEfuse{};
    if (physical.size() != kPhysicalEfuseSize) {
        if (error) {
            *error = "physical eFuse map must be " + std::to_string(kPhysicalEfuseSize) + " bytes, got " +
                     std::to_string(physical.size());
        }
        return false;
    }
    std::memcpy(out.physical.data(), physical.data(), out.physical.size());
    if (!expand_logical_efuse(out.physical, out.logical, error)) return false;
    if (!parse_efuse_fields(out.logical, out.fields, error)) return false;
    return true;
}

bool parse_phycap(std::span<const uint8_t> phycap, PhycapFields& out, std::string* error) {
    if (phycap.size() != kPhycapSize) {
        if (error) {
            *error = "phycap map must be " + std::to_string(kPhycapSize) + " bytes, got " +
                     std::to_string(phycap.size());
        }
        return false;
    }
    out = PhycapFields{};
    std::memcpy(out.raw.data(), phycap.data(), out.raw.size());

    // Re-typed from rtw8852a_phycap_parsing_* (rtw8852a.c:732-858).  All are
    // physical addresses; phycap_map == raw map starting at phycap_addr 0x580.
    static constexpr uint32_t kPhycapBase = static_cast<uint32_t>(kPhycapAddress);
    static constexpr uint32_t kTssiTrimAddr[kRfPathNum] = {0x5D6u, 0x5ABu};
    static constexpr uint32_t kThmTrimAddr[kRfPathNum] = {0x5DFu, 0x5DCu};
    static constexpr uint32_t kPaBiasTrimAddr[kRfPathNum] = {0x5DEu, 0x5DBu};

    bool pg_tssi = false;
    for (size_t path = 0; path < kRfPathNum; ++path) {
        for (size_t j = 0; j < kTssiTrimChGroupNum; ++j) {
            // addrs are in decreasing order: ofst = tssi_trim_addr[i] - addr - j
            const uint32_t ofst = kTssiTrimAddr[path] - kPhycapBase - static_cast<uint32_t>(j);
            out.tssi_trim[path][j] = out.raw[ofst];
            if (out.raw[ofst] != 0xFF) pg_tssi = true;
        }
    }
    out.pg_tssi = pg_tssi;
    if (!pg_tssi) {
        // rtw8852a.c:752-756: no PG => memset(tssi->tssi_trim, 0, ...).
        out.tssi_trim = {};
    }
    for (size_t path = 0; path < kRfPathNum; ++path) {
        out.thermal_trim[path] = out.raw[kThmTrimAddr[path] - kPhycapBase];
        if (out.thermal_trim[path] != 0xFF) out.pg_thermal_trim = true;
        out.pa_bias_trim[path] = out.raw[kPaBiasTrimAddr[path] - kPhycapBase];
        if (out.pa_bias_trim[path] != 0xFF) out.pg_pa_bias_trim = true;
    }
    return true;
}

SecureSelectorInfo parse_secure_selector(uint8_t b1, uint8_t b2) {
    // efuse.c:484-521 rtw89_efuse_read_fw_secure_ax; input = physical 0x5EC, 0x5ED.
    SecureSelectorInfo info{};
    info.raw = {b1, b2};
    if (b1 == 0xFF && b2 == 0xFF) return info; // efuse.c:503-504 -> return 0, secure_boot stays false
    info.blank = false;

    // efuse.c:459-481 rtw89_efuse_recognize_mss_index_v0 + tables at efuse.c:28-30.
    const uint8_t external_pn = static_cast<uint8_t>(0xFFu - b1);
    const uint8_t customer = static_cast<uint8_t>(0x0Fu - (b2 & 0x0Fu));
    const uint8_t serial_num = static_cast<uint8_t>(0x07u - ((b2 & 0x70u) >> 4));
    static constexpr uint8_t kOtpExternalPn[2] = {0x0, 0x0};
    static constexpr uint8_t kOtpCustomer[2] = {0x0, 0x1};
    static constexpr uint8_t kOtpSerialNum[2] = {0x0, 0x1};
    for (uint8_t i = 0; i < 2; ++i) {
        if (external_pn == kOtpExternalPn[i] && customer == kOtpCustomer[i] &&
            serial_num == kOtpSerialNum[i]) {
            info.mss_index = i;
            info.can_mss_v0 = true;
            break;
        }
    }

    // efuse.c:427-455 rtw89_efuse_recognize_mss_info_v1 (8852B special case
    // at :431-437 does not apply to RTL8852A) + get_mss_dev_type_idx (:400-425).
    const uint8_t raw_dev_type = static_cast<uint8_t>(b1 & 0x0Fu);
    const uint8_t cust_field = static_cast<uint8_t>(((b1 & 0xF0u) >> 4) | (((b2 & 0x40u) >> 6) << 4));
    info.mss_cust_idx = static_cast<uint8_t>(0x1Fu - cust_field);
    info.mss_key_num = static_cast<uint8_t>(0x0Fu - (b2 & 0x0Fu));
    uint8_t mapped = 0xFFu; // RTW89_FW_MSS_DEV_TYPE_FWSEC_INV
    switch (raw_dev_type) {
    case 0xC: mapped = 0x0; break; // FWSEC_WINLIN_INBOX
    case 0xA: mapped = 0x1; break; // FWSEC_NONLIN_INBOX_NON_COB
    case 0x9: mapped = 0x2; break; // FWSEC_NONLIN_INBOX_COB
    case 0x6: mapped = 0x3; break; // FWSEC_NONWIN_INBOX
    case 0xF: mapped = 0xF; break; // RTW89_FW_MSS_DEV_TYPE_FWSEC_DEF (core.h:6221)
    default: mapped = 0xFFu; break; // RTW89_FW_MSS_DEV_TYPE_FWSEC_INV (core.h:6222)
    }
    info.mss_dev_type = mapped;
    info.can_mss_v1 = mapped != 0xFFu;
    info.secure_boot = info.can_mss_v0 || info.can_mss_v1;
    return info;
}

// ===========================================================================
// Formatting
// ===========================================================================
std::string format_mac(std::span<const uint8_t> mac) {
    if (mac.empty()) return "--";
    static constexpr char kDigits[] = "0123456789abcdef";
    std::string out;
    for (size_t i = 0; i < mac.size(); ++i) {
        if (i != 0) out.push_back(':');
        out.push_back(kDigits[(mac[i] >> 4) & 0x0F]);
        out.push_back(kDigits[mac[i] & 0x0F]);
    }
    return out;
}

std::string format_efuse_fields(const EfuseFields& f) {
    std::ostringstream out;
    out << "eFuse RFE=" << hex_u32(f.rfe_type, 2) << " MAC=" << format_mac(f.mac)
        << " xtal_k=" << hex_u32(f.xtal_k, 2) << " country=" << hex_bytes(f.country_code)
        << " channel_plan=" << hex_u32(f.channel_plan, 2) << " iqk_lck=" << hex_u32(f.iqk_lck, 2)
        << " tx_bb_swing_2g=" << hex_u32(f.tx_bb_swing_2g, 2)
        << " tx_bb_swing_5g=" << hex_u32(f.tx_bb_swing_5g, 2)
        << " trx_path_selection=" << hex_u32(f.trx_path_selection, 2)
        << " thermal=[A:" << hex_u32(f.thermal[0], 2) << ",B:" << hex_u32(f.thermal[1], 2) << "]"
        << " TSSI[A:cck=" << hex_bytes(f.tssi[0].cck) << ",bw40=" << hex_bytes(f.tssi[0].bw40_2g)
        << ",bw40_1s_5g=" << hex_bytes(f.tssi[0].bw40_1s_5g) << ";B:cck=" << hex_bytes(f.tssi[1].cck)
        << ",bw40=" << hex_bytes(f.tssi[1].bw40_2g) << ",bw40_1s_5g=" << hex_bytes(f.tssi[1].bw40_1s_5g) << "]";
    return out.str();
}

std::string format_phycap(const PhycapFields& p) {
    std::ostringstream out;
    out << "phycap tssi_trim[A=" << hex_bytes(p.tssi_trim[0]) << ",B=" << hex_bytes(p.tssi_trim[1])
        << "] pg_tssi=" << (p.pg_tssi ? 1 : 0)
        << " thermal_trim=[A:" << hex_u32(p.thermal_trim[0], 2) << ",B:" << hex_u32(p.thermal_trim[1], 2)
        << "] pg_thermal=" << (p.pg_thermal_trim ? 1 : 0)
        << " pa_bias_trim=[A:" << hex_u32(p.pa_bias_trim[0], 2) << ",B:" << hex_u32(p.pa_bias_trim[1], 2)
        << "] pg_pa_bias=" << (p.pg_pa_bias_trim ? 1 : 0);
    return out.str();
}

std::string describe(const EarlyState& state) {
    std::ostringstream out;
    out << "rtw8852a early: CV=" << cv_name(state.cv) << "(" << static_cast<unsigned>(state.cv) << ")"
        << " powered=" << (state.powered ? "yes" : "no")
        << " efuse_valid=" << (state.efuse_valid ? "yes" : "no")
        << " efuse_loaded=" << (state.efuse_loaded ? "yes" : "no") << "\n  "
        << format_efuse_fields(state.efuse) << "\n  " << format_phycap(state.phycap_fields) << "\n  "
        << "secure selector=" << hex_bytes(state.secure.raw)
        << " blank=" << (state.secure.blank ? "yes" : "no")
        << " secure_boot=" << (state.secure.secure_boot ? "yes" : "no")
        << " mss_dev_type=" << hex_u32(state.secure.mss_dev_type, 2)
        << " mss_index=" << static_cast<unsigned>(state.secure.mss_index)
        << " mss_cust_idx=" << static_cast<unsigned>(state.secure.mss_cust_idx)
        << " mss_key_num=" << static_cast<unsigned>(state.secure.mss_key_num);
    return out.str();
}

// ===========================================================================
// Offline selftest
// ===========================================================================
namespace {

struct FakeProxy {
    std::map<uint32_t, uint8_t> regs;
    std::function<uint8_t(uint32_t, uint8_t)> read_hook;
    bool fail_write = false;

    uint8_t read8(uint32_t addr) {
        const auto it = regs.find(addr);
        const uint8_t v = it == regs.end() ? 0 : it->second;
        return read_hook ? read_hook(addr, v) : v;
    }
    bool write8(uint32_t addr, uint8_t value) {
        if (fail_write) return false;
        regs[addr] = value;
        return true;
    }
    void poke(uint32_t addr, uint8_t value) { regs[addr] = value; }
    uint8_t peek(uint32_t addr) const {
        const auto it = regs.find(addr);
        return it == regs.end() ? 0 : it->second;
    }
};

struct SelfTest {
    std::string* report = nullptr;
    int checks = 0;
    int failures = 0;
    void check(bool condition, const std::string& what) {
        ++checks;
        const std::string line = std::string(condition ? "ok   " : "FAIL ") + what;
        if (!condition) ++failures;
        if (report) {
            *report += line;
            *report += '\n';
        }
    }
};

bool same_cfg(const PowerCfg& a, const PowerCfg& b) {
    return a.addr == b.addr && a.cv_msk == b.cv_msk && a.intf_msk == b.intf_msk && a.base == b.base &&
           a.cmd == b.cmd && a.msk == b.msk && a.val == b.val;
}

// Checks the mechanical constraints every 8852A power table entry must meet
// (upstream itself has no such validator; this guards the ported tables).
bool table_is_legal(std::span<const PowerCfg> table) {
    bool saw_end = false;
    for (const PowerCfg& c : table) {
        if (saw_end) return false; // END must be the last entry
        if (c.cmd == reg::PWR_CMD_END) {
            saw_end = true;
            if (c.addr != 0xFFFF) return false; // upstream sentinel
            continue;
        }
        if (c.cmd != reg::PWR_CMD_WRITE && c.cmd != reg::PWR_CMD_POLL && c.cmd != reg::PWR_CMD_DELAY)
            return false;
        if (c.addr == 0xFFFF || c.addr == 0x0000) return false; // 0xFFFF is END-only; 0x0000 is not an 8-bit window
        if (c.base != reg::PWR_BASE_MAC) return false;          // 8852A tables only use MAC space
        if (c.cv_msk == 0) return false;                        // entry would never run
        if (c.intf_msk == 0 || (c.intf_msk & ~reg::PWR_INTF_MSK_ALL) != 0) return false;
        if (c.cmd == reg::PWR_CMD_WRITE || c.cmd == reg::PWR_CMD_POLL) {
            if (c.msk == 0) return false;            // mask 0 would poll forever / write nothing
            if ((c.val & ~c.msk) != 0) return false; // value bits outside the mask are dead
        } else { // PWR_CMD_DELAY: addr is the amount, val the unit
            if (c.msk != 0) return false;
            if (c.val != reg::PWR_DELAY_US && c.val != reg::PWR_DELAY_MS) return false;
        }
    }
    return saw_end;
}

struct TableStats {
    int write = 0, poll = 0, delay = 0, end = 0, other = 0;
};
TableStats table_stats(std::span<const PowerCfg> table) {
    TableStats s;
    for (const PowerCfg& c : table) {
        if (c.cmd == reg::PWR_CMD_WRITE) ++s.write;
        else if (c.cmd == reg::PWR_CMD_POLL) ++s.poll;
        else if (c.cmd == reg::PWR_CMD_DELAY) ++s.delay;
        else if (c.cmd == reg::PWR_CMD_END) ++s.end;
        else ++s.other;
    }
    return s;
}

// Builds a synthetic logical map and encodes it into the physical 2-byte
// header + enabled-words format that rtw89_dump_logical_efuse_map decodes.
struct SynthEfuse {
    std::array<uint8_t, kPhysicalEfuseSize> physical{};
    std::array<uint8_t, kLogicalEfuseSize> logical{};
    SynthEfuse() {
        physical.fill(0xFF);
        logical.fill(0xFF);
    }
    bool encode() {
        physical.fill(0xFF);
        size_t pos = kSecCtrlEfuseSize; // sec_ctrl area 0..3 is left 0xFF
        const size_t limit = kPhysicalEfuseSize - kSecCtrlEfuseSize;
        for (size_t blk = 0; blk < kLogicalEfuseSize / 8; ++blk) {
            const uint8_t* data = logical.data() + blk * 8;
            bool any = false;
            for (size_t i = 0; i < 8; ++i) any = any || data[i] != 0xFF;
            if (!any) continue;
            uint8_t word_en = 0;
            for (size_t w = 0; w < 4; ++w) {
                if (data[2 * w] == 0xFF && data[2 * w + 1] == 0xFF) word_en |= static_cast<uint8_t>(1u << w);
            }
            if (pos + 2 > limit) return false;
            physical[pos++] = static_cast<uint8_t>((blk >> 4) & 0x0F); // hdr1 low nibble = blk[7:4]
            physical[pos++] = static_cast<uint8_t>(((blk & 0x0F) << 4) | word_en); // hdr2: blk[3:0], word_en
            for (size_t w = 0; w < 4; ++w) {
                if ((word_en & (1u << w)) != 0) continue;
                if (pos + 2 > limit) return false;
                physical[pos++] = data[2 * w];
                physical[pos++] = data[2 * w + 1];
            }
        }
        return true;
    }
};

} // namespace

int rtw8852a_early_selftest(std::string* report) {
    SelfTest t;
    t.report = report;

    // -----------------------------------------------------------------------
    // 1. Power table legality
    // -----------------------------------------------------------------------
    t.check(kPwronCount == 25 && kPwroffCount == 18,
            "power tables sized 25 (pwron) / 18 (pwroff) like rtw8852a.c:221-441");
    t.check(rtw8852a_pwron[24].cmd == reg::PWR_CMD_END && rtw8852a_pwroff[17].cmd == reg::PWR_CMD_END &&
                reg::PWR_CMD_END == 3 && reg::PWR_CMD_WRITE == 0 && reg::PWR_CMD_POLL == 1 &&
                reg::PWR_CMD_DELAY == 2,
            "both tables end in PWR_CMD_END and command encodings match mac.h:634-637");
    t.check(table_is_legal(rtw8852a_pwron), "pwron: every entry has legal cmd/addr/cv/intf mask/value/delay encoding");
    t.check(table_is_legal(rtw8852a_pwroff), "pwroff: every entry has legal cmd/addr/cv/intf mask/value/delay encoding");
    {
        const TableStats a = table_stats(rtw8852a_pwron);
        const TableStats b = table_stats(rtw8852a_pwroff);
        t.check(a.write == 21 && a.poll == 3 && a.delay == 0 && a.end == 1 && a.other == 0,
                "pwron: 21 WRITE + 3 POLL + 0 DELAY + 1 END");
        t.check(b.write == 15 && b.poll == 2 && b.delay == 0 && b.end == 1 && b.other == 0,
                "pwroff: 15 WRITE + 2 POLL + 0 DELAY + 1 END");
    }
    {
        // Anchors against rtw8852a.c (first/last CV-gated and the two POLLs).
        const PowerCfg p0{reg::A_PWR_00C6, reg::PWR_CV_MSK_B, reg::PWR_INTF_MSK_PCIE, reg::PWR_BASE_MAC,
                          reg::PWR_CMD_WRITE, 0x40, 0x40};
        const PowerCfg p3{reg::A_PWR_SYS_PW_CTRL_B1, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_ALL,
                          reg::PWR_BASE_MAC, reg::PWR_CMD_WRITE, 0x18, 0x00};
        const PowerCfg p9{reg::A_PWR_SYS_PW_CTRL_B1, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_ALL,
                          reg::PWR_BASE_MAC, reg::PWR_CMD_POLL, 0x01, 0x00};
        const PowerCfg p22{reg::A_PWR_SYS_SWR_CTRL1, reg::PWR_CV_MSK_A, reg::PWR_INTF_MSK_PCIE,
                           reg::PWR_BASE_MAC, reg::PWR_CMD_WRITE, 0x04, 0x04};
        const PowerCfg p23{reg::A_PWR_02A0, reg::PWR_CV_MSK_A, reg::PWR_INTF_MSK_ALL, reg::PWR_BASE_MAC,
                           reg::PWR_CMD_WRITE, 0xC0, 0x00};
        t.check(same_cfg(rtw8852a_pwron[0], p0) && same_cfg(rtw8852a_pwron[3], p3) &&
                    same_cfg(rtw8852a_pwron[9], p9) && same_cfg(rtw8852a_pwron[22], p22) &&
                    same_cfg(rtw8852a_pwron[23], p23),
                "pwron anchors: [0] CV B 0x00C6 BIT(6), [3] 0x0005 mask 0x18, [9] POLL 0x0005 bit0==0, [22][23] CAV-only");
        const PowerCfg q0{reg::A_PWR_WLRF_CTRL, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_ALL, reg::PWR_BASE_MAC,
                          reg::PWR_CMD_WRITE, 0xFF, 0x00};
        const PowerCfg q3{reg::A_PWR_SYS_FUNC_EN, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_ALL, reg::PWR_BASE_MAC,
                          reg::PWR_CMD_WRITE, 0x03, 0x00};
        const PowerCfg q7{reg::A_PWR_SYS_PW_CTRL_B1, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_ALL,
                          reg::PWR_BASE_MAC, reg::PWR_CMD_POLL, 0x02, 0x00};
        const PowerCfg q15{reg::A_PWR_SYS_PW_CTRL_B1, reg::PWR_CV_MSK_C | reg::PWR_CV_MSK_D | reg::PWR_CV_MSK_E |
                               reg::PWR_CV_MSK_F | reg::PWR_CV_MSK_G,
                           reg::PWR_INTF_MSK_USB, reg::PWR_BASE_MAC, reg::PWR_CMD_WRITE, 0x18, 0x08};
        t.check(same_cfg(rtw8852a_pwroff[0], q0) && same_cfg(rtw8852a_pwroff[3], q3) &&
                    same_cfg(rtw8852a_pwroff[7], q7) && same_cfg(rtw8852a_pwroff[14], q15),
                "pwroff anchors: [0] WLRF 0xFF=0, [3] FUNC_EN 0x03=0, [7] POLL 0x0005 bit1==0, [14] CV C..G USB");
    }
    {
        // For PCIe only entries [0], [22], [23] of pwron carry a CV restriction.
        int gated = 0;
        bool gated_ok = true;
        for (size_t i = 0; i + 1 < kPwronCount; ++i) {
            const PowerCfg& c = rtw8852a_pwron[i];
            if ((c.intf_msk & reg::PWR_INTF_MSK_PCIE) == 0) continue;
            if (c.cv_msk == reg::PWR_CV_MSK_ALL) continue;
            ++gated;
            const bool expected = (i == 0 && c.cv_msk == reg::PWR_CV_MSK_B) ||
                                  ((i == 22 || i == 23) && c.cv_msk == reg::PWR_CV_MSK_A);
            gated_ok = gated_ok && expected;
        }
        t.check(gated == 3 && gated_ok, "pwron: exactly 3 PCIe entries are CV-gated ([0] CV B, [22][23] CV A)");
    }

    // -----------------------------------------------------------------------
    // 2. Interpreter semantics through the fake register file
    // -----------------------------------------------------------------------
    {
        // Read-modify-write: mask keeps unrelated bits, value is ANDed with mask.
        FakeProxy f;
        f.poke(0x10, 0xFF);
        f.poke(0x11, 0xA0);
        f.poke(0x12, 0xFF);
        const PowerCfg seq[] = {
            {0x10, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_ALL, reg::PWR_BASE_MAC, reg::PWR_CMD_WRITE, 0x18, 0x00}, // 0xFF -> 0xE7
            {0x10, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_ALL, reg::PWR_BASE_MAC, reg::PWR_CMD_WRITE, 0x18, 0x08}, // 0xE7 -> 0xEF
            {0x11, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_ALL, reg::PWR_BASE_MAC, reg::PWR_CMD_WRITE, 0x0F, 0xFF}, // val & msk = 0x0F => 0xAF
            {0x12, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_ALL, reg::PWR_BASE_MAC, reg::PWR_CMD_WRITE, 0xFF, 0x00}, // whole-byte clear
            {0xFFFF, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_ALL, 0, reg::PWR_CMD_END, 0, 0},
        };
        std::vector<uint64_t> delays;
        const auto delay = [&delays](uint64_t us) { delays.push_back(us); };
        std::string err;
        detail::PowerRunStats st;
        const bool ok = detail::run_power_sequence_impl(f, std::span<const PowerCfg>(seq), 0,
                                                        reg::PWR_INTF_MSK_PCIE, delay, Logger{}, err, &st);
        t.check(ok && f.peek(0x10) == 0xEF && f.peek(0x11) == 0xAF && f.peek(0x12) == 0x00 &&
                    st.writes == 4 && st.polls == 0 && st.delays == 0 && delays.empty(),
                "interpreter WRITE: read8-modify-write, val &= msk, unrelated bits preserved");
    }
    {
        // CV filter: entry runs iff cv_msk has BIT(cv).
        const PowerCfg seq[] = {
            {0x20, reg::PWR_CV_MSK_A, reg::PWR_INTF_MSK_ALL, reg::PWR_BASE_MAC, reg::PWR_CMD_WRITE, 0xFF, 0x0A},
            {0x20, reg::PWR_CV_MSK_B, reg::PWR_INTF_MSK_ALL, reg::PWR_BASE_MAC, reg::PWR_CMD_WRITE, 0xFF, 0x0B},
            {0x21, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_ALL, reg::PWR_BASE_MAC, reg::PWR_CMD_WRITE, 0xFF, 0x77},
            {0xFFFF, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_ALL, 0, reg::PWR_CMD_END, 0, 0},
        };
        const auto delay = [](uint64_t) {};
        FakeProxy f0, f1, f2;
        std::string e0, e1, e2;
        const bool ok0 = detail::run_power_sequence_impl(f0, std::span<const PowerCfg>(seq), reg::CHIP_CAV,
                                                         reg::PWR_INTF_MSK_PCIE, delay, Logger{}, e0);
        const bool ok1 = detail::run_power_sequence_impl(f1, std::span<const PowerCfg>(seq), reg::CHIP_CBV,
                                                         reg::PWR_INTF_MSK_PCIE, delay, Logger{}, e1);
        const bool ok2 = detail::run_power_sequence_impl(f2, std::span<const PowerCfg>(seq), reg::CHIP_CCV,
                                                         reg::PWR_INTF_MSK_PCIE, delay, Logger{}, e2);
        t.check(ok0 && ok1 && ok2 && f0.peek(0x20) == 0x0A && f1.peek(0x20) == 0x0B && f2.peek(0x20) == 0x00 &&
                    f0.peek(0x21) == 0x77 && f1.peek(0x21) == 0x77 && f2.peek(0x21) == 0x77,
                "interpreter CV filter: CAV runs A, CBV runs B, CCV runs neither, ALL always");
    }
    {
        // Interface filter: entry runs iff intf_msk & active interface bit.
        const PowerCfg seq[] = {
            {0x30, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_PCIE, reg::PWR_BASE_MAC, reg::PWR_CMD_WRITE, 0xFF, 0x11},
            {0x31, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_USB, reg::PWR_BASE_MAC, reg::PWR_CMD_WRITE, 0xFF, 0x22},
            {0x32, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_ALL, reg::PWR_BASE_MAC, reg::PWR_CMD_WRITE, 0xFF, 0x33},
            {0x33, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_SDIO, reg::PWR_BASE_MAC, reg::PWR_CMD_WRITE, 0xFF, 0x44},
            {0xFFFF, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_ALL, 0, reg::PWR_CMD_END, 0, 0},
        };
        const auto delay = [](uint64_t) {};
        FakeProxy fp, fu;
        std::string ep, eu;
        detail::PowerRunStats sp, su;
        const bool okp = detail::run_power_sequence_impl(fp, std::span<const PowerCfg>(seq), 0,
                                                         reg::PWR_INTF_MSK_PCIE, delay, Logger{}, ep, &sp);
        const bool oku = detail::run_power_sequence_impl(fu, std::span<const PowerCfg>(seq), 0,
                                                         reg::PWR_INTF_MSK_USB, delay, Logger{}, eu, &su);
        t.check(okp && oku && fp.peek(0x30) == 0x11 && fp.peek(0x31) == 0x00 && fp.peek(0x32) == 0x33 &&
                    fp.peek(0x33) == 0x00 && fu.peek(0x30) == 0x00 && fu.peek(0x31) == 0x22 &&
                    fu.peek(0x32) == 0x33 && fu.peek(0x33) == 0x00 && sp.writes == 2 && su.writes == 2 &&
                    sp.skipped == 2 && su.skipped == 2,
                "interpreter interface filter: PCIe runs PCIe+ALL, USB runs USB+ALL, SDIO skipped");
    }
    {
        // POLL success and timeout (timeout = PWR_POLL_CNT reads, 1 ms apart).
        const PowerCfg ok_seq[] = {
            {0x40, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_ALL, reg::PWR_BASE_MAC, reg::PWR_CMD_POLL, 0x02, 0x02},
            {0xFFFF, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_ALL, 0, reg::PWR_CMD_END, 0, 0},
        };
        std::vector<uint64_t> delays;
        const auto delay = [&delays](uint64_t us) { delays.push_back(us); };
        FakeProxy f;
        f.poke(0x40, 0x03); // bit1 set
        std::string err;
        detail::PowerRunStats st;
        const bool ok = detail::run_power_sequence_impl(f, std::span<const PowerCfg>(ok_seq), 0,
                                                        reg::PWR_INTF_MSK_PCIE, delay, Logger{}, err, &st);
        t.check(ok && st.polls == 1 && delays.empty() && err.empty(),
                "interpreter POLL: returns as soon as (val & msk) == (cfg.val & msk), no sleep on first-hit");

        FakeProxy g;
        g.poke(0x40, 0x01); // bit1 clear: never matches
        delays.clear();
        std::string err2;
        detail::PowerRunStats st2;
        const bool ok2 = detail::run_power_sequence_impl(g, std::span<const PowerCfg>(ok_seq), 0,
                                                         reg::PWR_INTF_MSK_PCIE, delay, Logger{}, err2, &st2);
        uint64_t total_us = 0;
        for (uint64_t d : delays) total_us += d;
        t.check(!ok2 && !err2.empty() && st2.polls == 0 && st2.writes == 0 &&
                    delays.size() == static_cast<size_t>(reg::PWR_POLL_CNT) && total_us == 2000000u &&
                    err2.find("Polling timeout") != std::string::npos,
                "interpreter POLL timeout: 2000 x 1 ms = 2 s budget, error mentions Polling timeout, no further writes");
    }
    {
        // DELAY: val == PWR_DELAY_US(0) -> addr microseconds, else addr milliseconds.
        const PowerCfg seq[] = {
            {7, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_ALL, reg::PWR_BASE_MAC, reg::PWR_CMD_DELAY, 0, reg::PWR_DELAY_US},
            {3, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_ALL, reg::PWR_BASE_MAC, reg::PWR_CMD_DELAY, 0, reg::PWR_DELAY_MS},
            {0xFFFF, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_ALL, 0, reg::PWR_CMD_END, 0, 0},
        };
        std::vector<uint64_t> delays;
        const auto delay = [&delays](uint64_t us) { delays.push_back(us); };
        FakeProxy f;
        std::string err;
        detail::PowerRunStats st;
        const bool ok = detail::run_power_sequence_impl(f, std::span<const PowerCfg>(seq), 0,
                                                        reg::PWR_INTF_MSK_PCIE, delay, Logger{}, err, &st);
        t.check(ok && delays.size() == 2 && delays[0] == 7u && delays[1] == 3000u && st.delays == 2 &&
                    st.writes == 0 && st.polls == 0,
                "interpreter DELAY: PWR_DELAY_US -> udelay(7), PWR_DELAY_MS -> fsleep(3*1000)");
    }
    {
        // Unknown command -> error (mac.c:1305-1306 -EINVAL).
        const PowerCfg seq[] = {
            {0x50, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_ALL, reg::PWR_BASE_MAC, 7, 0, 0},
            {0xFFFF, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_ALL, 0, reg::PWR_CMD_END, 0, 0},
        };
        FakeProxy f;
        std::string err;
        const auto delay = [](uint64_t) {};
        const bool ok = detail::run_power_sequence_impl(f, std::span<const PowerCfg>(seq), 0,
                                                        reg::PWR_INTF_MSK_PCIE, delay, Logger{}, err);
        t.check(!ok && !err.empty(), "interpreter rejects an unknown command");
    }
    {
        // Full rtw8852a_pwron run on the fake.  Real hardware self-clears two
        // handshake bits that the table sets/clears and then polls; model that
        // with the read hook (0x0005 bit0 for pwron, bit1 for pwroff).
        const auto run_real = [](FakeProxy& f, std::span<const PowerCfg> seq, uint8_t cv,
                                 detail::PowerRunStats& st, std::string& err) {
            const auto delay = [](uint64_t) {};
            return detail::run_power_sequence_impl(f, seq, cv, reg::PWR_INTF_MSK_PCIE, delay, Logger{}, err, &st);
        };
        FakeProxy f0, f1, f2;
        f0.poke(reg::A_PWR_SYS_PW_CTRL_B2, 0x02); // RDY_SYSPWR already set for the first POLL
        f1.poke(reg::A_PWR_SYS_PW_CTRL_B2, 0x02);
        f2.poke(reg::A_PWR_SYS_PW_CTRL_B2, 0x02);
        const auto hook = [](uint32_t addr, uint8_t v) {
            return addr == reg::A_PWR_SYS_PW_CTRL_B1 ? static_cast<uint8_t>(v & ~0x01u) : v;
        };
        f0.read_hook = hook;
        f1.read_hook = hook;
        f2.read_hook = hook;
        std::string e0, e1, e2;
        detail::PowerRunStats s0, s1, s2;
        const bool ok0 = run_real(f0, std::span<const PowerCfg>(rtw8852a_pwron), reg::CHIP_CAV, s0, e0);
        const bool ok1 = run_real(f1, std::span<const PowerCfg>(rtw8852a_pwron), reg::CHIP_CBV, s1, e1);
        const bool ok2 = run_real(f2, std::span<const PowerCfg>(rtw8852a_pwron), reg::CHIP_CCV, s2, e2);
        t.check(ok0 && s0.writes == 18 && s0.polls == 2 && s0.delays == 0 && s0.skipped == 4,
                "pwron on fake, PCIe CAV: 18 WRITE + 2 POLL executed, 4 filtered (CV B + SDIO + USB)");
        t.check(ok1 && s1.writes == 17 && s1.polls == 2 && s1.skipped == 5,
                "pwron on fake, PCIe CBV: adds [0] 0x00C6, drops [22][23], 17 WRITE + 2 POLL, 5 filtered");
        t.check(ok2 && s2.writes == 16 && s2.polls == 2 && s2.skipped == 6,
                "pwron on fake, PCIe CCV: 16 WRITE + 2 POLL, 6 filtered");
        t.check(f0.peek(reg::A_PWR_PLATFORM_ENABLE) == 0x01 && f0.peek(reg::A_PWR_AFE_CTRL1) == 0x00 &&
                    f0.peek(reg::A_PWR_SYS_SWR_CTRL1) == 0x04,
                "pwron CAV final state: PLATFORM_ENABLE=0x01 (last toggle), AFE_CTRL1 bits[4:0]=0, SWR_CTRL1 bit2=1");
        t.check(f1.peek(reg::A_PWR_00C6) == 0x40 && f1.peek(reg::A_PWR_SYS_SWR_CTRL1) == 0x00,
                "pwron CBV sets 0x00C6 bit6 and leaves CAV-only 0x0010 untouched");
        t.check(f2.peek(reg::A_PWR_00C6) == 0x00, "pwron CCV leaves CBV-only 0x00C6 untouched");

        FakeProxy off;
        off.poke(reg::A_PWR_SYS_PW_CTRL_B1, 0x02);
        off.read_hook = [](uint32_t addr, uint8_t v) {
            return addr == reg::A_PWR_SYS_PW_CTRL_B1 ? static_cast<uint8_t>(v & ~0x02u) : v;
        };
        detail::PowerRunStats so;
        std::string eo;
        const bool oko = run_real(off, std::span<const PowerCfg>(rtw8852a_pwroff), reg::CHIP_CAV, so, eo);
        t.check(oko && so.writes == 9 && so.polls == 1 && so.skipped == 7 &&
                    off.peek(reg::A_PWR_WLRF_CTRL) == 0x00 && off.peek(reg::A_PWR_WLRF_CTRL_B1) == 0x00 &&
                    off.peek(reg::A_PWR_SYS_FUNC_EN) == 0x00 && off.peek(reg::A_PWR_PLATFORM_ENABLE) == 0x00,
                "pwroff on fake, PCIe: 9 WRITE + 1 POLL executed, 7 filtered; WLRF/FUNC_EN cleared");
    }
    {
        // A failing write8 must abort the sequence.
        const PowerCfg seq[] = {
            {0x60, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_ALL, reg::PWR_BASE_MAC, reg::PWR_CMD_WRITE, 0xFF, 0x01},
            {0xFFFF, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_ALL, 0, reg::PWR_CMD_END, 0, 0},
        };
        FakeProxy f;
        f.fail_write = true;
        std::string err;
        const auto delay = [](uint64_t) {};
        const bool ok = detail::run_power_sequence_impl(f, std::span<const PowerCfg>(seq), 0,
                                                        reg::PWR_INTF_MSK_PCIE, delay, Logger{}, err);
        t.check(!ok && !err.empty(), "interpreter reports a failed write8");
    }

    // -----------------------------------------------------------------------
    // 3. eFuse expansion / field extraction / phycap on synthetic data
    // -----------------------------------------------------------------------
    SynthEfuse s;
    const std::array<uint8_t, 6> want_mac{0x02, 0x13, 0x24, 0x35, 0x46, 0x57};
    const std::array<uint8_t, 6> want_mac_usb{0x10, 0x11, 0x12, 0x13, 0x14, 0x15};
    s.logical[efuse_off::kChannelPlan] = 0x04;
    s.logical[efuse_off::kXtalK] = 0x23;
    s.logical[efuse_off::kIqkLck] = 0x12;
    s.logical[efuse_off::kEepromVersion] = 0x05;
    s.logical[efuse_off::kCustomerId] = 0x06;
    s.logical[efuse_off::kTxBbSwing2g] = 0x10;
    s.logical[efuse_off::kTxBbSwing5g] = 0x20;
    s.logical[efuse_off::kTxCaliPwrTrkMode] = 0x03;
    s.logical[efuse_off::kTrxPathSelection] = 0x41;
    s.logical[efuse_off::kRfeType] = 0x35;
    s.logical[efuse_off::kCountryCode] = 'U';
    s.logical[efuse_off::kCountryCode + 1] = 'S';
    s.logical[efuse_off::kPathATherm] = 0x11;
    s.logical[efuse_off::kPathBTherm] = 0x22;
    std::memcpy(s.logical.data() + efuse_off::kMacPcie, want_mac.data(), want_mac.size());
    std::memcpy(s.logical.data() + efuse_off::kMacUsb, want_mac_usb.data(), want_mac_usb.size());
    // TSSI A @0x210 and TSSI B @0x23A: cck 0x01..06 / 0x31..36, bw40 0x11..15 / 0x41..45,
    // bw40_1s_5g 0x20..2D / 0x50..5D (all inside the 32-byte blocks).
    for (size_t i = 0; i < 6; ++i) {
        s.logical[efuse_off::kPathATssi + efuse_off::kTssiCck + i] = static_cast<uint8_t>(0x01 + i);
        s.logical[efuse_off::kPathBTssi + efuse_off::kTssiCck + i] = static_cast<uint8_t>(0x31 + i);
    }
    for (size_t i = 0; i < 5; ++i) {
        s.logical[efuse_off::kPathATssi + efuse_off::kTssiBw40 + i] = static_cast<uint8_t>(0x11 + i);
        s.logical[efuse_off::kPathBTssi + efuse_off::kTssiBw40 + i] = static_cast<uint8_t>(0x41 + i);
    }
    for (size_t i = 0; i < 14; ++i) {
        s.logical[efuse_off::kPathATssi + efuse_off::kTssiBw40OneS5g + i] = static_cast<uint8_t>(0x20 + i);
        s.logical[efuse_off::kPathBTssi + efuse_off::kTssiBw40OneS5g + i] = static_cast<uint8_t>(0x50 + i);
    }
    t.check(s.encode(), "synthetic eFuse encodes into the 1216-byte physical map");
    {
        std::array<uint8_t, kLogicalEfuseSize> expanded{};
        std::string err;
        const bool ok = expand_logical_efuse(s.physical, expanded, &err);
        t.check(ok && std::memcmp(expanded.data(), s.logical.data(), s.logical.size()) == 0,
                "expand_logical_efuse round-trips the synthetic map: physical 1216 -> logical 1536");
    }
    {
        ParsedEfuse parsed;
        std::string err;
        const bool ok = parse_efuse_map(s.physical, parsed, &err);
        t.check(ok && parsed.fields.rfe_type == 0x35 && parsed.fields.xtal_k == 0x23 &&
                    parsed.fields.country_code[0] == 'U' && parsed.fields.country_code[1] == 'S' &&
                    parsed.fields.mac == want_mac && parsed.fields.mac_usb == want_mac_usb &&
                    parsed.fields.channel_plan == 0x04 && parsed.fields.iqk_lck == 0x12 &&
                    parsed.fields.tx_bb_swing_2g == 0x10 && parsed.fields.tx_bb_swing_5g == 0x20 &&
                    parsed.fields.trx_path_selection == 0x41 && parsed.fields.thermal[0] == 0x11 &&
                    parsed.fields.thermal[1] == 0x22 && mac_looks_valid(parsed.fields.mac),
                "parse_efuse_map: rfe_type @0x2CA, MAC @0x400 (PCIe) / 0x438 (USB), xtal_k @0x2B9, country @0x2CB");
        t.check(ok && parsed.fields.tssi[0].cck[0] == 0x01 && parsed.fields.tssi[0].cck[5] == 0x06 &&
                    parsed.fields.tssi[0].bw40_2g[0] == 0x11 && parsed.fields.tssi[0].bw40_2g[4] == 0x15 &&
                    parsed.fields.tssi[0].bw40_1s_5g[0] == 0x20 && parsed.fields.tssi[0].bw40_1s_5g[13] == 0x2D &&
                    parsed.fields.tssi[0].mcs[0] == 0x11 && parsed.fields.tssi[0].mcs[4] == 0x15 &&
                    parsed.fields.tssi[0].mcs[5] == 0x20 && parsed.fields.tssi[0].mcs[18] == 0x2D &&
                    parsed.fields.tssi[1].cck[0] == 0x31 && parsed.fields.tssi[1].bw40_2g[4] == 0x45 &&
                    parsed.fields.tssi[1].bw40_1s_5g[13] == 0x5D && parsed.fields.tssi[1].mcs[18] == 0x5D,
                "TSSI offsets: path A @0x210, path B @0x23A; mcs[] = bw40_2g[5] ++ bw40_1s_5g[14]");
        t.check(ok && std::memcmp(parsed.logical.data(), s.logical.data(), s.logical.size()) == 0 &&
                    std::memcmp(parsed.physical.data(), s.physical.data(), s.physical.size()) == 0,
                "ParsedEfuse keeps the raw 1216-byte physical and expanded 1536-byte logical maps");
    }
    {
        EfuseFields f;
        std::string err;
        t.check(parse_efuse_fields(s.logical, f, &err) && f.rfe_type == 0x35 && f.mac == want_mac &&
                    f.xtal_k == 0x23 && f.country_code[0] == 'U',
                "parse_efuse_fields works directly on a logical-map array");
        std::string short_err;
        std::array<uint8_t, 100> tiny{};
        t.check(!parse_efuse_fields(tiny, f, &short_err) && !short_err.empty(),
                "parse_efuse_fields rejects a logical map shorter than 0x43E bytes");
    }
    {
        // Blank physical map: 0xFF header stops expansion, everything stays 0xFF.
        std::array<uint8_t, kPhysicalEfuseSize> blank{};
        blank.fill(0xFF);
        std::array<uint8_t, kLogicalEfuseSize> logical{};
        logical.fill(0x00);
        std::string err;
        const bool expanded = expand_logical_efuse(blank, logical, &err);
        ParsedEfuse parsed;
        const bool parsed_ok = parse_efuse_map(blank, parsed, &err);
        t.check(expanded && parsed_ok && logical[0] == 0xFF && logical[0x2CA] == 0xFF &&
                    parsed.fields.rfe_type == 0xFF && parsed.fields.mac == std::array<uint8_t, 6>{0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF} &&
                    !mac_looks_valid(parsed.fields.mac),
                "blank (all 0xFF) physical map: expansion stops at the first header, logical map is all 0xFF, MAC invalid");
    }
    {
        // Header pointing to logical block 0xC0 (= logical 0x600, past 1536) -> error.
        std::array<uint8_t, kPhysicalEfuseSize> bad{};
        bad.fill(0xFF);
        bad[4] = 0x0C; // hdr1 low nibble = blk[7:4] = 0xC
        bad[5] = 0x0E; // hdr2 high nibble = blk[3:0] = 0, word_en = 0xE (only word 0 valid)
        bad[6] = 0xAA;
        bad[7] = 0xBB;
        std::array<uint8_t, kLogicalEfuseSize> logical{};
        std::string err;
        t.check(!expand_logical_efuse(bad, logical, &err) && !err.empty(),
                "expand_logical_efuse rejects a header whose logical index exceeds 1536 (block 0xC0)");
        std::string serr;
        t.check(!expand_logical_efuse(std::span<const uint8_t>(bad).first(100), logical, &serr) && !serr.empty(),
                "expand_logical_efuse rejects a physical map that is not 1216 bytes");
    }
    {
        // word_en bit semantics: bit set = word absent; only enabled words consume data.
        std::array<uint8_t, kPhysicalEfuseSize> phy{};
        phy.fill(0xFF);
        phy[4] = 0x00; // blk 0
        phy[5] = 0x0D; // word_en = 0b1101: only word 1 (logical 2..3) present
        phy[6] = 0xDE;
        phy[7] = 0xAD;
        std::array<uint8_t, kLogicalEfuseSize> logical{};
        std::string err;
        const bool ok = expand_logical_efuse(phy, logical, &err);
        t.check(ok && logical[0] == 0xFF && logical[1] == 0xFF && logical[2] == 0xDE && logical[3] == 0xAD &&
                    logical[4] == 0xFF && logical[8] == 0xFF,
                "expand_logical_efuse: word_en bit set => word absent; block 0 word 1 -> logical 0x002..0x003");
    }
    {
        // phycap decode: 0x5D6..0x5CF (A, decreasing), 0x5AB..0x5A4 (B, decreasing),
        // thermal 0x5DF/0x5DC, pa_bias 0x5DE/0x5DB.
        std::array<uint8_t, kPhycapSize> cap{};
        cap.fill(0xFF);
        for (size_t j = 0; j < kTssiTrimChGroupNum; ++j) {
            cap[0x5D6 - kPhycapAddress - j] = static_cast<uint8_t>(0x10 + j);
            cap[0x5AB - kPhycapAddress - j] = static_cast<uint8_t>(0x30 + j);
        }
        cap[0x5DF - kPhycapAddress] = 0x12;
        cap[0x5DC - kPhycapAddress] = 0x34;
        cap[0x5DE - kPhycapAddress] = 0xA5;
        cap[0x5DB - kPhycapAddress] = 0x5A;
        PhycapFields pc;
        std::string err;
        const bool ok = parse_phycap(cap, pc, &err);
        bool trims_ok = true;
        for (size_t j = 0; j < kTssiTrimChGroupNum; ++j) {
            trims_ok = trims_ok && pc.tssi_trim[0][j] == static_cast<uint8_t>(0x10 + j) &&
                       pc.tssi_trim[1][j] == static_cast<uint8_t>(0x30 + j);
        }
        t.check(ok && trims_ok && pc.pg_tssi && pc.thermal_trim[0] == 0x12 && pc.thermal_trim[1] == 0x34 &&
                    pc.pg_thermal_trim && pc.pa_bias_trim[0] == 0xA5 && pc.pa_bias_trim[1] == 0x5A &&
                    pc.pg_pa_bias_trim && pc.raw == cap,
                "parse_phycap: TSSI trim A@0x5D6/B@0x5AB decreasing x8, thermal @0x5DF/0x5DC, pa_bias @0x5DE/0x5DB, raw kept");
        PhycapFields blank_cap;
        std::array<uint8_t, kPhycapSize> all_ff{};
        all_ff.fill(0xFF);
        bool blank_trims_zero = true;
        const bool blank_ok = parse_phycap(all_ff, blank_cap, &err);
        for (const auto& row : blank_cap.tssi_trim)
            for (uint8_t v : row) blank_trims_zero = blank_trims_zero && v == 0x00;
        t.check(blank_ok && !blank_cap.pg_tssi && !blank_cap.pg_thermal_trim && !blank_cap.pg_pa_bias_trim &&
                    blank_trims_zero && blank_cap.thermal_trim[0] == 0xFF && blank_cap.pa_bias_trim[1] == 0xFF,
                "parse_phycap: unprogrammed (0xFF) trims -> pg_* false and TSSI trims zeroed (rtw8852a.c:752-756)");
        t.check(thermal_trim_setting(0x12) == 0x09 && thermal_trim_setting(0x01) == 0x08 &&
                    pa_bias_2g(0xA5) == 0x05 && pa_bias_5g(0xA5) == 0x0A,
                "thermal_trim_setting formula and pa_bias 2G/5G nibble split");
    }
    {
        // Secure selector decode (efuse.c:427-521).
        const SecureSelectorInfo blank = parse_secure_selector(0xFF, 0xFF);
        t.check(blank.blank && !blank.secure_boot && !blank.can_mss_v0 && !blank.can_mss_v1,
                "secure selector 0xFFFF: blank, no secure boot");
        const SecureSelectorInfo idx0 = parse_secure_selector(0xFF, 0x7F);
        t.check(!idx0.blank && idx0.can_mss_v0 && idx0.mss_index == 0 && idx0.secure_boot &&
                    idx0.can_mss_v1 && idx0.mss_dev_type == 0x0F && idx0.mss_cust_idx == 0x00 &&
                    idx0.mss_key_num == 0x00,
                "secure selector 0xFFFF/0x7F -> mss_index 0, dev_type DEF(0xF), cust 0, key 0");
        const SecureSelectorInfo idx1 = parse_secure_selector(0xFF, 0x6E);
        t.check(idx1.can_mss_v0 && idx1.mss_index == 1 && idx1.can_mss_v1 && idx1.mss_key_num == 0x01 &&
                    idx1.mss_cust_idx == 0x00 && idx1.secure_boot,
                "secure selector 0xFF/0x6E -> mss_index 1, dev_type DEF, cust 0, key 1");
        const SecureSelectorInfo v1only = parse_secure_selector(0x0C, 0x00);
        t.check(!v1only.blank && !v1only.can_mss_v0 && v1only.can_mss_v1 && v1only.mss_dev_type == 0x00 &&
                    v1only.mss_cust_idx == 0x1F && v1only.mss_key_num == 0x0F && v1only.secure_boot,
                "secure selector 0x0C/0x00 -> v1-only WINLIN_INBOX (0), cust_idx 0x1F, key_num 0xF");
        const SecureSelectorInfo inv = parse_secure_selector(0x05, 0x00);
        t.check(!inv.blank && !inv.can_mss_v0 && !inv.can_mss_v1 && inv.mss_dev_type == 0xFF && !inv.secure_boot,
                "secure selector 0x05/0x00 -> invalid dev_type 0xFF, not secure boot");
    }
    {
        t.check(format_mac(want_mac) == "02:13:24:35:46:57" && std::string(cv_name(0)) == "CAV" &&
                    std::string(cv_name(1)) == "CBV" && std::string(cv_name(2)) == "CCV",
                "format_mac / cv_name");
        EarlyState st;
        t.check(!st.powered && !st.efuse_loaded && st.cv == 0 && st.secure.blank &&
                    !mac_looks_valid(st.efuse.mac),
                "EarlyState default: not powered, not loaded, blank secure selector, invalid MAC");
    }

    return t.failures;
}

} // namespace rtw89::ax
