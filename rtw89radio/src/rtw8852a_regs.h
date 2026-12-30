// SPDX-License-Identifier: GPL-2.0-only
// RTL8852A (RTW89_CHIP_AX, PCI 10EC:8852) register constants for the early
// power-on / power-off / eFuse module.
//
// Every value below was copied from the Linux rtw89 reference snapshot in
// research/linux-8852a/linux/ (torvalds/linux commit
// 204d9a62039b78714199e4e77b03d07618af1f3e).  The defining header and line
// are cited on each entry.  Upstream names (R_AX_* register offsets, B_AX_*
// field masks) are kept verbatim so the table can be diffed against reg.h.
// This header only defines constants; other AX stages may add their own
// section below the existing ones.
#pragma once

#include <cstdint>

namespace rtw89::ax::reg {

// ---------------------------------------------------------------------------
// Chip version (rtw89_read_chip_ver, core.c:7243-7260)
// ---------------------------------------------------------------------------
inline constexpr uint32_t R_AX_SYS_CFG1 = 0x00F0u;          // reg.h:195
inline constexpr uint32_t B_AX_CHIP_VER_MASK = 0x0000F000u; // reg.h:196, GENMASK(15, 12)
inline constexpr uint32_t R_AX_GPIO0_7_FUNC_SEL = 0x02D0u;  // reg.h:297
inline constexpr uint32_t RTW89_R32_DEAD = 0xDEADBEEFu;     // core.h:52

// enum rtw89_cv, core.h:201-204 (only CAV/CBV are reachable on 8852A).
inline constexpr uint8_t CHIP_CAV = 0;
inline constexpr uint8_t CHIP_CBV = 1;
inline constexpr uint8_t CHIP_CCV = 2;

// ---------------------------------------------------------------------------
// Reset / power state and scoreboard (mac.c:1506, 1521, 4110; rtw8852a.c:2504)
// ---------------------------------------------------------------------------
inline constexpr uint32_t R_AX_IC_PWR_STATE = 0x03F0u;          // reg.h:329
inline constexpr uint32_t B_AX_WLMAC_PWR_STE_MASK = 0x00000300u; // reg.h:331, GENMASK(9, 8)
inline constexpr uint32_t MAC_AX_MAC_OFF = 0u;                  // reg.h:332
inline constexpr uint32_t MAC_AX_MAC_ON = 1u;                   // reg.h:333
inline constexpr uint32_t MAC_AX_MAC_LPS = 2u;                  // reg.h:334

inline constexpr uint32_t R_AX_SCOREBOARD = 0x00ACu; // reg.h:156
inline constexpr uint8_t MAC_AX_NOTIFY_TP_MAJOR = 0x81u;  // reg.h:161
inline constexpr uint8_t MAC_AX_NOTIFY_PWR_MAJOR = 0x80u; // reg.h:162

// ---------------------------------------------------------------------------
// eFuse (efuse.c:42, 113, 238, 281; efuse.h:14-17)
// ---------------------------------------------------------------------------
inline constexpr uint32_t R_AX_SYS_WL_EFUSE_CTRL = 0x000Au; // reg.h:8
inline constexpr uint16_t B_AX_AUTOLOAD_SUS = 0x0020u;      // reg.h:9, BIT(5)

inline constexpr uint32_t R_AX_EFUSE_CTRL_1 = 0x0038u;      // reg.h:54
inline constexpr uint32_t B_AX_EF_CELL_SEL_MASK = 0x00000300u; // reg.h:61, GENMASK(9, 8)

inline constexpr uint32_t R_AX_EFUSE_CTRL = 0x0030u;        // reg.h:63
inline constexpr uint32_t B_AX_EF_MODE_SEL_MASK = 0xC0000000u; // reg.h:64, GENMASK(31, 30)
inline constexpr uint32_t B_AX_EF_RDY = 0x20000000u;        // reg.h:65, BIT(29)
inline constexpr uint32_t B_AX_EF_COMP_RESULT = 0x10000000u; // reg.h:66, BIT(28)
inline constexpr uint32_t B_AX_EF_ADDR_MASK = 0x07FF0000u;  // reg.h:67, GENMASK(26, 16)
inline constexpr uint32_t B_AX_EF_DATA_MASK = 0x0000FFFFu;  // reg.h:68, GENMASK(15, 0)

// R_AX_EFUSE_CTRL_1_V1 aliases R_AX_EFUSE_CTRL_1 (reg.h:70); 8852A does not
// use burst mode (only RTL8852B CAV does), kept for completeness.
inline constexpr uint32_t R_AX_EFUSE_CTRL_1_V1 = 0x0038u;   // reg.h:70
inline constexpr uint32_t B_AX_EF_ENT = 0x80000000u;        // reg.h:71, BIT(31)
inline constexpr uint32_t B_AX_EF_BURST = 0x00080000u;      // reg.h:72, BIT(19)

// enum rtw89_efuse_bank, efuse.c:31-34.
inline constexpr uint32_t RTW89_EFUSE_BANK_WIFI = 0u;
inline constexpr uint32_t RTW89_EFUSE_BANK_BT = 1u;

// efuse.c:15, 24-27 and efuse.h:14-17.  Physical (DDV) addresses.
inline constexpr uint32_t EFUSE_EXTERNALPN_ADDR_AX = 0x5ECu;
inline constexpr uint32_t EF_FV_OFSET = 0x5EAu;
inline constexpr uint8_t EF_CV_MASK = 0xF0u;
inline constexpr uint8_t EF_CV_INV = 15u;

// (chip_info sizes -- physical 1216, logical 1536, phycap 0x580/128 -- are
//  defined in rtw8852a_early.h as byte counts.)

// ---------------------------------------------------------------------------
// Power-sequence tables (rtw8852a.c:221-441) and their interpreter
// (mac.c:1249-1341; constants at mac.h:632, 634-657, 659-660).
// ---------------------------------------------------------------------------
// 8-bit register windows used by the power tables.  The tables address the
// MAC byte-wise through read8/write8; where reg.h names the containing
// 32-bit register it is noted.  Addresses beyond 0x0FFF (0x106D, 0x1086) are
// the SDIO-flavoured table entries and are filtered out for PCIe.
inline constexpr uint16_t A_PWR_SYS_FUNC_EN = 0x0002u;         // reg.h:17  R_AX_SYS_FUNC_EN
inline constexpr uint16_t A_PWR_SYS_PW_CTRL_B1 = 0x0005u;      // reg.h:21  R_AX_SYS_PW_CTRL + 1
inline constexpr uint16_t A_PWR_SYS_PW_CTRL_B2 = 0x0006u;      // reg.h:21  R_AX_SYS_PW_CTRL + 2
inline constexpr uint16_t A_PWR_SYS_PW_CTRL_B3 = 0x0007u;      // reg.h:21  R_AX_SYS_PW_CTRL + 3
inline constexpr uint16_t A_PWR_SYS_SWR_CTRL1 = 0x0010u;       // reg.h:40  R_AX_SYS_SWR_CTRL1
inline constexpr uint16_t A_PWR_AFE_CTRL1 = 0x0024u;           // reg.h:2122 R_AX_AFE_CTRL1
inline constexpr uint16_t A_PWR_0071 = 0x0071u;                // no R_AX_* name in reg.h
inline constexpr uint16_t A_PWR_SYS_ISO_CTRL_EXTEND = 0x0080u; // reg.h:2131 R_AX_SYS_ISO_CTRL_EXTEND
inline constexpr uint16_t A_PWR_SYS_ISO_CTRL_EXTEND_B2 = 0x0082u; // R_AX_SYS_ISO_CTRL_EXTEND + 2
inline constexpr uint16_t A_PWR_SYS_ISO_CTRL_EXTEND_B3 = 0x0083u; // R_AX_SYS_ISO_CTRL_EXTEND + 3
inline constexpr uint16_t A_PWR_PLATFORM_ENABLE = 0x0088u;     // reg.h:143 R_AX_PLATFORM_ENABLE
inline constexpr uint16_t A_PWR_0091 = 0x0091u;                // no R_AX_* name in reg.h
inline constexpr uint16_t A_PWR_0092 = 0x0092u;                // no R_AX_* name in reg.h
inline constexpr uint16_t A_PWR_00C6 = 0x00C6u;                // no R_AX_* name in reg.h
inline constexpr uint16_t A_PWR_02A0 = 0x02A0u;                // no R_AX_* name in reg.h
inline constexpr uint16_t A_PWR_02A2 = 0x02A2u;                // no R_AX_* name in reg.h
inline constexpr uint16_t A_PWR_WLRF_CTRL = 0x02F0u;           // reg.h:322 R_AX_WLRF_CTRL
inline constexpr uint16_t A_PWR_WLRF_CTRL_B1 = 0x02F1u;        // R_AX_WLRF_CTRL + 1
inline constexpr uint16_t A_PWR_106D = 0x106Du;                // SDIO/USB entry, no R_AX_* name
inline constexpr uint16_t A_PWR_1086 = 0x1086u;                // SDIO entry, no R_AX_* name

inline constexpr uint32_t SDIO_LOCAL_BASE_ADDR = 0x80000000u; // mac.h:632

// struct rtw89_pwr_cfg command / mask encodings, mac.h:634-660.
inline constexpr uint8_t PWR_CMD_WRITE = 0u;
inline constexpr uint8_t PWR_CMD_POLL = 1u;
inline constexpr uint8_t PWR_CMD_DELAY = 2u;
inline constexpr uint8_t PWR_CMD_END = 3u;

inline constexpr uint8_t PWR_BASE_MAC = 0u;
inline constexpr uint8_t PWR_BASE_USB = 1u;
inline constexpr uint8_t PWR_BASE_PCIE = 2u;
inline constexpr uint8_t PWR_BASE_SDIO = 3u;

inline constexpr uint8_t PWR_INTF_MSK_SDIO = 0x01u; // BIT(0)
inline constexpr uint8_t PWR_INTF_MSK_USB = 0x02u;  // BIT(1)
inline constexpr uint8_t PWR_INTF_MSK_PCIE = 0x04u; // BIT(2)
inline constexpr uint8_t PWR_INTF_MSK_ALL = 0x07u;

inline constexpr uint8_t PWR_CV_MSK_A = 0x01u; // BIT(0) -> CHIP_CAV
inline constexpr uint8_t PWR_CV_MSK_B = 0x02u; // BIT(1) -> CHIP_CBV
inline constexpr uint8_t PWR_CV_MSK_C = 0x04u; // BIT(2) -> CHIP_CCV
inline constexpr uint8_t PWR_CV_MSK_D = 0x08u;
inline constexpr uint8_t PWR_CV_MSK_E = 0x10u;
inline constexpr uint8_t PWR_CV_MSK_F = 0x20u;
inline constexpr uint8_t PWR_CV_MSK_G = 0x40u;
inline constexpr uint8_t PWR_CV_MSK_TEST = 0x80u;
inline constexpr uint8_t PWR_CV_MSK_ALL = 0xFFu;

inline constexpr uint8_t PWR_DELAY_US = 0u; // mac.h:659
inline constexpr uint8_t PWR_DELAY_MS = 1u; // mac.h:660

inline constexpr int PWR_POLL_CNT = 2000; // mac.c:1249; timeout 1000 * PWR_POLL_CNT us
inline constexpr uint32_t PWR_POLL_SLEEP_US = 1000u; // mac.c:1261

} // namespace rtw89::ax::reg
