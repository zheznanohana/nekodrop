// SPDX-License-Identifier: GPL-2.0-only
// RTL8852AE AX data-plane TX port.  Source references:
//   core.c:1715-1736 rtw89_core_fill_txdesc (generic AX body/info)
//   core.c:1558-1710 + txrx.h:69-157 body/info bitfields
//   core.h:1101-1145 rtw89_txwd_body/info (6 dwords each)
//   pci.h:1467-1495 TXBD/TXWP/PciTxAddrInfo32, pci.c:1367-1645 submission
//   fw.c:2499-2553 rtw89_fw_h2c_cam + cam.c:764-920 addr_cam_v0
//   mac.c:2841-2842 R_AX_MAC_LOOPBACK bit0
#include "rtw8852a_tx.h"

#include "rtw89_proxy.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <sstream>
#include <thread>

namespace rtw89::ax {
namespace {

constexpr std::uint32_t kRaxMacLoopback = 0xCC20;
constexpr std::uint32_t kMacLoopbackEnable = 1u << 0;
constexpr std::uint16_t kTxwdBodyBytes = 24;
constexpr std::uint16_t kTxwdInfoBytes = 24;
constexpr std::uint16_t kTxwpBytes = 8;
constexpr std::uint16_t kTxAddrInfoBytes = 8;

void put_le32(std::uint8_t* p, std::uint32_t value) {
  p[0] = static_cast<std::uint8_t>(value);
  p[1] = static_cast<std::uint8_t>(value >> 8);
  p[2] = static_cast<std::uint8_t>(value >> 16);
  p[3] = static_cast<std::uint8_t>(value >> 24);
}
std::uint32_t get_le32(const std::uint8_t* p) {
  return static_cast<std::uint32_t>(p[0]) |
         (static_cast<std::uint32_t>(p[1]) << 8) |
         (static_cast<std::uint32_t>(p[2]) << 16) |
         (static_cast<std::uint32_t>(p[3]) << 24);
}
void put_le16(std::uint8_t* p, std::uint16_t value) {
  p[0] = static_cast<std::uint8_t>(value);
  p[1] = static_cast<std::uint8_t>(value >> 8);
}
std::string hex32(std::uint32_t value) {
  char b[11]{};
  std::snprintf(b, sizeof(b), "0x%08x", value);
  return b;
}
std::uint8_t addr_hash(const Rtw8852aMacAddress& mac) {
  std::uint8_t hash = 0;
  for (auto b : mac) hash ^= b;
  return hash;
}
std::string format_mac(const Rtw8852aMacAddress& mac) {
  char b[18]{};
  std::snprintf(b, sizeof(b), "%02x:%02x:%02x:%02x:%02x:%02x",
                mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
  return b;
}
std::array<std::uint8_t, 8> build_h2c_header(std::uint8_t seq, bool rec_ack,
                                             bool done_ack, std::uint8_t cat,
                                             std::uint8_t hclass, std::uint8_t func,
                                             std::size_t payload_len) {
  std::array<std::uint8_t, 8> out{};
  put_le32(out.data(), static_cast<std::uint32_t>(cat & 3u) |
                            (static_cast<std::uint32_t>(hclass & 0x3fu) << 2) |
                            (static_cast<std::uint32_t>(func) << 8) |
                            (static_cast<std::uint32_t>(seq) << 24));
  put_le32(out.data() + 4, (static_cast<std::uint32_t>(payload_len + 8) & 0x3fffu) |
                               (rec_ack ? (1u << 14) : 0u) |
                               (done_ack ? (1u << 15) : 0u));
  return out;
}
constexpr bool valid_txwd_sizes() {
  return kTxwdBodyBytes + kTxwdInfoBytes + kTxwpBytes + kTxAddrInfoBytes == 64;
}
static_assert(valid_txwd_sizes());

} // namespace

bool rtw8852a_legacy_rate(std::uint16_t mbps, Rtw8852aLegacyRate& rate) noexcept {
  // CLI uses Mbps; AX hardware enum is rtw89_hw_rate (core.h:347-359).
  switch (mbps) {
    case 1: rate = {1, 0}; return true;       // CCK1
    case 2: rate = {2, 1}; return true;       // CCK2
    case 5: rate = {5, 2}; return true;       // CCK5.5 (CLI integer shorthand)
    case 11: rate = {11, 3}; return true;     // CCK11
    case 6: rate = {6, 4}; return true;       // OFDM6
    case 9: rate = {9, 5}; return true;
    case 12: rate = {12, 6}; return true;
    case 18: rate = {18, 7}; return true;
    case 24: rate = {24, 8}; return true;
    case 36: rate = {36, 9}; return true;
    case 48: rate = {48, 10}; return true;
    case 54: rate = {54, 11}; return true;
    default: return false;
  }
}

bool rtw8852a_build_txwd_page(std::span<const std::uint8_t> frame,
                              std::uint16_t hw_rate, std::uint16_t txwd_seq,
                              std::uint64_t payload_pa,
                              std::uint32_t payload_dma32, std::uint16_t slot,
                              std::uint8_t* page_out, std::size_t page_out_size,
                              std::uint16_t& txwd_len, std::uint8_t& channel_out,
                              bool no_ack, std::string& error,
                              std::uint8_t* qsel_out) {
  if (!page_out || page_out_size < 64 || frame.size() < 24 ||
      frame.size() > kDataTxMaxFrameBytes || slot >= kDmaRingSize) {
    error = "invalid AX TXWD arguments/frame length";
    return false;
  }
  if (hw_rate > 0x0bu) {
    error = "TXWD builder supports only legacy CCK/OFDM hw rate 0x0..0x0b";
    return false;
  }
  if (payload_dma32 != static_cast<std::uint32_t>(payload_pa)) {
    error = "TX payload DMA address is not below 4 GiB";
    return false;
  }
  const std::uint16_t fc = static_cast<std::uint16_t>(frame[0] | (frame[1] << 8));
  if ((fc & 0x0003u) != 0u) {
    error = "TXWD builder requires 802.11 protocol version 0";
    return false;
  }
  const std::uint8_t type = static_cast<std::uint8_t>((fc >> 2) & 3u);
  const std::uint8_t subtype = static_cast<std::uint8_t>((fc >> 4) & 0x0fu);
  std::uint8_t channel = 0;
  std::uint8_t qsel = 0;
  std::uint8_t tid_indicate = 0;
  std::uint8_t hdr_llc_half = 0;
  if (type == 0) { // management: CH8 B0_MGMT qsel0x12
    channel = 8;
    qsel = 0x12;
    // core.c:852-853 sets HDR_LLC_LEN = ieee80211_hdrlen(fc) >> 1 for every
    // frame type.  A management header is 24 bytes -> 12 halfwords; leaving
    // this at 0 made the MAC read the TXWD/LLC length wrong for Probe
    // Requests and AWDL Action frames.
    hdr_llc_half = 12u;
  } else if (type == 2) { // data: only the ported ACH0 / BE_0 qsel0 ring
    if (fc & 0x8000u) {
      error = "TXWD builder does not support ordered data frames";
      return false;
    }
    if ((fc & 0x0300u) == 0x0300u) {
      // Four-address ToDS+FromDS data has a 30/32-byte header and QoS Control
      // at offset30 for QoS frames; M2 only fills three-address 24/26B heads.
      error = "TXWD builder does not support four-address ToDS+FromDS data frames";
      return false;
    }
    const bool qos = (subtype & 8u) != 0;
    // M2 raw non-aggregated data: ordinary QoS Data subtype8 and QoS Null
    // subtype12. Other QoS subtypes (CF-Ack/CF-Poll+Data etc.) stay rejected.
    if (qos && subtype != 8u && subtype != 12u) {
      error = "TXWD builder supports QoS Data subtype8 and QoS Null subtype12 only";
      return false;
    }
    if (qos && frame.size() < 26) {
      error = "QoS data frame shorter than 26-byte QoS header";
      return false;
    }
    std::uint8_t tid = 0;
    if (qos) {
      // QoS Control: TID[3:0], EOSP[4], Ack Policy[6:5], A-MSDU Present[7].
      const std::uint16_t qos_ctrl = static_cast<std::uint16_t>(frame[24] | (frame[25] << 8));
      if (qos_ctrl & 0x0080u) {
        error = "TXWD builder does not support A-MSDU Present in QoS Control";
        return false;
      }
      if ((qos_ctrl & 0x0060u) != 0u) {
        error = "TXWD builder supports only normal ACK policy (QoS Control bits6:5=00)";
        return false;
      }
      tid = static_cast<std::uint8_t>(qos_ctrl & 0x000fu);
      // Linux txrx.h:833-890 maps TID0/TID3 -> BE_0 qsel0. TID1/2 -> BK_0
      // (ACH1), TID4/5 -> VI_0 (ACH2), TID6/7 -> VO_0 (ACH3); only ACH0 is
      // ported in M2, so reject the other TIDs before acquiring any DMA page.
      if (tid != 0u && tid != 3u) {
        error = "unsupported QoS TID " + std::to_string(tid) +
                ": M2 port supports only TID0/TID3 on BE_0/ACH0 (ACH1..3 not ported)";
        return false;
      }
      qsel = 0u; // BE_0
      tid_indicate = tid == 3u ? 1u : 0u;
    }
    channel = 0; // ACH0: qsel BE_0=0 (only ported data ring)
    hdr_llc_half = qos ? 13u : 12u; // 26/24-byte header, unit of 2 bytes
  } else {
    error = "TXWD builder supports management or data frames only";
    return false;
  }
  // Raw bring-up keeps RTS off even for directed ACK-requested frames: short
  // QoS Null does not need RTS and this isolates the plain DATA->ACK path.
  Rtw8852aTxWdBody body{};
  // dword0: WP_OFFSET=0, WD_INFO_EN bit22, CHANNEL_DMA[19:16], HDR_LLC_LEN,
  // WD_PAGE bit7, raw-injection HW SSN/seq modes=0 so bytes22..23 stay ours.
  body.dword[0] = (1u << 22) | (static_cast<std::uint32_t>(channel) << 16) |
                  (static_cast<std::uint32_t>(hdr_llc_half) << 11) | (1u << 7);
  body.dword[1] = 0;
  // dword2: MACID=0 [30:24], TID_INDICATE bit23, QSEL[22:17], TXPKT_SIZE[13:0].
  // Linux core.c:1595-1598 fills these from the QoS TID; size is 14-bit so a
  // 4096B frame fits, and PciTxAddrInfo32.length is a full u16.
  body.dword[2] = (static_cast<std::uint32_t>(tid_indicate) << 23) |
                  (static_cast<std::uint32_t>(qsel) << 17) |
                  (static_cast<std::uint32_t>(frame.size()) & 0x3fffu);
  body.dword[3] = static_cast<std::uint32_t>(txwd_seq & 0x0fffu); // SW_SEQ
  body.dword[4] = 0;
  body.dword[5] = 0;

  Rtw8852aTxWdInfo info{};
  // info0: USE_RATE bit30, DATA_BW=0(20MHz) bits29:28, GI_LTF=0 bits27:25,
  // DATA_RATE[24:16], DISDATAFB bit10.  No STBC/LDPC/ER.
  info.dword[0] = (1u << 30) | (1u << 10) |
                  (static_cast<std::uint32_t>(hw_rate) << 16);
  // info1: retry lowest rate [24:16].  AX has no explicit NO_ACK bit in the
  // legacy TXWD; like Linux raw injection, no_ack limits TX count to one
  // (TXCNT_LMT_SEL bit31, TXCNT_LMT=1 bits30:25).
  info.dword[1] = (static_cast<std::uint32_t>(hw_rate) << 16) |
                  (no_ack ? ((1u << 31) | (1u << 25)) : 0u);
  info.dword[2] = 0; // no encryption / sec cam
  info.dword[3] = 0; // SPE_RPT disabled
  // info4: keep HW_RTS_EN bit31 as Linux rtw89_build_txwd_info4 does for
  // every frame, but leave RTS_EN bit27=0 (HW RTS not requested for this
  // short unicast diagnostic).  SW_DEFINE sn=0.  For no_ack=false info1 has
  // TXCNT_LMT_SEL=0/TXCNT_LMT=0 => hardware default retry policy, matching
  // Linux unicast (only NO_ACK or explicit RATE_INJECT sets a tx-count cap).
  info.dword[4] = (1u << 31);
  info.dword[5] = 0;

  std::memset(page_out, 0, 64);
  for (std::size_t i = 0; i < 6; ++i) put_le32(page_out + i * 4, body.dword[i]);
  for (std::size_t i = 0; i < 6; ++i)
    put_le32(page_out + 24 + i * 4, info.dword[i]);
  // PciTxWpInfo @48: seq0 = slot | VALID(bit15), seq1..3 zero.
  put_le16(page_out + 48, static_cast<std::uint16_t>((slot & 0x7fffu) | 0x8000u));
  put_le16(page_out + 50, 0);
  put_le16(page_out + 52, 0);
  put_le16(page_out + 54, 0);
  // PciTxAddrInfo32 @56: MSDU_LS bit15 | NUM(1), high DMA bits [13:6].
  Rtw8852aPciTxAddrInfo addr{};
  addr.length = static_cast<std::uint16_t>(frame.size());
  addr.option = static_cast<std::uint16_t>(0x8000u | 0x0001u |
      ((payload_pa >> 26) & 0x3fc0u));
  addr.dma = payload_dma32;
  put_le16(page_out + 56, addr.length);
  put_le16(page_out + 58, addr.option);
  put_le32(page_out + 60, addr.dma);
  txwd_len = 64;
  channel_out = channel;
  if (qsel_out) *qsel_out = qsel;
  error.clear();
  return true;
}

std::array<std::uint8_t, 60> rtw8852a_build_addr_cam_v0(
    const Rtw8852aMacAddress& self, const Rtw8852aMacAddress& bssid,
    std::uint8_t net_type) noexcept {
  // Linux cam.c:815-931 fill_addr_cam_info / fill_bssid_cam_info with
  // addr_cam idx0/offset0/len0x40 (AX ADDR_CAM_ENT_SIZE), mac_id0, port0,
  // hit_rule/bcn_hit/phy_idx/masks zero, sec_ent_mode NORMAL=2, aid0;
  // BSSID CAM idx0/offset0/len8/valid, MATCH_ALL=0x3f, phy_idx0,color0.
  std::array<std::uint8_t, 60> b{};
  auto w = [&](std::size_t i, std::uint32_t v) { put_le32(b.data() + i * 4, v); };
  w(0, 0);
  w(1, 0u | (0u << 8) | (0x40u << 16));
  const std::uint32_t sma_h = addr_hash(self);
  const std::uint32_t tma_h = addr_hash(bssid);
  w(2, 1u | ((static_cast<std::uint32_t>(net_type) & 3u) << 1) |
         (sma_h << 16) | (tma_h << 24));
  w(3, 0); // bssid_cam_idx
  w(4, static_cast<std::uint32_t>(self[0]) | (static_cast<std::uint32_t>(self[1]) << 8) |
         (static_cast<std::uint32_t>(self[2]) << 16) |
         (static_cast<std::uint32_t>(self[3]) << 24));
  w(5, static_cast<std::uint32_t>(self[4]) | (static_cast<std::uint32_t>(self[5]) << 8) |
         (static_cast<std::uint32_t>(bssid[0]) << 16) |
         (static_cast<std::uint32_t>(bssid[1]) << 24));
  w(6, static_cast<std::uint32_t>(bssid[2]) | (static_cast<std::uint32_t>(bssid[3]) << 8) |
         (static_cast<std::uint32_t>(bssid[4]) << 16) |
         (static_cast<std::uint32_t>(bssid[5]) << 24));
  w(7, 0);
  w(8, 0); // mac_id=0, port0, tsf sync0, trigger/lsig/tgt/frm_tgt=0
  w(9, 2u << 16); // RTW89_ADDR_CAM_SEC_NORMAL, aid0/no WoW
  w(10, 0);
  w(11, 0);
  w(12, 0u | (0u << 8) | (0x08u << 16)); // bssid_cam idx0, len8
  w(13, 1u | (0x3fu << 2) | (static_cast<std::uint32_t>(bssid[0]) << 16) |
          (static_cast<std::uint32_t>(bssid[1]) << 24));
  w(14, static_cast<std::uint32_t>(bssid[2]) | (static_cast<std::uint32_t>(bssid[3]) << 8) |
          (static_cast<std::uint32_t>(bssid[4]) << 16) |
          (static_cast<std::uint32_t>(bssid[5]) << 24));
  return b;
}

std::vector<std::uint8_t> rtw8852a_build_probe_request(
    const Rtw8852aMacAddress& source, std::string_view ssid, std::uint16_t seq,
    bool five_ghz) {
  const Rtw8852aMacAddress bcast{0xff, 0xff, 0xff, 0xff, 0xff, 0xff};
  const auto use_ssid = std::min<std::size_t>(ssid.size(), 32);
  std::vector<std::uint8_t> f;
  f.reserve(24 + 2 + use_ssid + 16);
  f.push_back(0x40); f.push_back(0x00); // Probe Request
  f.push_back(0); f.push_back(0);
  f.insert(f.end(), bcast.begin(), bcast.end());                   // A1 DA
  f.insert(f.end(), source.begin(), source.end());                 // A2 SA
  f.insert(f.end(), bcast.begin(), bcast.end());                   // A3 BSSID
  const std::uint16_t sc = static_cast<std::uint16_t>(seq << 4);
  f.push_back(static_cast<std::uint8_t>(sc)); f.push_back(static_cast<std::uint8_t>(sc >> 8));
  f.push_back(0); f.push_back(static_cast<std::uint8_t>(use_ssid)); // SSID IE
  f.insert(f.end(), ssid.begin(), ssid.begin() + use_ssid);
  constexpr std::array<std::uint8_t, 8> rates{0x82, 0x84, 0x8b, 0x96, 0x0c, 0x12, 0x18, 0x24};
  constexpr std::array<std::uint8_t, 4> extended{0x30, 0x48, 0x60, 0x6c};
  if (five_ghz) {
    // 5GHz has no CCK rates. Advertise the complete OFDM set (6/9/12/18/24/
    // 36/48/54 Mbps) as Supported Rates (8 octets) with no Extended Rates IE.
    f.push_back(1); f.push_back(8);
    f.insert(f.end(), rates.begin() + 4, rates.end());
    f.insert(f.end(), extended.begin(), extended.end());
    return f;
  }
  f.push_back(1); f.push_back(8); // Supported Rates
  f.insert(f.end(), rates.begin(), rates.end());
  // Align the 2.4GHz ProbeReq with ND build_probe_request: 4 additional
  // OFDM basic rates in Extended Supported Rates (id50), total MPDU +6 bytes.
  f.push_back(50); f.push_back(4);
  f.insert(f.end(), extended.begin(), extended.end());
  return f;
}

std::vector<std::uint8_t> rtw8852a_build_qos_null(
    const Rtw8852aMacAddress& bssid, const Rtw8852aMacAddress& source,
    std::uint16_t seq) {
  // Byte-for-byte the same layout as ND rtw89::build_qos_null: To-DS QoS Null
  // Data, normal ACK policy, no body/LLC.  ND self-test verifies these bytes.
  std::vector<std::uint8_t> frame(26, 0);
  frame[0] = 0xc8; // QoS Null Data
  frame[1] = 0x01; // To-DS, non-order; ACK policy normal (frame[25] bits6:5=0)
  std::copy(bssid.begin(), bssid.end(), frame.begin() + 4);   // A1 RA/BSSID
  std::copy(source.begin(), source.end(), frame.begin() + 10); // A2 TA/self
  std::copy(bssid.begin(), bssid.end(), frame.begin() + 16);  // A3 DA/BSSID
  const std::uint16_t sc = static_cast<std::uint16_t>(seq << 4);
  frame[22] = static_cast<std::uint8_t>(sc);
  frame[23] = static_cast<std::uint8_t>(sc >> 8);
  // frame[24] low byte of QoS Control = 0: TID0, EOSP0, ACK policy
  // frame[24] bits6:5=00(normal), A-MSDU Present frame[24] bit7=0; frame[25]
  // (TXOP/Queue Size high byte) is also zero. To-DS type data, QoS Null (no data).
  return frame;
}

std::vector<std::uint8_t> rtw8852a_build_awdl_action(const Rtw8852aMacAddress& source,
                                                    std::uint16_t seq) {
  Rtw8852aMacAddress bcast{0xff, 0xff, 0xff, 0xff, 0xff, 0xff};
  std::vector<std::uint8_t> f(38, 0);
  f[0] = 0xd0; f[1] = 0x00; // Management Action
  std::copy(bcast.begin(), bcast.end(), f.begin() + 4);
  std::copy(source.begin(), source.end(), f.begin() + 10);
  std::copy(kRtw8852aAwdlBssid.begin(), kRtw8852aAwdlBssid.end(), f.begin() + 16);
  const std::uint16_t sc = static_cast<std::uint16_t>(seq << 4);
  f[22] = static_cast<std::uint8_t>(sc); f[23] = static_cast<std::uint8_t>(sc >> 8);
  constexpr std::array<std::uint8_t, 8> action{0x7f, 0x00, 0x17, 0xf2, 0x08, 0x10, 0x03, 0x00};
  std::copy(action.begin(), action.end(), f.begin() + 24);
  return f;
}

std::vector<std::uint8_t> rtw8852a_build_loopback_data(const Rtw8852aMacAddress& source,
                                                      std::uint16_t seq) {
  Rtw8852aMacAddress bcast{0xff, 0xff, 0xff, 0xff, 0xff, 0xff};
  std::vector<std::uint8_t> f(44, 0);
  f[0] = 0x08; f[1] = 0x00; // Data (non-QoS)
  std::copy(bcast.begin(), bcast.end(), f.begin() + 4);
  std::copy(source.begin(), source.end(), f.begin() + 10);
  std::copy(bcast.begin(), bcast.end(), f.begin() + 16);
  const std::uint16_t sc = static_cast<std::uint16_t>(seq << 4);
  f[22] = static_cast<std::uint8_t>(sc); f[23] = static_cast<std::uint8_t>(sc >> 8);
  // LLC/SNAP and a recognizable payload for loopback byte checks.
  constexpr std::array<std::uint8_t, 16> llc_payload{
      0xaa, 0xaa, 0x03, 0x00, 0x00, 0x00, 0x08, 0x00,
      'N', 'K', 'D', 'A', 'X', 'T', 'X', '!'};
  std::copy(llc_payload.begin(), llc_payload.end(), f.begin() + 24);
  return f;
}

struct Rtw8852aTx::Impl {
  Impl(Rtw89Proxy& p, Rtw8852aDma& d, std::uint8_t seq)
      : proxy(p), dma(d), h2c_seq(seq) {}
  Rtw89Proxy& proxy;
  Rtw8852aDma& dma;
  std::uint8_t h2c_seq = 0;
  std::uint64_t h2c_sent = 0;
  struct SlotState {
    bool active = false;
    std::uint8_t qsel = 0;
    std::uint16_t hw_rate = 0;
    std::uint16_t frame_len = 0;
    bool no_ack = false;
  };
  bool tx_allowed = true;
  std::array<std::array<SlotState, kDmaRingSize>, 2> slots{};
  Rtw8852aTxStats stat;

