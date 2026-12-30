// SPDX-License-Identifier: GPL-2.0-only
// RTL8852AE AX data-plane TX: generic TXWD, address CAM H2C, MAC loopback.
#pragma once

#include "rtw8852a_dma.h"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

class Rtw89Proxy;

namespace rtw89::ax {

using Rtw8852aMacAddress = std::array<std::uint8_t, 6>;
inline constexpr Rtw8852aMacAddress kRtw8852aAwdlBssid{0x00, 0x25, 0x00, 0xff, 0x94, 0x73};
inline constexpr Rtw8852aMacAddress kRtw8852aDefaultMac{0x02, 0x11, 0x22, 0x33, 0x44, 0x55};

// AX TXWD body(6 dwords) + info(6 dwords), followed by PciTxWpInfo (8B) and
// PciTxAddrInfo32 (8B): the 64-byte data TXWD page used by Linux AX.
struct Rtw8852aTxWdBody {
  std::uint32_t dword[6]{};
};
struct Rtw8852aTxWdInfo {
  std::uint32_t dword[6]{};
};
struct Rtw8852aPciTxAddrInfo {
  std::uint16_t length = 0;
  std::uint16_t option = 0;
  std::uint32_t dma = 0;
};
static_assert(sizeof(Rtw8852aTxWdBody) == 24);
static_assert(sizeof(Rtw8852aTxWdInfo) == 24);
static_assert(sizeof(Rtw8852aPciTxAddrInfo) == 8);

struct Rtw8852aLegacyRate {
  std::uint16_t mbps = 0;
  std::uint16_t hw_rate = 0; // rtw89_hw_rate enum value
};
[[nodiscard]] bool rtw8852a_legacy_rate(std::uint16_t mbps,
                                        Rtw8852aLegacyRate& rate) noexcept;

// Build the 64-byte AX TXWD page for a raw 802.11 management or data MPDU
// (24..4095B). Only legacy OFDM/CCK rates and 20 MHz are produced in M2.
// mac_id is 0; management maps to CH8/qsel0x12. Data maps to the only ported
// data ring ACH0 with qsel0 (BE_0). Linux maps TID0 and TID3 to BE_0:
//   TID0 -> qsel0, tid_indicate0; TID3 -> qsel0, tid_indicate1.
// Other TIDs need ACH1..3 (BK/VI/VO), which are not ported and are rejected
// before any DMA page is acquired. Non-QoS data uses qsel0/tid_indicate0.
// QoS Data subtype8 and QoS Null subtype12 require a 26B three-address header,
// normal ACK policy and no A-MSDU-present bit; four-address ToDS+FromDS frames
// and Order are rejected. hdr_llc_len is 12 or 13 halfwords.
// qsel_out, when non-null, receives the data qsel (or 0x12 management).
[[nodiscard]] bool rtw8852a_build_txwd_page(
    std::span<const std::uint8_t> frame, std::uint16_t hw_rate,
    std::uint16_t txwd_seq, std::uint64_t payload_pa, std::uint32_t payload_dma32,
    std::uint16_t slot, std::uint8_t* page_out, std::size_t page_out_size,
    std::uint16_t& txwd_len, std::uint8_t& channel_out, bool no_ack,
    std::string& error, std::uint8_t* qsel_out = nullptr);

// rtw89_h2c_addr_cam_v0 layout (60 bytes) with AX's 0x40-byte address-CAM
// entry length and BSSID-CAM length 0x08.  self is SMA/source, bssid is TMA
// and BSSID-CAM value; net_type 0 NoLink, 1 AdHoc.
[[nodiscard]] std::array<std::uint8_t, 60> rtw8852a_build_addr_cam_v0(
    const Rtw8852aMacAddress& self, const Rtw8852aMacAddress& bssid,
    std::uint8_t net_type) noexcept;

// Raw management frames for bring-up. Sequence number is written into the
// 802.11 header seq_ctrl (12-bit sequence, fragment zero).
// Probe Request default five_ghz=false is the byte-identical verified 2.4G
// layout (CCK+OFDM rates + extended rates). five_ghz=true advertises only the
// eight OFDM rates (6..54Mbps) and omits the 2.4G extended-rate IE: 5G BSSes
// do not support CCK basic rates.
[[nodiscard]] std::vector<std::uint8_t> rtw8852a_build_probe_request(
    const Rtw8852aMacAddress& source, std::string_view ssid, std::uint16_t seq,
    bool five_ghz = false);
// Directed To-DS QoS Null Data (26B, FC=0x01c8, A1/A3=bssid, A2=source,
// QoS control=TID0 normal ACK).  Unicast ACK probe sent on ACH0, no_ack=false.
[[nodiscard]] std::vector<std::uint8_t> rtw8852a_build_qos_null(
    const Rtw8852aMacAddress& bssid, const Rtw8852aMacAddress& source,
    std::uint16_t seq);
[[nodiscard]] std::vector<std::uint8_t> rtw8852a_build_awdl_action(
    const Rtw8852aMacAddress& source, std::uint16_t seq);
[[nodiscard]] std::vector<std::uint8_t> rtw8852a_build_loopback_data(
    const Rtw8852aMacAddress& source, std::uint16_t seq);

struct Rtw8852aTxStats {
  std::uint64_t submitted = 0;
  std::uint64_t done = 0;
  std::uint64_t retry_limit = 0;
  std::uint64_t life_time = 0;
  std::uint64_t macid_drop = 0;
  std::uint64_t noack_ok = 0; // NO_ACK: DONE or RETRY_LIMIT counts transmitted
  // ACK-requested (unicast) submissions.  Linux rtw89_pci_tx_status maps RPP
  // status DONE to TX_STAT_ACK for these; any non-DONE RPP status proves no ACK.
  std::uint64_t ack_requested = 0;
  std::uint64_t acked = 0;      // ACK-requested RPP status=0(DONE) => peer ACKed
  std::uint64_t ack_failed = 0; // ACK-requested RPP status!=DONE (retry/lifetime/drop)
  std::uint64_t bad_status = 0;
  std::uint64_t polluted = 0;
  std::uint64_t unexpected = 0;
  std::uint64_t ch8_submitted = 0;
  std::uint64_t ach0_submitted = 0;
};

class Rtw8852aTx {
 public:
  Rtw8852aTx(Rtw89Proxy& proxy, Rtw8852aDma& dma,
             std::uint8_t first_h2c_seq = 8);
  ~Rtw8852aTx();
  Rtw8852aTx(const Rtw8852aTx&) = delete;
  Rtw8852aTx& operator=(const Rtw8852aTx&) = delete;

