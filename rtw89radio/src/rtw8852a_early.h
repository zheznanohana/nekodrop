// SPDX-License-Identifier: GPL-2.0-only
// RTL8852A (RTW89_CHIP_AX, PCI 10EC:8852) early bring-up:
//   * chip-version read (R_AX_SYS_CFG1 + GPIO fallback)
//   * power-on / power-off sequences (rtw8852a_pwron / rtw8852a_pwroff)
//   * physical + logical eFuse, phycap and secure-selector readback
//
// Ported from the Linux rtw89 snapshot in research/linux-8852a/linux/
// (torvalds/linux commit 204d9a62039b78714199e4e77b03d07618af1f3e).  Line
// numbers in comments refer to that snapshot.  Register constants live in
// rtw8852a_regs.h.  Nothing here is RTL8922A/BE specific: the BE skeleton
// uses a different (HAXI/XTAL-SI) power and eFuse protocol.
#pragma once

#include "proxy.h"          // RegProxy (read8/16/32, write8/16/32, failed)
#include "rtw8852a_regs.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iterator>
#include <span>
#include <string>

namespace rtw89::ax {

// Log sink in the style of the rest of rtw89radio; pass {} to stay silent.
using Logger = std::function<void(const std::string&)>;

// Collected early-stage data; defined in section 6 (fields need the eFuse types).
struct EarlyState;

// ===========================================================================
// 1. Power sequence tables and interpreter
// ===========================================================================

// struct rtw89_pwr_cfg, mac.h:396-404.  base/cmd are kept as one byte each
// instead of the upstream 4-bit bitfields; the interpretation is identical.
struct PowerCfg {
    uint16_t addr;
    uint8_t cv_msk;
    uint8_t intf_msk;
    uint8_t base;
    uint8_t cmd;
    uint8_t msk;
    uint8_t val;
};
static_assert(sizeof(PowerCfg) == 8);

// rtw8852a.c:221-347 rtw8852a_pwron[]: 25 entries = 21 WRITE + 3 POLL + END.
// Entries for SDIO/USB interfaces (0x1086/0x106D) are present but filtered
// out by PWR_INTF_MSK_PCIE.  CV-gated entries: [0] CBV-only; [22],[23] CAV-only.
inline constexpr PowerCfg rtw8852a_pwron[] = {
    {reg::A_PWR_00C6, reg::PWR_CV_MSK_B, reg::PWR_INTF_MSK_PCIE, reg::PWR_BASE_MAC, reg::PWR_CMD_WRITE, 0x40, 0x40}, // CV B, intf PCIE
    {reg::A_PWR_1086, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_SDIO, reg::PWR_BASE_MAC, reg::PWR_CMD_WRITE, 0x01, 0x00}, // CV ALL, intf SDIO
    {reg::A_PWR_1086, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_SDIO, reg::PWR_BASE_MAC, reg::PWR_CMD_POLL, 0x02, 0x02}, // CV ALL, intf SDIO
    {reg::A_PWR_SYS_PW_CTRL_B1, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_ALL, reg::PWR_BASE_MAC, reg::PWR_CMD_WRITE, 0x18, 0x00}, // CV ALL, intf ALL
    {reg::A_PWR_SYS_PW_CTRL_B1, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_ALL, reg::PWR_BASE_MAC, reg::PWR_CMD_WRITE, 0x80, 0x00}, // CV ALL, intf ALL
    {reg::A_PWR_SYS_PW_CTRL_B1, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_ALL, reg::PWR_BASE_MAC, reg::PWR_CMD_WRITE, 0x04, 0x00}, // CV ALL, intf ALL
    {reg::A_PWR_SYS_PW_CTRL_B2, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_ALL, reg::PWR_BASE_MAC, reg::PWR_CMD_POLL, 0x02, 0x02}, // CV ALL, intf ALL
    {reg::A_PWR_SYS_PW_CTRL_B2, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_ALL, reg::PWR_BASE_MAC, reg::PWR_CMD_WRITE, 0x01, 0x01}, // CV ALL, intf ALL
    {reg::A_PWR_SYS_PW_CTRL_B1, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_ALL, reg::PWR_BASE_MAC, reg::PWR_CMD_WRITE, 0x01, 0x01}, // CV ALL, intf ALL
    {reg::A_PWR_SYS_PW_CTRL_B1, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_ALL, reg::PWR_BASE_MAC, reg::PWR_CMD_POLL, 0x01, 0x00}, // CV ALL, intf ALL
    {reg::A_PWR_106D, reg::PWR_CV_MSK_B | reg::PWR_CV_MSK_C, reg::PWR_INTF_MSK_USB, reg::PWR_BASE_MAC, reg::PWR_CMD_WRITE, 0x40, 0x00}, // CV B | C, intf USB
    {reg::A_PWR_PLATFORM_ENABLE, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_ALL, reg::PWR_BASE_MAC, reg::PWR_CMD_WRITE, 0x01, 0x01}, // CV ALL, intf ALL
    {reg::A_PWR_PLATFORM_ENABLE, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_ALL, reg::PWR_BASE_MAC, reg::PWR_CMD_WRITE, 0x01, 0x00}, // CV ALL, intf ALL
    {reg::A_PWR_PLATFORM_ENABLE, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_ALL, reg::PWR_BASE_MAC, reg::PWR_CMD_WRITE, 0x01, 0x01}, // CV ALL, intf ALL
    {reg::A_PWR_PLATFORM_ENABLE, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_ALL, reg::PWR_BASE_MAC, reg::PWR_CMD_WRITE, 0x01, 0x00}, // CV ALL, intf ALL
    {reg::A_PWR_PLATFORM_ENABLE, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_ALL, reg::PWR_BASE_MAC, reg::PWR_CMD_WRITE, 0x01, 0x01}, // CV ALL, intf ALL
    {reg::A_PWR_SYS_ISO_CTRL_EXTEND_B3, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_ALL, reg::PWR_BASE_MAC, reg::PWR_CMD_WRITE, 0x40, 0x00}, // CV ALL, intf ALL
    {reg::A_PWR_SYS_ISO_CTRL_EXTEND, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_ALL, reg::PWR_BASE_MAC, reg::PWR_CMD_WRITE, 0x20, 0x20}, // CV ALL, intf ALL
    {reg::A_PWR_AFE_CTRL1, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_ALL, reg::PWR_BASE_MAC, reg::PWR_CMD_WRITE, 0x1F, 0x00}, // CV ALL, intf ALL
    {reg::A_PWR_02A0, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_ALL, reg::PWR_BASE_MAC, reg::PWR_CMD_WRITE, 0x02, 0x02}, // CV ALL, intf ALL
    {reg::A_PWR_02A2, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_ALL, reg::PWR_BASE_MAC, reg::PWR_CMD_WRITE, 0xE0, 0x00}, // CV ALL, intf ALL
    {reg::A_PWR_0071, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_PCIE, reg::PWR_BASE_MAC, reg::PWR_CMD_WRITE, 0x10, 0x00}, // CV ALL, intf PCIE
    {reg::A_PWR_SYS_SWR_CTRL1, reg::PWR_CV_MSK_A, reg::PWR_INTF_MSK_PCIE, reg::PWR_BASE_MAC, reg::PWR_CMD_WRITE, 0x04, 0x04}, // CV A, intf PCIE
    {reg::A_PWR_02A0, reg::PWR_CV_MSK_A, reg::PWR_INTF_MSK_ALL, reg::PWR_BASE_MAC, reg::PWR_CMD_WRITE, 0xC0, 0x00}, // CV A, intf ALL
    {0xFFFF, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_ALL, 0, reg::PWR_CMD_END, 0x00, 0x00}, // CV ALL, intf ALL
}; // WRITE=21 POLL=3 DELAY=0 END=1

// rtw8852a.c:349-441 rtw8852a_pwroff[]: 18 entries = 15 WRITE + 2 POLL + END.
inline constexpr PowerCfg rtw8852a_pwroff[] = {
    {reg::A_PWR_WLRF_CTRL, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_ALL, reg::PWR_BASE_MAC, reg::PWR_CMD_WRITE, 0xFF, 0x00}, // CV ALL, intf ALL
    {reg::A_PWR_WLRF_CTRL_B1, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_ALL, reg::PWR_BASE_MAC, reg::PWR_CMD_WRITE, 0xFF, 0x00}, // CV ALL, intf ALL
    {reg::A_PWR_SYS_PW_CTRL_B2, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_ALL, reg::PWR_BASE_MAC, reg::PWR_CMD_WRITE, 0x01, 0x01}, // CV ALL, intf ALL
    {reg::A_PWR_SYS_FUNC_EN, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_ALL, reg::PWR_BASE_MAC, reg::PWR_CMD_WRITE, 0x03, 0x00}, // CV ALL, intf ALL
    {reg::A_PWR_SYS_ISO_CTRL_EXTEND_B2, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_ALL, reg::PWR_BASE_MAC, reg::PWR_CMD_WRITE, 0x03, 0x00}, // CV ALL, intf ALL
    {reg::A_PWR_106D, reg::PWR_CV_MSK_B | reg::PWR_CV_MSK_C, reg::PWR_INTF_MSK_USB, reg::PWR_BASE_MAC, reg::PWR_CMD_WRITE, 0x40, 0x40}, // CV B | C, intf USB
    {reg::A_PWR_SYS_PW_CTRL_B1, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_ALL, reg::PWR_BASE_MAC, reg::PWR_CMD_WRITE, 0x02, 0x02}, // CV ALL, intf ALL
    {reg::A_PWR_SYS_PW_CTRL_B1, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_ALL, reg::PWR_BASE_MAC, reg::PWR_CMD_POLL, 0x02, 0x00}, // CV ALL, intf ALL
    {reg::A_PWR_0091, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_PCIE, reg::PWR_BASE_MAC, reg::PWR_CMD_WRITE, 0x01, 0x00}, // CV ALL, intf PCIE
    {reg::A_PWR_0092, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_PCIE, reg::PWR_BASE_MAC, reg::PWR_CMD_WRITE, 0x10, 0x10}, // CV ALL, intf PCIE
    {reg::A_PWR_SYS_PW_CTRL_B1, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_PCIE, reg::PWR_BASE_MAC, reg::PWR_CMD_WRITE, 0x04, 0x04}, // CV ALL, intf PCIE
    {reg::A_PWR_SYS_PW_CTRL_B3, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_USB, reg::PWR_BASE_MAC, reg::PWR_CMD_WRITE, 0x10, 0x00}, // CV ALL, intf USB
    {reg::A_PWR_SYS_PW_CTRL_B3, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_SDIO, reg::PWR_BASE_MAC, reg::PWR_CMD_WRITE, 0x50, 0x00}, // CV ALL, intf SDIO
    {reg::A_PWR_SYS_PW_CTRL_B1, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_SDIO, reg::PWR_BASE_MAC, reg::PWR_CMD_WRITE, 0x18, 0x08}, // CV ALL, intf SDIO
    {reg::A_PWR_SYS_PW_CTRL_B1, reg::PWR_CV_MSK_C | reg::PWR_CV_MSK_D | reg::PWR_CV_MSK_E | reg::PWR_CV_MSK_F | reg::PWR_CV_MSK_G, reg::PWR_INTF_MSK_USB, reg::PWR_BASE_MAC, reg::PWR_CMD_WRITE, 0x18, 0x08}, // CV C | D | E | F | G, intf USB
    {reg::A_PWR_1086, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_SDIO, reg::PWR_BASE_MAC, reg::PWR_CMD_WRITE, 0x01, 0x01}, // CV ALL, intf SDIO
    {reg::A_PWR_1086, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_SDIO, reg::PWR_BASE_MAC, reg::PWR_CMD_POLL, 0x02, 0x00}, // CV ALL, intf SDIO
    {0xFFFF, reg::PWR_CV_MSK_ALL, reg::PWR_INTF_MSK_ALL, 0, reg::PWR_CMD_END, 0x00, 0x00}, // CV ALL, intf ALL
}; // WRITE=15 POLL=2 DELAY=0 END=1

// Sanity anchors checked again by rtw8852a_early_selftest().
inline constexpr std::size_t kPwronCount = std::size(rtw8852a_pwron);
inline constexpr std::size_t kPwroffCount = std::size(rtw8852a_pwroff);
static_assert(kPwronCount == 25, "rtw8852a_pwron must have 25 entries (rtw8852a.c:221-347)");
static_assert(kPwroffCount == 18, "rtw8852a_pwroff must have 18 entries (rtw8852a.c:349-441)");
static_assert(rtw8852a_pwron[kPwronCount - 1].cmd == reg::PWR_CMD_END);
static_assert(rtw8852a_pwroff[kPwroffCount - 1].cmd == reg::PWR_CMD_END);

// mac.c:1249-1341 (pwr_cmd_poll / rtw89_mac_sub_pwr_seq / rtw89_mac_pwr_seq).
// Runs one table for chip version `cv` (0=CAV, 1=CBV, ...) on interface mask
// `intf_msk` (PWR_INTF_MSK_PCIE for 8852AE).  For every entry:
//   - skip unless (intf_msk & cfg.intf_msk) && ((1 << cv) & cfg.cv_msk);
//   - WRITE: 8-bit read-modify-write, val = (old & ~msk) | (cfg.val & msk);
//   - POLL : read8 until (val & msk) == (cfg.val & msk); first read is
//            immediate, then up to PWR_POLL_CNT (2000) retries, 1 ms apart
//            (upstream read_poll_timeout(1000, 1000*2000)); timeout -> EBUSY;
//   - DELAY: cfg.val == PWR_DELAY_US -> delay cfg.addr microseconds,
//            otherwise -> delay cfg.addr milliseconds (fsleep(addr * 1000));
//   - END  : stop.
// On failure `error` is a diagnostic string and false is returned.
bool run_power_sequence(RegProxy& proxy, std::span<const PowerCfg> seq, uint8_t cv,
                        uint8_t intf_msk, std::string& error, const Logger& log = {});

// ===========================================================================
// 2. Chip version
// ===========================================================================

// core.c:7243-7260 rtw89_read_chip_ver, RTL8852A branch only:
//   cv = R_AX_SYS_CFG1[15:12];
//   if (cv <= CHIP_CBV) cv = (read32(R_AX_GPIO0_7_FUNC_SEL) == 0xDEADBEEF)
//                              ? CHIP_CAV : CHIP_CBV;
// 8852A has no ACV (XTAL SI) and no AID: hal->acv = hal->aid = 0.
bool read_chip_ver(RegProxy& proxy, EarlyState& state, std::string& error,
                   const Logger& log = {});

// ===========================================================================
// 3. Power on / off
// ===========================================================================

// rtw89_mac_pwr_on (mac.c:1588-1601) / rtw89_mac_power_switch(true)
// (mac.c:1521-1586), PCIe, 8852A:
//   1. reset_pwr_state_ax (mac.c:4110): R_AX_IC_PWR_STATE.WLMAC_PWR_STE ==
//      MAC_AX_MAC_ON -> EBUSY; on failure: power off, then retry the whole
//      power-on path exactly once (that is what rtw89_mac_pwr_on does);
//   2. rtw8852a_pwron[] through the interpreter with cv = state.cv;
//   3. efuse_read_fw_secure_ax (efuse.c:484): physical eFuse 0x5EC..0x5ED
//      -> state.secure (a failed read is ignored, as in mac.c:1560);
//   4. rtw89_mac_update_scoreboard(MAC_AX_NOTIFY_TP_MAJOR = 0x81):
//      write8(R_AX_SCOREBOARD + 3, 0x81)   (rtw8852a.c:2504 btc_sb).
// clr_aon_intr is NULL for AX (mac.c:7566) and has no counterpart here.
// state.cv is read first when state.chip_ver_read is false.
// PCIe (8852AE) only: rtw89_mac_power_switch_boot_mode() (mac.c:1480) is a
// USB-only step and reset_pwr_state_ax's USB -EAGAIN quirk does not apply.
// The RTW89_FLAG_FW_RDY -> __rtw89_leave_ps_mode() path (mac.c:1544-1545) is
// not included: this stage runs before any firmware is loaded.
bool power_on(RegProxy& proxy, EarlyState& state, std::string& error,
              const Logger& log = {});

// rtw89_mac_pwr_off (mac.c:1603-1608): rtw89_mac_set_vcore_reset() is a no-op
// while thermal_prot_vlv == 0 (mac.h:1483-1493), then
// rtw89_mac_power_switch(false):
//   rtw8852a_pwroff[] -> clear flags -> rtw89_mac_update_scoreboard(
//   MAC_AX_NOTIFY_PWR_MAJOR = 0x80) = write8(R_AX_SCOREBOARD + 3, 0x80).
// Unconditional, like upstream.  Clears state.powered on success.
// Omitted (see power_on): the FW_RDY leave-PS-mode step and the "unplugged"
// no-IO shortcut (mac.c:1535-1543); neither exists in the probe-stage flow.
bool power_off(RegProxy& proxy, EarlyState& state, std::string& error,
               const Logger& log = {});

// ===========================================================================
// 4. eFuse / phycap / secure selector (hardware readback)
// ===========================================================================

inline constexpr std::size_t kSecCtrlEfuseSize = 4;  // rtw8852a.c:2444
inline constexpr std::size_t kPhysicalEfuseSize = 1216; // rtw8852a.c:2445
inline constexpr std::size_t kLogicalEfuseSize = 1536;  // rtw8852a.c:2446
inline constexpr std::size_t kLimitEfuseSize = 1152;    // rtw8852a.c:2447
inline constexpr std::size_t kPhycapAddress = 0x580;    // rtw8852a.c:2451
inline constexpr std::size_t kPhycapSize = 128;         // rtw8852a.c:2452
inline constexpr std::size_t kEfuseReadRetries = 5;     // efuse.c:217-231
inline constexpr uint32_t kEfuseReadyTimeoutUs = 1000000; // efuse.c:126-128

// efuse.c:113-137 rtw89_dump_physical_efuse_map_ddv wrapped by
// rtw89_dump_physical_efuse_map (efuse.c:211-235), 8852A path:
//   - rtw89_enable/disable_efuse_pwr_cut_ddv return immediately for RTL8852A
//     (efuse.c:79-80, 98-99) and rtw89_cnv_efuse_state_ax is a no-op
//     (efuse.c:140-143);
//   - rtw89_switch_efuse_bank(WIFI): R_AX_EFUSE_CTRL_1[9:8] = 0, verify by
//     read-back (efuse.c:42-66);
//   - for each byte address: write32(R_AX_EFUSE_CTRL,
//     FIELD_PREP(B_AX_EF_ADDR_MASK, addr) & ~B_AX_EF_RDY), poll B_AX_EF_RDY
//     (1 us interval, 1 s timeout, first poll immediate), byte = ctl & 0xff;
//   - whole dump is retried up to 5 times.
// Upstream ignores rtw89_switch_efuse_bank()'s return value; here a failed
// bank switch fails that attempt (and is retried).  `addr` must fit the
// 11-bit B_AX_EF_ADDR_MASK field (addr + size <= 2048).
bool read_physical_efuse(RegProxy& proxy, uint32_t addr, std::span<uint8_t> out,
                         std::string& error, const Logger& log = {});

// efuse.c:281-348 rtw89_parse_efuse_map_ax + rtw8852a_read_efuse
// (rtw8852a.c:703-730) + rtw8852a_phycap_parsing_* (rtw8852a.c:732-875).
//  1. read16(R_AX_SYS_WL_EFUSE_CTRL) & B_AX_AUTOLOAD_SUS -> state.efuse_valid
//     (only a warning when clear, upstream proceeds);
//  2. physical eFuse 0..1215 -> state.physical;
//  3. logical expand 1216 -> 1536 -> state.logical + state.efuse;
//  4. physical phycap 0x580..0x5FF -> state.phycap + state.phycap_fields;
//  5. secure selector physical 0x5EC..0x5ED -> state.secure (it is normally
//     already read by power_on; read again here if it was not).
// state.efuse_loaded is set only when all steps succeeded.
bool read_efuse(RegProxy& proxy, EarlyState& state, std::string& error,
                const Logger& log = {});

// Convenience for the probe stage, mirroring the early part of
// rtw89_chip_info_setup (core.c:7495-7557): read CV -> power on -> read
// eFuse/phycap -> power off again (always, also on failure).  On return
// state.powered == false.  The firmware + MAC/PHY stages then power on again
// themselves (Linux does the same: rtw89_mac_preinit -> rtw89_mac_pwr_on).
bool probe_chip(RegProxy& proxy, EarlyState& state, std::string& error,
                const Logger& log = {});

// ===========================================================================
// 5. Pure eFuse parsing (no RegProxy; offline-testable)
// ===========================================================================

// TSSI group sizes, core.h:7074-7082.
inline constexpr std::size_t kTssiTrimChGroupNum = 8;
inline constexpr std::size_t kTssiCckChGroupNum = 6;
inline constexpr std::size_t kTssiMcs2gChGroupNum = 5;
inline constexpr std::size_t kTssiMcs5gChGroupNum = 14;
inline constexpr std::size_t kTssiMcsChGroupNum = kTssiMcs2gChGroupNum + kTssiMcs5gChGroupNum; // 19
inline constexpr std::size_t kRfPathNum = 2; // RF_PATH_NUM_8852A, rtw8852a.h:11

// Logical-map offsets, computed from the __packed struct rtw8852a_efuse
// (rtw8852a.h:24-81) and verified with clang offsetof.  NOTE: map->e.mac_addr
// is at 0x400 (not 0x402) and map->u.mac_addr at 0x438 (not 0x43A); the
// union starts right after rsvd9[0xf2] at 0x30e + 0xf2 = 0x400.
namespace efuse_off {
inline constexpr std::size_t kPathATssi = 0x210;
inline constexpr std::size_t kPathBTssi = 0x23A;
inline constexpr std::size_t kChannelPlan = 0x2B8;
inline constexpr std::size_t kXtalK = 0x2B9;
inline constexpr std::size_t kIqkLck = 0x2BB;
inline constexpr std::size_t kEepromVersion = 0x2C4;
inline constexpr std::size_t kCustomerId = 0x2C5;
inline constexpr std::size_t kTxBbSwing2g = 0x2C6;
inline constexpr std::size_t kTxBbSwing5g = 0x2C7;
inline constexpr std::size_t kTxCaliPwrTrkMode = 0x2C8;
inline constexpr std::size_t kTrxPathSelection = 0x2C9;
inline constexpr std::size_t kRfeType = 0x2CA;
inline constexpr std::size_t kCountryCode = 0x2CB;
inline constexpr std::size_t kPathATherm = 0x2D0;
inline constexpr std::size_t kPathBTherm = 0x2D1;
inline constexpr std::size_t kMacPcie = 0x400; // struct rtw8852ae_efuse mac_addr
inline constexpr std::size_t kMacUsb = 0x438;  // struct rtw8852au_efuse mac_addr (rsvd[0x38])
// struct rtw8852a_tssi_offset (rtw8852a.h:27-32), 32 bytes.
inline constexpr std::size_t kTssiCck = 0x00;       // [6]
inline constexpr std::size_t kTssiBw40 = 0x06;      // [5]  TSSI_MCS_2G_CH_GROUP_NUM
inline constexpr std::size_t kTssiBw40OneS5g = 0x12; // [14] TSSI_MCS_5G_CH_GROUP_NUM
inline constexpr std::size_t kTssiSize = 0x20;
} // namespace efuse_off

// Highest logical byte parse_efuse_fields() reads (+1).
inline constexpr std::size_t kEfuseFieldsExtent = efuse_off::kMacUsb + 6;
static_assert(kEfuseFieldsExtent <= kLogicalEfuseSize);

// Raw TSSI offset block.  `mcs` mirrors rtw8852a_efuse_parsing_tssi()
// (rtw8852a.c:672-701): tssi->tssi_mcs[path] = bw40_tssi[5] ++ bw40_1s_tssi_5g[14].
struct TssiOffset {
    std::array<uint8_t, kTssiCckChGroupNum> cck{};
    std::array<uint8_t, kTssiMcs2gChGroupNum> bw40_2g{};
    std::array<uint8_t, kTssiMcs5gChGroupNum> bw40_1s_5g{};
    std::array<uint8_t, kTssiMcsChGroupNum> mcs{};
};

// Fields rtw8852a_read_efuse() (rtw8852a.c:703-730) and its TSSI helper copy
// out of the logical map, plus a few neighbouring calibration bytes that are
// useful for bring-up logs.  Defaults are the "blank eFuse" value 0xFF.
struct EfuseFields {
    uint8_t rfe_type = 0xFF;
    std::array<uint8_t, 2> country_code{0xFF, 0xFF};
    uint8_t xtal_k = 0xFF;      // -> efuse->xtal_cap
    uint8_t channel_plan = 0xFF;
    uint8_t iqk_lck = 0xFF;
    uint8_t eeprom_version = 0xFF;
    uint8_t customer_id = 0xFF;
    uint8_t tx_bb_swing_2g = 0xFF;
    uint8_t tx_bb_swing_5g = 0xFF;
    uint8_t tx_cali_pwr_trk_mode = 0xFF;
    uint8_t trx_path_selection = 0xFF;
    std::array<uint8_t, 2> thermal{0xFF, 0xFF}; // path_a_therm, path_b_therm (rtw8852a.c:679-680)
    std::array<uint8_t, 6> mac{};     // PCIe: map->e.mac_addr (0x400)
    std::array<uint8_t, 6> mac_usb{}; // USB:  map->u.mac_addr (0x438), informational
    std::array<TssiOffset, kRfPathNum> tssi{};
};

// Baseline validity test for a MAC read from eFuse (not an upstream function;
// it only filters the blank patterns 00:00:00:00:00:00 and FF:..:FF).
inline bool mac_looks_valid(const std::array<uint8_t, 6>& mac) {
    bool all_ff = true, all_00 = true;
    for (uint8_t b : mac) {
        all_ff = all_ff && b == 0xFF;
        all_00 = all_00 && b == 0x00;
    }
    return !all_ff && !all_00;
}

// efuse.c:238-279 rtw89_dump_logical_efuse_map, fixed 8852A sizes:
//   physical_map 1216 bytes, logical_map 1536 bytes, sec_ctrl_size 4.
// logical_map is first filled with 0xFF.
//   phy_idx = 4; while (phy_idx < 1216 - 4):
//     hdr1 = map[phy_idx], hdr2 = map[phy_idx+1]; stop if either is 0xFF;
//     blk_idx = ((hdr2 & 0xf0) >> 4) | ((hdr1 & 0x0f) << 4);
//     word_en = hdr2 & 0xf;            // bit i SET means word i is absent
//     phy_idx += 2;
//     for i in 0..3: if (word_en & BIT(i)) continue;
//       log_idx = blk_idx * 8 + i * 2;
//       if (phy_idx + 1 > 1216 - 4 - 1 || log_idx + 1 > 1536) -> error;
//       logical_map[log_idx..log_idx+1] = physical_map[phy_idx..phy_idx+1];
//       phy_idx += 2;
// Returns false (with *error set, when non-null) for wrong span sizes or a
// header that points outside either map.  A 0xFF header is a normal end.
bool expand_logical_efuse(std::span<const uint8_t> physical, std::span<uint8_t> logical,
                          std::string* error = nullptr);

// Copies EfuseFields out of a logical map (at least kEfuseFieldsExtent bytes,
// normally the full 1536).  Returns false with *error set when too short.
bool parse_efuse_fields(std::span<const uint8_t> logical, EfuseFields& out,
                        std::string* error = nullptr);

// Full pure pipeline: 1216-byte physical map -> expand -> fields, keeping the
// raw physical map, the expanded logical map and the decoded fields.  This is
// the function to feed with captured/synthetic eFuse images.
struct ParsedEfuse {
    std::array<uint8_t, kPhysicalEfuseSize> physical{};
    std::array<uint8_t, kLogicalEfuseSize> logical{};
    EfuseFields fields{};
};
bool parse_efuse_map(std::span<const uint8_t> physical, ParsedEfuse& out,
                     std::string* error = nullptr);

// rtw8852a_phycap_parsing_tssi / _thermal_trim / _pa_bias_trim
// (rtw8852a.c:732-858), from the 128-byte phycap map at physical 0x580:
//   tssi_trim[0][j]     = map[0x5D6 - 0x580 - j]   j=0..7  (decreasing)
//   tssi_trim[1][j]     = map[0x5AB - 0x580 - j]
//   thermal_trim[0..1]  = map[0x5DF - 0x580], map[0x5DC - 0x580]
//   pa_bias_trim[0..1]  = map[0x5DE - 0x580], map[0x5DB - 0x580]
// pg_* flags are true when any trim byte is != 0xFF.  If no TSSI trim byte is
// programmed, Linux zeroes the whole tssi_trim array (:752-756) - done here
// too.  The raw 128 bytes are always preserved.
struct PhycapFields {
    std::array<uint8_t, kPhycapSize> raw{};
    std::array<std::array<uint8_t, kTssiTrimChGroupNum>, kRfPathNum> tssi_trim{};
    bool pg_tssi = false;
    std::array<uint8_t, kRfPathNum> thermal_trim{0xFF, 0xFF};
    bool pg_thermal_trim = false;
    std::array<uint8_t, kRfPathNum> pa_bias_trim{0xFF, 0xFF};
    bool pg_pa_bias_trim = false;
};
bool parse_phycap(std::span<const uint8_t> phycap, PhycapFields& out,
                  std::string* error = nullptr);

// rtw8852a_thermal_trim()'s __thm_setting macro (rtw8852a.c:786,795-800):
//   ((raw & 0x1) << 3) | ((raw & 0x1f) >> 1)
// rtw8852a_pa_bias_trim() (:834-851) uses the low nibble for 2G (RR_BIASA_TXG)
// and the high nibble for 5G (RR_BIASA_TXA); those helpers only decode, the
// RF writes belong to the PHY/power-trim stage.
inline constexpr uint8_t thermal_trim_setting(uint8_t raw) {
    return static_cast<uint8_t>(((raw & 0x01u) << 3) | ((raw & 0x1Fu) >> 1));
}
inline constexpr uint8_t pa_bias_2g(uint8_t raw) { return static_cast<uint8_t>(raw & 0x0Fu); }
inline constexpr uint8_t pa_bias_5g(uint8_t raw) { return static_cast<uint8_t>((raw >> 4) & 0x0Fu); }

// efuse.c:484-521 rtw89_efuse_read_fw_secure_ax + rtw89_efuse_recognize_mss_*.
// Input: physical eFuse bytes b1 = 0x5EC, b2 = 0x5ED.  Mirrors the upstream
// quirks exactly (including the 8852A/8852B-shared v0/v1 heuristics; only the
// RTL8852B special case "b1 == 0xFF && b2 == 0x6E" in v1 is intentionally
// absent because rtw8852a never takes it).
struct SecureSelectorInfo {
    std::array<uint8_t, 2> raw{0xFF, 0xFF};
    bool blank = true;       // both bytes 0xFF -> upstream returns early
    bool can_mss_v0 = false; // matched otp_key_info_*[i]
    bool can_mss_v1 = false; // valid mss_dev_type nibble
    bool secure_boot = false;
    uint8_t mss_index = 0;
    uint8_t mss_dev_type = 0xFF; // rtw89_fw_mss_dev_type: 0..3, 0xF DEF, 0xFF INV
    uint8_t mss_cust_idx = 0;
    uint8_t mss_key_num = 0;
};
SecureSelectorInfo parse_secure_selector(uint8_t b1, uint8_t b2);

// ===========================================================================
// 6. State, formatting, offline selftest
// ===========================================================================

// All data the early stage produces.  Value-initialised == "nothing done".
struct EarlyState {
    uint8_t cv = 0;          // CHIP_CAV(0) / CHIP_CBV(1) / CHIP_CCV(2) / ...
    bool chip_ver_read = false;
    bool powered = false;
    bool efuse_valid = false;    // AUTOLOAD_SUS seen (efuse.c:300-303)
    bool efuse_loaded = false;   // read_efuse() completed
    bool secure_selector_read = false;

