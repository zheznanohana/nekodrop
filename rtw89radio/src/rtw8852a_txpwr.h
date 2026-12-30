// SPDX-License-Identifier: GPL-2.0-only
// RTL8852AE (AX) 2.4 GHz / 5 GHz 20 MHz TX power plans derived from Linux
// rtw8852a_table.c defaults and phy.c rtw89_phy_set_txpwr_*_ax.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace rtw89::ax {

struct Rtw8852aTxpwrWrite {
  const char* name = nullptr;
  std::uint32_t address = 0;
  std::uint32_t mask = 0xffffffffu;
  std::uint32_t value = 0;
};

struct Rtw8852aTxpwrPlan {
  std::vector<Rtw8852aTxpwrWrite> writes;
  std::uint8_t channel = 0;
  std::uint8_t bandwidth_mhz = 20;
  // MAC-unit values (txpwr_factor_mac = 1, 0.5 dBm/LSB) for quick logs.
  std::uint32_t ofdm6_mac = 0;   // NSS1/non-BF limit byte for OFDM
  std::uint32_t ofdm6_tx_agc = 0; // byrate MAC byte for OFDM6
};

// Builds the same direct MAC writes as rtw8852a_set_txpwr for a 2.4 GHz
// 20 MHz channel 1..14:
//   rtw89_phy_set_txpwr_byrate_ax  -> R_AX_PWR_BY_RATE_TABLE0..TABLE10
//   rtw89_phy_set_txpwr_offset_ax -> R_AX_PWR_RATE_OFST_CTRL[19:0]
//   rtw89_phy_set_txpwr_limit_ax  -> two 40-byte R_AX_PWR_LMT pages
//   rtw89_phy_set_txpwr_limit_ru_ax -> two 24-byte R_AX_PWR_RU_LMT pages
// Source is Linux's static rtw89_8852a_dflt_parms (WW regulatory entries,
// RFE defaults), converted RF->MAC with arithmetic >>1.  Firmware ELM RFE1
// overrides, SAR, country/TPC tables and antenna-gain correction are not
// implemented; this is intentionally a conservative bring-up power table.
[[nodiscard]] bool rtw8852a_build_txpwr_plan_2g20(
    std::uint8_t channel, Rtw8852aTxpwrPlan& plan, std::string& error);

// M4: same 44 direct MAC writes for 5 GHz 20 MHz, Linux static Worldwide
// default parameters (non-UNII-4 legal channels 36..64,100..144,149..165 step4).
// byrate (11 dwords) and offset (0) are shared with 2.4G. The two 40-byte
// limit pages and two 24-byte RU-limit pages are per-channel 5G values
// (CCK fields zero; only OFDM + mcs_20m[0] filled per Linux 20M AX layout).
// This is a bring-up static WW table, not country/TPC/DFS/SAR certification.
[[nodiscard]] bool rtw8852a_build_txpwr_plan_5g20(
    std::uint8_t channel, Rtw8852aTxpwrPlan& plan, std::string& error);

} // namespace rtw89::ax
