// SPDX-License-Identifier: GPL-2.0-only
// RTL8852AE AX RX descriptor parsing and FS/LS MPDU reassembly.
#pragma once

#include "rtw8852a_dma.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace rtw89::ax {

// Fields consumed from AX's 16-byte short / 32-byte long RX descriptor
// (core.c:4171-4223, txrx.h:345-428).  Linux's deliver_desc.shift is never
// assigned for AX and stays zero; shift_bits records the raw hardware field
// for diagnostics but does not move the payload offset.
struct Rtw8852aRxDescInfo {
  std::uint16_t pkt_size = 0;
  std::uint8_t pkt_type = 0;
  std::uint8_t drv_info_size = 0;
  std::uint8_t wl_hd_iv_len = 0;
  std::uint8_t shift_bits = 0;
  bool long_rxdesc = false;
  bool bb_sel = false;
  bool mac_info_valid = false;
  std::uint16_t data_rate = 0;
  std::uint8_t gi_ltf = 0;
  std::uint8_t bw = 0;
  std::uint32_t free_run_cnt = 0;
  std::uint8_t user_id = 0;
  bool sr_en = false;
  std::uint8_t ppdu_cnt = 0;
  std::uint8_t ppdu_type = 0;
  bool icv_err = false;
  bool crc32_err = false;
  bool hw_dec = false;
  bool sw_dec = false;
  bool addr1_match = false;
  bool ampdu = false;
  std::uint8_t frame_type = 0;
  std::uint8_t rx_pl_id = 0;
  bool addr_cam_valid = false;
  std::uint8_t addr_cam_id = 0;
  std::uint8_t sec_cam_id = 0;
  std::uint8_t sec_type = 0;
  std::uint8_t mac_id = 0;
  std::uint16_t offset = 0;
  std::uint16_t rxd_len = 0;
};

struct Rtw8852aRxFrame {
  std::vector<std::uint8_t> frame;
  Rtw8852aRxDescInfo desc;
};

struct Rtw8852aRxParserStats {
  std::uint64_t segments = 0;
  std::uint64_t malformed = 0;
  std::uint64_t non_wifi_reports = 0;
  std::uint64_t orphan_segments = 0;
  std::uint64_t restarted = 0;
  std::uint64_t truncated = 0;
  std::uint64_t completed = 0;
};

// One completed 802.11 MPDU (or a non-management frame summary).  BSSID is
// addr3 of a management header; SSID/channel come from the beacon/probe
// response information elements, not from the RX descriptor.
struct Rtw8852aRxSummary {
  std::uint16_t frame_control = 0;
  std::uint8_t type = 0;
  std::uint8_t subtype = 0;
  std::size_t length = 0;
  bool crc32_err = false;
  bool icv_err = false;
  bool addr1_match = false;
  bool long_rxdesc = false;
  bool beacon = false;
  bool probe_response = false;
  std::string bssid;
  std::string ssid;
  bool ssid_present = false;
  bool ssid_hidden = false;
  int channel = -1;
  std::uint16_t beacon_interval = 0;
  std::uint16_t capability = 0;
};

class Rtw8852aRxParser {
 public:
  // Feed one copied RXQ segment.  Protocol-level malformed input increments
  // stats and is ignored rather than aborting the monitor loop.
  bool feed(const Rtw8852aRawRxBuffer& buffer, std::string& error);
  [[nodiscard]] std::vector<Rtw8852aRxFrame> take_frames();
  [[nodiscard]] Rtw8852aRxParserStats stats() const noexcept;

 private:
  std::optional<Rtw8852aRxDescInfo> pending_desc_;
  std::vector<std::uint8_t> pending_;
  std::vector<Rtw8852aRxFrame> frames_;
  Rtw8852aRxParserStats stats_;
};

[[nodiscard]] Rtw8852aRxSummary summarize_rx_frame(const Rtw8852aRxFrame& rx);

} // namespace rtw89::ax
