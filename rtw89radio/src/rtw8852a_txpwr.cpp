// SPDX-License-Identifier: GPL-2.0-only
// Generated from Linux rtw8852a_table.c static rtw89_8852a_dflt_parms via the
// AX runtime conversions in phy.c.  Values are MAC units (RF >> 1).
#include "rtw8852a_txpwr.h"

#include <array>
#include <sstream>

namespace rtw89::ax {
namespace {
constexpr std::int8_t kLmt_cck20_n0[14] = {28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 24, 38};
constexpr std::int8_t kLmt_cck20_n1[14] = {22, 22, 22, 22, 22, 22, 22, 22, 22, 22, 22, 22, 19, 32};
constexpr std::int8_t kLmt_cck40_n0[14] = {0, 0, 29, 29, 29, 29, 23, 23, 23, 16, 16, 0, 0, 0};
constexpr std::int8_t kLmt_cck40_n1[14] = {0, 0, 23, 23, 23, 23, 23, 23, 23, 12, 12, 0, 0, 0};
constexpr std::int8_t kLmt_ofdm_n0[14] = {29, 29, 29, 29, 29, 29, 29, 29, 29, 29, 29, 28, 26, 0};
constexpr std::int8_t kLmt_ofdm_n1[14] = {23, 23, 23, 23, 23, 23, 23, 23, 23, 23, 23, 21, 20, 0};
constexpr std::int8_t kLmt_mcs_n0_bf0[14] = {29, 29, 29, 29, 29, 29, 29, 29, 29, 29, 29, 27, 25, 0};
constexpr std::int8_t kLmt_mcs_n0_bf1[14] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
constexpr std::int8_t kLmt_mcs_n1_bf0[14] = {23, 23, 23, 23, 23, 23, 23, 23, 23, 23, 23, 21, 20, 0};
constexpr std::int8_t kLmt_mcs_n1_bf1[14] = {17, 17, 17, 17, 17, 17, 17, 17, 17, 17, 17, 17, 17, 0};
constexpr std::int8_t kLmt_ru26_n0[14] = {16, 16, 16, 16, 16, 16, 16, 16, 16, 16, 16, 16, 16, 0};
constexpr std::int8_t kLmt_ru26_n1[14] = {10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 10, 0};
constexpr std::int8_t kLmt_ru52_n0[14] = {21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 21, 18, 0};
constexpr std::int8_t kLmt_ru52_n1[14] = {15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 0};
constexpr std::int8_t kLmt_ru106_n0[14] = {26, 26, 26, 26, 26, 26, 26, 26, 26, 26, 26, 26, 20, 0};
constexpr std::int8_t kLmt_ru106_n1[14] = {20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 20, 13, 0};

constexpr std::uint32_t kRaxPwrRateOffsetCtrl = 0xD204;
constexpr std::uint32_t kRaxPwrByRate = 0xD2C0;
constexpr std::uint32_t kRaxPwrLimit = 0xD2EC;
constexpr std::uint32_t kRaxPwrRuLimit = 0xD33C;
constexpr std::array<std::uint32_t, 11> kByRateDwords{
    0x28282828u, 0x28282828u, 0x24262828u, 0x28282828u, 0x22242628u,
    0x1a1c1e20u, 0x28282828u, 0x28282828u, 0x22242628u, 0x1a1c1e20u,
    0x28282828u};
constexpr std::array<const char*, 11> kByRateNames{
    "BY_RATE_CCK", "BY_RATE_OFDM_6_18", "BY_RATE_OFDM_24_54",
    "BY_RATE_MCS0_3_NSS1", "BY_RATE_MCS4_7_NSS1", "BY_RATE_MCS8_11_NSS1",
    "BY_RATE_HEDCM_NSS1", "BY_RATE_MCS0_3_NSS2", "BY_RATE_MCS4_7_NSS2",
    "BY_RATE_MCS8_11_NSS2", "BY_RATE_HEDCM_NSS2"};

std::uint32_t pack4(std::int8_t a, std::int8_t b, std::int8_t c, std::int8_t d) {
  return static_cast<std::uint32_t>(static_cast<std::uint8_t>(a)) |
         (static_cast<std::uint32_t>(static_cast<std::uint8_t>(b)) << 8) |
         (static_cast<std::uint32_t>(static_cast<std::uint8_t>(c)) << 16) |
         (static_cast<std::uint32_t>(static_cast<std::uint8_t>(d)) << 24);
}

// ---- 5 GHz 20 MHz static Worldwide default TXPWR (M4) -------------------
// Generated from Linux rtw8852a_table.c:
//   rtw89_8852a_txpwr_lmt_5g[20MHz][ntx][rs][bf][WW][53-channel-index]
//   rtw89_8852a_txpwr_lmt_ru_5g[ru][ntx][WW][53-channel-index]
// Values below are already RF->MAC (arithmetic >>1, txpwr_factor). Channel
// index mapping matches rtw89_channel_to_idx: 36..64 ->(ch-36)/2;
// 100..144 ->(ch-100)/2+15; 149..177 ->(ch-149)/2+38. Unused indices are zero.
// The Linux WW lookup falls back to these entries when the selected regd entry
// is zero; this build has no country/TPC/SAR/antenna-gain adjustment.
struct Txpwr5g20MacRow {
  std::int8_t ofdm_n0;      // ntx0/OFDM/bf0 (same as ntx0/MCS/bf0)
  std::int8_t ofdm_n1;      // ntx1/OFDM/bf0
  std::int8_t mcs_n1_bf0;   // ntx1/MCS/bf0 (same raw value as ntx1 OFDM)
  std::int8_t mcs_n1_bf1;   // ntx1/MCS/bf1; all other BF1 fields are zero
  std::int8_t ru26_n0, ru52_n0, ru106_n0;
  std::int8_t ru26_n1, ru52_n1, ru106_n1;
};
constexpr std::array<Txpwr5g20MacRow, 53> kTxpwr5g20Mac{{
  {15, 9, 9, 3, 11, 15, 15, 4, 9, 9},
  {0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
  {15, 9, 9, 3, 11, 15, 15, 4, 9, 9},
  {0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
  {15, 9, 9, 3, 11, 15, 15, 4, 9, 9},
  {0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
  {15, 9, 9, 3, 10, 15, 15, 2, 8, 9},
  {0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
  {26, 20, 20, 14, 12, 18, 23, 6, 11, 16},
  {0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
  {26, 20, 20, 14, 12, 18, 23, 6, 11, 16},
  {0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
  {26, 20, 20, 14, 12, 18, 23, 6, 11, 16},
  {0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
  {26, 20, 20, 14, 12, 18, 23, 6, 11, 16},
  {26, 20, 20, 14, 12, 18, 23, 6, 11, 16},
  {0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
  {26, 20, 20, 14, 12, 18, 23, 6, 11, 16},
  {0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
  {26, 20, 20, 14, 12, 18, 23, 6, 11, 16},
  {0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
  {26, 20, 20, 14, 12, 18, 23, 6, 11, 16},
  {0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
  {26, 20, 20, 14, 12, 18, 23, 6, 11, 16},
  {0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
  {26, 20, 20, 14, 12, 18, 23, 6, 11, 16},
  {0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
  {26, 20, 20, 14, 12, 18, 23, 6, 11, 16},
  {0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
  {26, 20, 20, 14, 12, 18, 23, 6, 11, 16},
  {0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
  {26, 20, 20, 14, 12, 18, 23, 6, 11, 16},
  {0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
  {26, 20, 20, 14, 12, 18, 23, 6, 11, 16},
  {0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
  {26, 20, 20, 14, 12, 18, 23, 6, 11, 16},
  {0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
  {27, 21, 21, 15, 22, 27, 27, 16, 21, 21},
  {14, 8, 8, 2, 14, 14, 14, 8, 8, 8},
  {0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
  {14, 8, 8, 2, 14, 14, 14, 8, 8, 8},
  {0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
  {14, 8, 8, 2, 14, 14, 14, 8, 8, 8},
  {0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
  {14, 8, 8, 2, 14, 14, 14, 8, 8, 8},
  {0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
  {14, 8, 8, 2, 14, 14, 14, 8, 8, 8},
  {0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
  {0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
  {0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
  {0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
  {0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
  {0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
}};
static_assert(kTxpwr5g20Mac[0].ofdm_n0 == 15 && kTxpwr5g20Mac[4].ru106_n0 == 15 &&
              kTxpwr5g20Mac[6].ru26_n0 == 10 && kTxpwr5g20Mac[8].ofdm_n0 == 26 &&
              kTxpwr5g20Mac[14].ofdm_n1 == 20 && kTxpwr5g20Mac[37].ofdm_n0 == 27 &&
              kTxpwr5g20Mac[38].ofdm_n0 == 14 && kTxpwr5g20Mac[46].ru106_n1 == 8 &&
              kTxpwr5g20Mac[48].ofdm_n0 == 0,
              "Linux rtw8852a_table.c 5G20 WW default spot values");

std::size_t channel_to_5g_idx(std::uint8_t channel) {
  if (channel >= 36 && channel <= 64) return static_cast<std::size_t>((channel - 36) / 2);
  if (channel >= 100 && channel <= 144) return static_cast<std::size_t>((channel - 100) / 2 + 15);
  return static_cast<std::size_t>((channel - 149) / 2 + 38);
}
} // namespace

bool rtw8852a_build_txpwr_plan_5g20(std::uint8_t channel,
                                    Rtw8852aTxpwrPlan& plan, std::string& error) {
  plan = {};
  // Only the legal non-UNII-4 20MHz primary set: 36..64/100..144/149..165 step4.
  const bool valid = (channel >= 36 && channel <= 64 && (channel - 36) % 4 == 0) ||
                     (channel >= 100 && channel <= 144 && (channel - 100) % 4 == 0) ||
                     (channel >= 149 && channel <= 165 && (channel - 149) % 4 == 0);
  if (!valid) {
    error = "TX power 5G20 static-default plan supports channels 36..64,100..144,149..165 step4";
    return false;
  }
  const std::size_t ci = channel_to_5g_idx(channel);
  const auto& row = kTxpwr5g20Mac[ci];
  if (row.ofdm_n0 == 0 || row.ofdm_n1 == 0 || row.ru26_n0 == 0) {
    error = "internal 5G20 TX power row missing for channel " + std::to_string(channel);
    return false;
  }
  plan.channel = channel;
  plan.bandwidth_mhz = 20;
  plan.writes.reserve(44);
  // Linux rtw89_phy_set_txpwr_byrate_ax uses the same 11 dwords for band5:
  // read_txpwr_byrate falls back to the shared 2G table for CCK and all 5G
  // packed byrate entries equal the existing MAC-unit constants. Offset is 0.
  for (std::size_t i = 0; i < kByRateDwords.size(); ++i) {
    plan.writes.push_back({kByRateNames[i],
        kRaxPwrByRate + static_cast<std::uint32_t>(i * 4), 0xffffffffu,
        kByRateDwords[i]});
  }
  plan.ofdm6_tx_agc = kByRateDwords[1] & 0xffu;
  plan.ofdm6_mac = static_cast<std::uint8_t>(row.ofdm_n0);
  plan.writes.push_back({"PWR_RATE_OFST_CTRL", kRaxPwrRateOffsetCtrl, 0x000fffffu, 0});

  // rtw89_phy_fill_txpwr_limit_20m_ax + set_txpwr_limit_ax: memset page0,
  // fill cck_20m, cck_40m, ofdm, mcs_20m[0] bf0/bf1; all 5G CCK raw entries
  // are zero and only mcs_20m[0] is filled for 20MHz. Rest zero.
  for (std::size_t ntx = 0; ntx < 2; ++ntx) {
    std::array<std::int8_t, 40> page{};
    const std::int8_t ofdm = ntx == 0 ? row.ofdm_n0 : row.ofdm_n1;
    page[4] = ofdm;                 // ofdm[0] bf0
    page[5] = 0;                    // ofdm[1] bf1
    page[6] = ofdm;                 // mcs_20m[0][0] bf0 (same raw value)
    page[7] = ntx == 0 ? 0 : row.mcs_n1_bf1; // mcs_20m[0][1] bf1
    const std::uint32_t base = kRaxPwrLimit + static_cast<std::uint32_t>(ntx * 40);
    for (std::size_t w = 0; w < 10; ++w) {
      plan.writes.push_back({nullptr, base + static_cast<std::uint32_t>(w * 4),
                             0xffffffffu, pack4(page[w*4], page[w*4+1], page[w*4+2], page[w*4+3])});
    }
  }
  static constexpr std::array<const char*, 20> lmt_names{
      "5G_LMT_NSS1_W0_CCK_ZERO", "5G_LMT_NSS1_W1_OFDM_MCS0_3",
      "5G_LMT_NSS1_W2_ZERO", "5G_LMT_NSS1_W3_ZERO", "5G_LMT_NSS1_W4_ZERO",
      "5G_LMT_NSS1_W5_ZERO", "5G_LMT_NSS1_W6_ZERO", "5G_LMT_NSS1_W7_ZERO",
      "5G_LMT_NSS1_W8_ZERO", "5G_LMT_NSS1_W9_ZERO",
      "5G_LMT_NSS2_W0_CCK_ZERO", "5G_LMT_NSS2_W1_OFDM_MCS0_3",
      "5G_LMT_NSS2_W2_ZERO", "5G_LMT_NSS2_W3_ZERO", "5G_LMT_NSS2_W4_ZERO",
      "5G_LMT_NSS2_W5_ZERO", "5G_LMT_NSS2_W6_ZERO", "5G_LMT_NSS2_W7_ZERO",
      "5G_LMT_NSS2_W8_ZERO", "5G_LMT_NSS2_W9_ZERO"};
  for (std::size_t i = 0; i < lmt_names.size(); ++i) plan.writes[12 + i].name = lmt_names[i];

  // rtw89_phy_fill_txpwr_limit_ru_20m_ax + set_txpwr_limit_ru_ax: zero page,
  // then ru26[0], ru52[0], ru106[0] (bytes 0,8,16); other RU slots remain0.
  for (std::size_t ntx = 0; ntx < 2; ++ntx) {
    std::array<std::int8_t, 24> page{};
    page[0] = ntx == 0 ? row.ru26_n0 : row.ru26_n1;
    page[8] = ntx == 0 ? row.ru52_n0 : row.ru52_n1;
    page[16] = ntx == 0 ? row.ru106_n0 : row.ru106_n1;
    const std::uint32_t base = kRaxPwrRuLimit + static_cast<std::uint32_t>(ntx * 24);
    for (std::size_t w = 0; w < 6; ++w) {
      plan.writes.push_back({nullptr, base + static_cast<std::uint32_t>(w * 4),
                             0xffffffffu, pack4(page[w*4], page[w*4+1], page[w*4+2], page[w*4+3])});
    }
  }
  static constexpr std::array<const char*, 12> ru_names{
      "5G_RU_LMT_NSS1_W0_RU26_0_3", "5G_RU_LMT_NSS1_W1_ZERO",
      "5G_RU_LMT_NSS1_W2_RU52_0_3", "5G_RU_LMT_NSS1_W3_ZERO",
      "5G_RU_LMT_NSS1_W4_RU106_0_3", "5G_RU_LMT_NSS1_W5_ZERO",
      "5G_RU_LMT_NSS2_W0_RU26_0_3", "5G_RU_LMT_NSS2_W1_ZERO",
      "5G_RU_LMT_NSS2_W2_RU52_0_3", "5G_RU_LMT_NSS2_W3_ZERO",
      "5G_RU_LMT_NSS2_W4_RU106_0_3", "5G_RU_LMT_NSS2_W5_ZERO"};
  for (std::size_t i = 0; i < ru_names.size(); ++i) plan.writes[32 + i].name = ru_names[i];
  if (plan.writes.size() != 44) {
    error = "internal 5G TX power plan write count mismatch";
    return false;
  }
  for (const auto& w : plan.writes) {
    if (!w.name) { error = "internal 5G TX power plan missing name"; return false; }
  }
  error.clear();
  return true;
}

bool rtw8852a_build_txpwr_plan_2g20(std::uint8_t channel,
                                    Rtw8852aTxpwrPlan& plan, std::string& error) {
  plan = {};
  if (channel < 1 || channel > 14) {
    error = "TX power static-default plan supports only 2.4 GHz channel 1..14";
    return false;
  }
  const std::size_t ci = static_cast<std::size_t>(channel - 1);
  plan.channel = channel;
  plan.bandwidth_mhz = 20;
  plan.writes.reserve(44);
  // byrate: nss0 then nss1 over rs={CCK,OFDM,MCS,HEDCM}; the legacy AX filler
  // emits one dword per four read_txpwr_byrate() values, addr += 4.
  for (std::size_t i = 0; i < kByRateDwords.size(); ++i) {
    plan.writes.push_back({kByRateNames[i],
        kRaxPwrByRate + static_cast<std::uint32_t>(i * 4), 0xffffffffu,
        kByRateDwords[i]});
  }
  // OFDM6 is hardware rate4 -> byrate OFDM index0 -> first byte after >>1.
  plan.ofdm6_tx_agc = kByRateDwords[1] & 0xffu;
  plan.ofdm6_mac = static_cast<std::uint8_t>(kLmt_ofdm_n0[ci]);
  // rtw89_phy_set_txpwr_offset_ax: five offset bytes all zero for AX default.
  plan.writes.push_back({"PWR_RATE_OFST_CTRL", kRaxPwrRateOffsetCtrl, 0x000fffffu, 0});

  // rtw89_phy_set_txpwr_limit_ax 20MHz page.  memset zero, then:
  // cck_20m[2], cck_40m[2], ofdm[2], mcs_20m[8][2]; rest remain zero.
  for (std::size_t ntx = 0; ntx < 2; ++ntx) {
    std::array<std::int8_t, 40> page{};
    page[0] = (ntx == 0 ? kLmt_cck20_n0 : kLmt_cck20_n1)[ci];
    page[1] = 0;
    page[2] = (ntx == 0 ? kLmt_cck40_n0 : kLmt_cck40_n1)[ci];
    page[3] = 0;
    page[4] = (ntx == 0 ? kLmt_ofdm_n0 : kLmt_ofdm_n1)[ci];
    page[5] = 0;
    const std::int8_t m0 = ntx == 0 ? kLmt_mcs_n0_bf0[ci]
                                    : kLmt_mcs_n1_bf0[ci];
    const std::int8_t m1 = ntx == 0 ? kLmt_mcs_n0_bf1[ci]
                                    : kLmt_mcs_n1_bf1[ci];
    for (std::size_t sec = 0; sec < 8; ++sec) {
      page[6 + sec * 2] = m0;
      page[7 + sec * 2] = m1;
    }
    const std::uint32_t base = kRaxPwrLimit + static_cast<std::uint32_t>(ntx * 40);
    for (std::size_t w = 0; w < 10; ++w) {
      const std::uint32_t val = pack4(page[w*4], page[w*4+1], page[w*4+2], page[w*4+3]);
      char name[48]{};
      std::snprintf(name, sizeof(name), "PWR_LMT_NTX%zu_W%zu", ntx, w);
      plan.writes.push_back({nullptr, base + static_cast<std::uint32_t>(w*4), 0xffffffffu, val});
      // Stable names are supplied below by index; avoid storing formatted stack text.
      (void)name;
    }
  }
  // Name table for the 20 limit dwords (indexes 12..31 in plan.writes).
  static constexpr std::array<const char*, 20> lmt_names{
      "LMT_NSS1_W0_CCK20_CCK40", "LMT_NSS1_W1_OFDM_MCS0_3", "LMT_NSS1_W2_MCS4_11",
      "LMT_NSS1_W3_MCS12_19", "LMT_NSS1_W4_MCS20_27", "LMT_NSS1_W5_MCS28_BF",
      "LMT_NSS1_W6_ZERO", "LMT_NSS1_W7_ZERO", "LMT_NSS1_W8_ZERO", "LMT_NSS1_W9_ZERO",
      "LMT_NSS2_W0_CCK20_CCK40", "LMT_NSS2_W1_OFDM_MCS0_3", "LMT_NSS2_W2_MCS4_11",
      "LMT_NSS2_W3_MCS12_19", "LMT_NSS2_W4_MCS20_27", "LMT_NSS2_W5_MCS28_BF",
      "LMT_NSS2_W6_ZERO", "LMT_NSS2_W7_ZERO", "LMT_NSS2_W8_ZERO", "LMT_NSS2_W9_ZERO"};
  for (std::size_t i = 0; i < lmt_names.size(); ++i) plan.writes[12 + i].name = lmt_names[i];

  // rtw89_phy_set_txpwr_limit_ru_ax 20MHz: memset zero, ru26[0],ru52[0],ru106[0].
  for (std::size_t ntx = 0; ntx < 2; ++ntx) {
    std::array<std::int8_t, 24> page{};
    page[0] = (ntx == 0 ? kLmt_ru26_n0 : kLmt_ru26_n1)[ci];
    page[8] = (ntx == 0 ? kLmt_ru52_n0 : kLmt_ru52_n1)[ci];
    page[16] = (ntx == 0 ? kLmt_ru106_n0 : kLmt_ru106_n1)[ci];
    const std::uint32_t base = kRaxPwrRuLimit + static_cast<std::uint32_t>(ntx * 24);
    for (std::size_t w = 0; w < 6; ++w) {
      const std::uint32_t val = pack4(page[w*4], page[w*4+1], page[w*4+2], page[w*4+3]);
      plan.writes.push_back({nullptr, base + static_cast<std::uint32_t>(w*4), 0xffffffffu, val});
    }
  }
  static constexpr std::array<const char*, 12> ru_names{
      "RU_LMT_NSS1_W0_RU26_0_3", "RU_LMT_NSS1_W1_RU26_4_7_ZERO",
      "RU_LMT_NSS1_W2_RU52_0_3", "RU_LMT_NSS1_W3_RU52_4_7_ZERO",
      "RU_LMT_NSS1_W4_RU106_0_3", "RU_LMT_NSS1_W5_RU106_4_7_ZERO",
      "RU_LMT_NSS2_W0_RU26_0_3", "RU_LMT_NSS2_W1_RU26_4_7_ZERO",
      "RU_LMT_NSS2_W2_RU52_0_3", "RU_LMT_NSS2_W3_RU52_4_7_ZERO",
      "RU_LMT_NSS2_W4_RU106_0_3", "RU_LMT_NSS2_W5_RU106_4_7_ZERO"};
  if (plan.writes.size() != 44) {
    error = "internal TX power plan write count mismatch";
    return false;
  }
  for (std::size_t i = 0; i < ru_names.size(); ++i) plan.writes[32 + i].name = ru_names[i];
  for (const auto& w : plan.writes) {
    if (!w.name) { error = "internal TX power plan missing name"; return false; }
  }
  error.clear();
  return true;
}

} // namespace rtw89::ax