  // Send AX addr_cam_v0 H2C update (cat MAC, class ADDR_CAM_UPDATE=6,
  // func=0).  This is a fire-and-forget H2C like Linux rtw89_fw_h2c_cam;
  // use the same firmware H2C sequence stream as Mac/Phy (default seq8).
  // net_type: -1 infers AD_HOC for kRtw8852aAwdlBssid, NO_LINK otherwise;
  // explicit values: 0 NO_LINK, 1 AD_HOC, 2 INFRA, 3 AP_MODE.
  bool set_mac_address(const Rtw8852aMacAddress& self, const Rtw8852aMacAddress& bssid,
                       std::string& error,
                       const std::function<void(const std::string&)>& log = {},
                       int net_type = -1);

  // R_AX_MAC_LOOPBACK (0xCC20) bit0 B_AX_MACLBK_EN, direct CMAC0 register.
  bool set_mac_loopback(bool enable, std::string& error,
                        const std::function<void(const std::string&)>& log = {});

  // Runtime TX permit. Default true preserves probe behaviour. The device
  // keeps it disabled during channel tune/RFK calibration (both bands) and
  // re-enables it only after the tune and TXPWR/RFK sequence succeeds.
  void set_tx_allowed(bool allowed) noexcept;

  // Build/acquire/submit one raw management/data frame on CH8/ACH0.
  // Returns Submitted, Busy (ring full; poll and retry), or Failed.
  enum class Result { Submitted, Busy, Failed };
  Result transmit(std::span<const std::uint8_t> frame, std::uint16_t mbps,
                  bool no_ack, std::string& error,
                  const std::function<void(const std::string&)>& log = {});

  // Pump RXQ/RPQ through DMA, decode RPP releases, update statistics and log
  // each accepted report.  Raw RX segments remain queued for the RX parser.
  bool poll(std::string& error,
            const std::function<void(const std::string&)>& log = {});
  [[nodiscard]] Rtw8852aTxStats stats() const noexcept;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

} // namespace rtw89::ax