    std::array<uint8_t, kPhysicalEfuseSize> physical{};
    std::array<uint8_t, kLogicalEfuseSize> logical{};
    std::array<uint8_t, kPhycapSize> phycap{};
    EfuseFields efuse{};
    PhycapFields phycap_fields{};
    SecureSelectorInfo secure{};
};

// "CAV" / "CBV" / "CCV" / "CV?".
const char* cv_name(uint8_t cv) noexcept;

// "02:11:22:33:44:55" or "--" for a single byte; accepts 6 bytes (or 0 -> "--").
std::string format_mac(std::span<const uint8_t> mac);
std::string format_efuse_fields(const EfuseFields& fields);
std::string format_phycap(const PhycapFields& phycap);
std::string describe(const EarlyState& state);

// Pure offline selftest (no hardware, no RegProxy).  Covers: power table
// shape/mask/address/CV/intf legality; interpreter semantics through a fake
// register file (RMW, CV/intf filtering, POLL success/timeout, DELAY us/ms,
// full pwron/pwroff runs); eFuse logical expansion, field extraction, phycap
// decode and secure-selector decode on synthetic data.
// Returns the number of failed checks (0 == pass).  When `report` is
// non-null, one "ok   ..."/"FAIL ..." line per check is appended.
int rtw8852a_early_selftest(std::string* report = nullptr);

} // namespace rtw89::ax