  bool wait_h2c_done(std::uint8_t seq, std::uint8_t hclass, std::uint8_t func,
                     std::string& error, const std::function<void(const std::string&)>& log);
};

bool Rtw8852aTx::Impl::wait_h2c_done(std::uint8_t seq, std::uint8_t hclass,
                                     std::uint8_t func, std::string& error,
                                     const std::function<void(const std::string&)>& log) {
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(1);
  do {
    std::string pump_error;
    if (!dma.pump_c2h(pump_error)) {
      error = "C2H pump waiting for addr CAM H2C DONE_ACK: " + pump_error;
      return false;
    }
    for (const auto& report : dma.take_c2h_reports()) {
      if (report.size() < 12) continue;
      const std::uint32_t w0 = get_le32(report.data());
      const std::uint32_t w2 = get_le32(report.data() + 8);
      const std::uint8_t cat = static_cast<std::uint8_t>(w0 & 3u);
      const std::uint8_t cls = static_cast<std::uint8_t>((w0 >> 2) & 0x3fu);
      const std::uint8_t fn = static_cast<std::uint8_t>((w0 >> 8) & 0xffu);
      if (cat == 1 && cls == 0 && fn == 0) {
        if (log) {
          std::ostringstream out;
          out << "rtw8852a: TX H2C REC_ACK echoed_cat=" << (w2 & 3u)
              << " class=" << ((w2 >> 2) & 0x3fu) << " func=" << ((w2 >> 8) & 0xffu)
              << " seq=" << ((w2 >> 16) & 0xffu) << " w2=" << hex32(w2);
          log(out.str());
        }
        continue;
      }
      if (cat == 1 && cls == 0 && fn == 1) {
        const std::uint8_t ac = static_cast<std::uint8_t>(w2 & 3u);
        const std::uint8_t acl = static_cast<std::uint8_t>((w2 >> 2) & 0x3fu);
        const std::uint8_t af = static_cast<std::uint8_t>((w2 >> 8) & 0xffu);
        const std::uint8_t ret = static_cast<std::uint8_t>((w2 >> 16) & 0xffu);
        const std::uint8_t aseq = static_cast<std::uint8_t>((w2 >> 24) & 0xffu);
        if (log) {
          std::ostringstream out;
          out << "rtw8852a: TX H2C DONE_ACK cat=" << unsigned(ac) << " class="
              << unsigned(acl) << " func=" << unsigned(af) << " ret=" << unsigned(ret)
              << " seq=" << unsigned(aseq) << " w2=" << hex32(w2);
          log(out.str());
        }
        if (ac == 1 && acl == hclass && af == func && ret == 0 && aseq == seq) return true;
      } else if (log) {
        std::ostringstream out;
        out << "rtw8852a: TX H2C other C2H cat=" << unsigned(cat) << " class="
            << unsigned(cls) << " func=" << unsigned(fn) << " ignored";
        log(out.str());
      }
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  } while (std::chrono::steady_clock::now() < deadline);
  error = "addr CAM H2C DONE_ACK timeout cat=1 class=" + std::to_string(hclass) +
          " func=" + std::to_string(func) + " seq=" + std::to_string(seq) + " (1s)";
  return false;
}

Rtw8852aTx::Rtw8852aTx(Rtw89Proxy& proxy, Rtw8852aDma& dma,
                       std::uint8_t first_h2c_seq)
    : impl_(std::make_unique<Impl>(proxy, dma, first_h2c_seq)) {}
Rtw8852aTx::~Rtw8852aTx() = default;

bool Rtw8852aTx::set_mac_address(const Rtw8852aMacAddress& self,
                                 const Rtw8852aMacAddress& bssid, std::string& error,
                                 const std::function<void(const std::string&)>& log,
                                 int net_type) {
  if (!impl_ || !impl_->dma.initialized()) {
    error = "set_mac_address requires initialized AX DMA/firmware";
    return false;
  }
  if (net_type < -1 || net_type > 3) {
    error = "set_mac_address net_type must be -1(auto),0(NO_LINK),1(AD_HOC),2(INFRA),3(AP_MODE)";
    return false;
  }
  const std::uint8_t resolved_net_type = net_type < 0
      ? (bssid == kRtw8852aAwdlBssid ? 1u : 0u)
      : static_cast<std::uint8_t>(net_type);
  static constexpr std::array<const char*, 4> kNetTypeNames{
      "NO_LINK", "AD_HOC", "INFRA", "AP_MODE"};
  const auto payload = rtw8852a_build_addr_cam_v0(self, bssid, resolved_net_type);
  const std::uint8_t seq = impl_->h2c_seq;
  const bool rec = (seq % 4u) == 0u; // AX forced RACK at seq%4==0
  const auto header = build_h2c_header(seq, rec, true, 1, 6, 0, payload.size());
  std::vector<std::uint8_t> frame(8 + payload.size());
  std::memcpy(frame.data(), header.data(), 8);
  std::memcpy(frame.data() + 8, payload.data(), payload.size());
  if (log) {
    std::ostringstream out;
    out << "rtw8852a: set_mac_address self=" << format_mac(self) << " tma/bssid="
        << format_mac(bssid) << " addr_cam_idx=0 len=0x40 mac_id=0 net_type="
        << unsigned(resolved_net_type) << " bssid_cam_idx=0 len=8 net_type="
        << kNetTypeNames[resolved_net_type];
    log(out.str());
    out.str({}); out.clear();
    out << "rtw8852a: TX CAM H2C send cat=1 class=6 func=0 seq=" << unsigned(seq)
        << " payload=" << payload.size() << " rec_ack=" << rec << " done_ack=1"
        << " hdr=" << hex32(get_le32(header.data())) << '/'
        << hex32(get_le32(header.data() + 4));
    log(out.str());
    out.str({}); out.clear();
    out << "rtw8852a: CAM v0 payload w1=" << hex32(get_le32(payload.data() + 4))
        << " w2=" << hex32(get_le32(payload.data() + 8))
        << " w4/5/6=" << hex32(get_le32(payload.data() + 16)) << '/'
        << hex32(get_le32(payload.data() + 20)) << '/'
        << hex32(get_le32(payload.data() + 24))
        << " w8=" << hex32(get_le32(payload.data() + 32))
        << " w9=" << hex32(get_le32(payload.data() + 36))
        << " w12=" << hex32(get_le32(payload.data() + 48))
        << " w13=" << hex32(get_le32(payload.data() + 52))
        << " w14=" << hex32(get_le32(payload.data() + 56));
    log(out.str());
  }
  std::string dma_error;
  if (!impl_->dma.send_h2c(frame, dma_error)) {
    error = "addr CAM H2C DMA transmit failed: " + dma_error;
    return false;
  }
  ++impl_->h2c_seq;
  ++impl_->h2c_sent;
  std::string ack_error;
  bool cam_acked = impl_->wait_h2c_done(seq, 6, 0, ack_error, log);
  if (!cam_acked && ack_error.rfind("addr CAM H2C DONE_ACK timeout", 0) != 0) {
    error = ack_error;
    return false;
  }
  // Linux submits addr_cam_v0 through the async H2C queue without waiting on
  // DONE_ACK.  We wait briefly for diagnostics, but a slow/missing ACK is not
  // fatal as long as DMA/RXQ pumping is healthy; TX completions will tell.
  if (log) {
    log(std::string("rtw8852a: set_mac_address complete: addr CAM v0 H2C sent; DONE_ACK ") +
        (cam_acked ? "observed" : "not observed within 1s (continuing as Linux async H2C)"));
  }
  error.clear();
  return true;
}

bool Rtw8852aTx::set_mac_loopback(bool enable, std::string& error,
                                  const std::function<void(const std::string&)>& log) {
  if (!impl_) {
    error = "TX object invalid";
    return false;
  }
  const bool ok = enable ? impl_->proxy.set32(kRaxMacLoopback, kMacLoopbackEnable)
                         : impl_->proxy.clear32(kRaxMacLoopback, kMacLoopbackEnable);
  if (!ok || impl_->proxy.failed()) {
    error = std::string("R_AX_MAC_LOOPBACK bit0 ") + (enable ? "set" : "clear") + " failed";
    return false;
  }
  const std::uint32_t readback = impl_->proxy.read32(kRaxMacLoopback);
  if (impl_->proxy.failed() || readback == 0xffffffffu) {
    error = "R_AX_MAC_LOOPBACK readback failed";
    return false;
  }
  if (log) {
    std::ostringstream out;
    out << "rtw8852a: MAC loopback " << (enable ? "enabled" : "disabled")
        << " R_AX_MAC_LOOPBACK(0xCC20)=" << hex32(readback)
        << " B_AX_MACLBK_EN(bit0)=" << ((readback & kMacLoopbackEnable) ? 1 : 0);
    log(out.str());
  }
  if (((readback & kMacLoopbackEnable) != 0) != enable) {
    error = "R_AX_MAC_LOOPBACK bit0 readback mismatch";
    return false;
  }
  error.clear();
  return true;
}

void Rtw8852aTx::set_tx_allowed(bool allowed) noexcept {
  if (impl_) impl_->tx_allowed = allowed;
}

Rtw8852aTx::Result Rtw8852aTx::transmit(
    std::span<const std::uint8_t> frame, std::uint16_t mbps, bool no_ack,
    std::string& error, const std::function<void(const std::string&)>& log) {
  error.clear();
  if (!impl_ || !impl_->dma.initialized()) {
    error = "TX requires initialized AX DMA/firmware";
    return Result::Failed;
  }
  if (!impl_->tx_allowed) {
    error = "TX is temporarily disabled during channel tuning/calibration";
    return Result::Failed;
  }
  Rtw8852aLegacyRate rate;
  if (!rtw8852a_legacy_rate(mbps, rate)) {
    error = "unsupported legacy TX rate " + std::to_string(mbps) + " Mb/s";
    return Result::Failed;
  }
  if (frame.size() < 24 || frame.size() > kDataTxMaxFrameBytes) {
    error = "TX frame length outside supported 24.." + std::to_string(kDataTxMaxFrameBytes) + " bytes";
    return Result::Failed;
  }
  const std::uint16_t fc = static_cast<std::uint16_t>(frame[0] | (frame[1] << 8));
  if ((fc & 0x0003u) != 0u) {
    error = "TX requires 802.11 protocol version 0";
    return Result::Failed;
  }
  const std::uint8_t type = static_cast<std::uint8_t>((fc >> 2) & 3u);
  if (type == 2 && (fc & 0x0300u) == 0x0300u) {
    error = "TX does not support four-address ToDS+FromDS data frames";
    return Result::Failed;
  }
  const std::uint8_t channel = type == 0 ? 8u : (type == 2 ? 0u : 0xffu);
  if (channel == 0xffu) {
    error = "TX supports management (CH8) or data (ACH0) frames only";
    return Result::Failed;
  }
  const auto dma_channel = channel == 8 ? Rtw8852aDataTxChannel::Ch8Mgmt
                                        : Rtw8852aDataTxChannel::Ach0;
  Rtw8852aDataTxPage page;
  std::string acquire_error;
  if (!impl_->dma.acquire_data_tx_page(dma_channel, page, acquire_error)) {
    error = acquire_error;
    return Result::Busy;
  }
  if (page.txwd_page.size() < 64 || page.payload.size() < frame.size() ||
      page.payload_pa >= (1ull << 32)) {
    error = "DMA returned unusable data TX page/payload";
    return Result::Failed;
  }
  std::memcpy(page.payload.data(), frame.data(), frame.size());
  const std::uint16_t frame_seq = static_cast<std::uint16_t>((frame[22] | (frame[23] << 8)) >> 4);
  std::uint16_t txwd_len = 0;
  std::uint8_t built_channel = 0;
  std::uint8_t built_qsel = 0;
  std::string build_error;
  if (!rtw8852a_build_txwd_page(frame, rate.hw_rate, frame_seq, page.payload_pa,
                                static_cast<std::uint32_t>(page.payload_pa), page.slot,
                                page.txwd_page.data(), page.txwd_page.size(), txwd_len,
                                built_channel, no_ack, build_error, &built_qsel)) {
    error = build_error;
    return Result::Failed;
  }
  if (built_channel != channel) {
    error = "TXWD channel does not match frame type";
    return Result::Failed;
  }
  std::string submit_error;
  if (!impl_->dma.submit_data_tx_page(dma_channel, page.slot, txwd_len,
                                     static_cast<std::uint16_t>(frame.size()), submit_error)) {
    error = submit_error;
    return Result::Failed;
  }
  const std::size_t idx = channel == 0 ? 0u : 1u;
  auto& state = impl_->slots[idx][page.slot];
  state.active = true;
  state.qsel = built_qsel; // QoS data may use BK/VI/VO qsel 1..3; RPP must match it
  state.hw_rate = rate.hw_rate;
  state.frame_len = static_cast<std::uint16_t>(frame.size());
  state.no_ack = no_ack;
  ++impl_->stat.submitted;
  if (!no_ack) ++impl_->stat.ack_requested;
  if (channel == 8) ++impl_->stat.ch8_submitted; else ++impl_->stat.ach0_submitted;
  if (log) {
    std::ostringstream out;
    out << "rtw8852a: TX submit #" << impl_->stat.submitted << " ch="
        << (channel == 8 ? "CH8" : "ACH0") << " qsel=0x" << std::hex
        << static_cast<unsigned>(state.qsel) << std::dec << " macid=0 len="
        << frame.size() << " rate=" << mbps << "Mbps hw_rate=0x" << std::hex
        << rate.hw_rate << std::dec << " bw=20MHz no_ack=" << (no_ack ? 1 : 0)
        << " rts=0 wd_slot(seq)=" << page.slot << " wd_pa=" << hex32(static_cast<std::uint32_t>(page.txwd_pa))
        << " payload_pa=" << hex32(static_cast<std::uint32_t>(page.payload_pa))
        << " txwd_len=" << txwd_len << " d0=" << hex32(get_le32(page.txwd_page.data()))
        << " d2=" << hex32(get_le32(page.txwd_page.data() + 8))
        << " d3=" << hex32(get_le32(page.txwd_page.data() + 12))
        << " info0=" << hex32(get_le32(page.txwd_page.data() + 24))
        << " info1=" << hex32(get_le32(page.txwd_page.data() + 28))
        << " info4=" << hex32(get_le32(page.txwd_page.data() + 40))
        << " wp0=" << hex32(get_le32(page.txwd_page.data() + 48))
        << " addr=" << hex32(get_le32(page.txwd_page.data() + 56)) << '/'
        << hex32(get_le32(page.txwd_page.data() + 60));
    log(out.str());
  }
  return Result::Submitted;
}

bool Rtw8852aTx::poll(std::string& error,
                      const std::function<void(const std::string&)>& log) {
  error.clear();
  if (!impl_) {
    error = "TX object invalid";
    return false;
  }
  std::string pump_error;
  if (!impl_->dma.pump_c2h(pump_error)) {
    error = "TX poll: " + pump_error;
    return false;
  }
  // Consume firmware C2H payloads during the transmit window; raw Wi-Fi data
  // remains in DMA's raw RX queue for Rtw8852aRxParser.
  impl_->dma.take_c2h_reports();
  for (const auto& rpp : impl_->dma.take_rpp_reports()) {
    const int idx = rpp.qsel <= 0x03u ? 0 : (rpp.qsel == 0x12u ? 1 : -1);
    const bool known = idx >= 0 && rpp.seq < kDmaRingSize;
    Impl::SlotState* state = known ? &impl_->slots[idx][rpp.seq] : nullptr;
    const bool unexpected = !known || !state->active || state->qsel != rpp.qsel;
    if (rpp.polluted) ++impl_->stat.polluted;
    if (unexpected) {
      ++impl_->stat.unexpected;
      if (log) {
        std::ostringstream out;
        out << "rtw8852a: TX RPP unexpected raw=" << hex32(rpp.raw) << " seq="
            << rpp.seq << " qsel=0x" << std::hex << unsigned(rpp.qsel) << std::dec
            << " macid=" << unsigned(rpp.mac_id) << " status=" << unsigned(rpp.tx_status)
            << " polluted=" << (rpp.polluted ? 1 : 0);
        log(out.str());
      }
      continue;
    }
    state->active = false;
    const char* status_name = rpp.tx_status == 0 ? "DONE" : rpp.tx_status == 1 ? "RETRY_LIMIT"
                              : rpp.tx_status == 2 ? "LIFE_TIME" : rpp.tx_status == 3 ? "MACID_DROP"
                              : "UNKNOWN";
    if (rpp.tx_status == 0) ++impl_->stat.done;
    else if (rpp.tx_status == 1) ++impl_->stat.retry_limit;
    else if (rpp.tx_status == 2) ++impl_->stat.life_time;
    else if (rpp.tx_status == 3) ++impl_->stat.macid_drop;
    else ++impl_->stat.bad_status;
    // Linux rtw89_pci_tx_status: DONE for an ACK-requested unicast frame sets
    // TX_STAT_ACK (successful peer ACK); DONE or RETRY_LIMIT for a NO_ACK
    // frame is accepted as a completed no-ACK transmission.  RETRY_LIMIT on
    // an ACK-requested frame means the retry policy was exhausted (no ACK).
    const bool ack_requested = !state->no_ack;
    if (state->no_ack && (rpp.tx_status == 0 || rpp.tx_status == 1)) ++impl_->stat.noack_ok;
    if (ack_requested) {
      if (rpp.tx_status == 0) ++impl_->stat.acked;
      else ++impl_->stat.ack_failed;
    }
    if (log) {
      std::ostringstream out;
      out << "rtw8852a: TX RPP seq=" << rpp.seq << " ch=" << (idx == 0 ? "ACH0" : "CH8")
          << " qsel=0x" << std::hex << unsigned(rpp.qsel) << std::dec << " macid="
          << unsigned(rpp.mac_id) << " status=" << unsigned(rpp.tx_status) << '('
          << status_name << ") polluted=" << (rpp.polluted ? 1 : 0) << " raw="
          << hex32(rpp.raw) << " -> slot released";
      if (ack_requested) {
        out << (rpp.tx_status == 0
                    ? " [ACK requested: RPP DONE => peer ACK received]"
                    : " [ACK requested: non-DONE => no ACK, ACK-requested TX failed]");
      } else if (rpp.tx_status == 1) {
        out << " [no-ACK completion accepted]";
      }
      log(out.str());
    }
  }
  return true;
}

Rtw8852aTxStats Rtw8852aTx::stats() const noexcept {
  return impl_ ? impl_->stat : Rtw8852aTxStats{};
}

} // namespace rtw89::ax
